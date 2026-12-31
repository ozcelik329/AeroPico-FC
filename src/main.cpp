#include <Arduino.h>
#include <FreeRTOS.h>
#include <task.h>
#include "hardware/watchdog.h"
#include "pico/time.h"
#include "board/Config.h"
#include "def.h"
#include "core/flight/FlightManager.h"
#include "core/scheduling/SystemTimer.h"
#include "core/safety/WatchdogGate.h"
#include "core/safety/BenchAdminGate.h"
#include "core/safety/ModuleSetupRuntime.h"
#include "core/safety/PreflightRuntime.h"
#include "core/scheduling/Scheduler.h"
#include "core/safety/PreflightHealth.h"
#include "core/safety/BatteryMonitor.h"
#include "core/safety/AttitudeHealth.h"
#include "core/events/SystemEventBus.h"
#include "storage/CalibrationStorage.h"
#include "storage/ParamStorage.h"
#include "utils/Logger.h"
#include "utils/BootLogger.h"
#include "utils/UsbCdcTx.h"
#include "app/MavlinkServiceCommands.h"
#include "app/ServiceCommandMailbox.h"
#include "app/ServiceCommandProcessor.h"
#include "app/ConfiguratorParamRuntime.h"
#include "app/RuntimeHealthReporter.h"
#include "app/SensorBootSequence.h"
#include "telemetry/MavlinkHandler.h"
#include "telemetry/Blackbox.h"
#if BLACKBOX_SD_ENABLED
#include "hal/rp2350/RP2350_SPI.h"
#include "telemetry/BlackboxSdSink.h"
#endif
#include "app/AppTasks.h"
#include "drivers/BuzzerFeedback.h"
#if BATTERY_ADC_ENABLED
#include "hal/rp2350/RP2350_ADC.h"
#endif
#ifdef MAVLINK_PARAMS_ENABLED
#include "telemetry/ParamManager.h"
#endif
#include "drivers/Sensors.h"
#include "app/SensorDiagnostics.h"
#include "app/BoardSetup.h"
#include "drivers/gps/GpsManager.h"
#include "drivers/RX.h"
FlightManager flightManager;
SensorManager sensorManager;
RXManager rxManager;
static GpsManager gpsManager;

static constexpr uint32_t CORE1_STALE_THRESHOLD_US = 20000;
static constexpr uint32_t WATCHDOG_BLOCK_LOG_PERIOD_MS = 500;
static Scheduler core0Scheduler;
static Scheduler telemetryScheduler;
static PreflightHealth preflightHealth;
static ModuleSetupRuntime moduleSetupRuntime;
static PreflightRuntime preflightRuntime;
static RuntimeHealthReporter runtimeHealthReporter;
static BatteryMonitor batteryMonitor;
static RPFlashCalibrationStorage calibrationStorage;
#ifdef MAVLINK_PARAMS_ENABLED
static RPFlashParamStorage paramStorage;
#endif
#if BATTERY_ADC_ENABLED
static RP2350ADC batteryAdc;
#endif
#if BLACKBOX_SD_ENABLED
static RP2350SPI blackboxSpi;
static BlackboxSdSink blackboxSdSink(PIN_BLACKBOX_SPI_CS, BLACKBOX_SPI_HZ, BLACKBOX_SD_FILE);
#endif
static PreflightResult lastPreflightResult = {false, "not evaluated", 0};
static uint32_t lastWatchdogBlockLogMs = 0;
static constexpr uint32_t CONTROL_LOOP_HZ = 1000000UL / FLIGHT_LOOP_PERIOD_US;
static bool latestBatteryCritical = false;
static uint8_t batteryAdcChannel = BATTERY_ADC_CHANNEL;
static bool sensorBootComplete = false;
static BuzzerFeedback buzzerFeedback;
static MavlinkServiceCommands mavlinkServiceCommands;
static ServiceCommandMailbox serviceCommandMailbox;
static ServiceCommandProcessor serviceCommandProcessor;
static TaskHandle_t sensorTaskHandle = nullptr;
static TaskHandle_t flightTaskHandle = nullptr;
static TaskHandle_t telemetryTaskHandle = nullptr;
static PreflightResult evaluatePreflight();
static uint16_t provideEnabledSensorCapabilities();
static void applyRCOverride(uint16_t aileron, uint16_t elevator, uint16_t throttle, uint16_t rudder);
static void clearRCOverride();

static WatchdogDecision evaluateWatchdogGate() {
    return WatchdogGate::evaluate(
        micros(),
        SystemTimer::getCore1HeartbeatUs(),
        __atomic_load_n(&SystemTimer::is_running, __ATOMIC_ACQUIRE),
        SystemTimer::checkTimingBudgets(),
        CORE1_STALE_THRESHOLD_US
    );
}

static bool provideFlightData(FlightData& out) { return flightManager.peekLatest(out); }
static bool provideArmState() { return flightManager.isArmed(); }
static bool serviceBusy() { return serviceCommandMailbox.busy() || SystemTimer::servoTestActive(); }
static bool handleMavlinkArmCommand(bool arm, bool force, char* reason, size_t reasonLen) {
    if (arm && (!__atomic_load_n(&sensorBootComplete, __ATOMIC_ACQUIRE) ||
                serviceBusy() || !SystemTimer::outputsReady() ||
                !BoardSetup::pinsMatchBoot(BoardSetup::snapshot()) ||
                !BoardSetup::rcMappingValid() || !BoardSetup::outputsConfigured())) {
        snprintf(reason, reasonLen, "ARM_DENIED OUTPUT_OR_SERVICE_BUSY");
        return false;
    }
    const bool accepted = flightManager.requestArmFromMavlink(arm, force, reason, reasonLen);
    if (!accepted && reason && strcmp(reason, "ARM_DENIED PREFLIGHT") == 0 &&
        lastPreflightResult.firstFailureReason && *lastPreflightResult.firstFailureReason)
        snprintf(reason, reasonLen, "%s", lastPreflightResult.firstFailureReason);
    return accepted;
}

static uint8_t handleMavlinkServiceCommand(uint16_t action, float p2, float p3, float p4, char* reason, size_t reasonLen) {
    if (!__atomic_load_n(&sensorBootComplete, __ATOMIC_ACQUIRE)) {
        snprintf(reason, reasonLen, "Sensor boot in progress");
        return MAV_RESULT_TEMPORARILY_REJECTED;
    }
    if (action == AEROPICO_CMD_SERVO_TEST && !BoardSetup::pinsMatchBoot(BoardSetup::snapshot())) {
        snprintf(reason, reasonLen, "Servo pins invalid or reboot required");
        return MAV_RESULT_DENIED;
    }
    if (action == AEROPICO_CMD_SERVO_TEST && !BoardSetup::outputsConfigured()) {
        snprintf(reason, reasonLen, "Invalid servo limits");
        return MAV_RESULT_DENIED;
    }
    const uint8_t result = mavlinkServiceCommands.handle(action, p2, p3, p4, reason, reasonLen);
    if (result == MAV_RESULT_ACCEPTED && serviceBusy())
        flightManager.setPreflightArmAllowed(false);
    if (action == AEROPICO_CMD_SENSOR_CHECK) {
        SensorDiagnostics::sendScan(sensorManager);
        SensorDiagnostics::sendHealth(sensorManager);
    }
    return result;
}

static void configureMavlinkRuntime() {
    mavlink.setFlightDataProvider(provideFlightData);
    mavlink.setArmStateProvider(provideArmState);
    mavlink.setArmCommandHandler(handleMavlinkArmCommand);
    mavlink.setServiceCommandHandler(handleMavlinkServiceCommand);
    mavlink.setRCOverrideHandler(applyRCOverride);
    mavlink.setClearRCOverrideHandler(clearRCOverride);
    mavlink.setSensorCapabilityProvider(provideEnabledSensorCapabilities);
    mavlink.setRCOverrideEnabled(true);
    mavlink.setRCOverrideAllowedWhileArmed(false);
    mavlink.init();
}

#if BATTERY_ADC_ENABLED
static bool provideBatteryVoltage(float& voltage) {
    return batteryAdc.readVoltage(batteryAdcChannel, BATTERY_VOLTAGE_DIVIDER_RATIO, voltage);
}
#endif

static void refreshModuleSetupFromParams() {
    ModuleSetupSnapshot snapshot = BoardSetup::snapshot();
    snapshot.bootServoPinConfigValid = BoardSetup::pinsMatchBoot(snapshot);
    moduleSetupRuntime.update(snapshot);
    if (!snapshot.bootServoPinConfigValid) flightManager.setPreflightArmAllowed(false);
    flightManager.setRcRequired(moduleSetupRuntime.rcRequired());
#ifdef MAVLINK_PARAMS_ENABLED
    flightManager.setDefaultControlMode(paramManager.getDefaultControlMode());
#else
    flightManager.setDefaultControlMode(DEFAULT_CONTROL_MODE == 1
        ? ControlMode::Stabilize
        : ControlMode::Manual);
#endif
}

static uint16_t enabledSensorMask(uint16_t detectedMask) {
    refreshModuleSetupFromParams();
    return moduleSetupRuntime.enabledSensorMask(detectedMask);
}

static uint16_t provideEnabledSensorCapabilities() {
    if (!__atomic_load_n(&sensorBootComplete, __ATOMIC_ACQUIRE)) return 0;
    const SensorCapabilityStatus sensorCaps = sensorManager.capabilities();
    const SensorCapabilityStatus gpsCaps = gpsManager.capabilities();
    return enabledSensorMask(sensorCaps.functionMask | gpsCaps.functionMask);
}

static void applyRCOverride(uint16_t aileron, uint16_t elevator, uint16_t throttle, uint16_t rudder) { flightManager.setRCOverride(aileron, elevator, throttle, rudder); }
static void clearRCOverride() { flightManager.clearRCOverride(); }
static void applyPidGains(float angleP, float angleI, float angleD, float rateP, float rateI, float rateD) { SystemTimer::applyPidGains(angleP, angleI, angleD, rateP, rateI, rateD); }
static void applyMixerSettings(const MixerSettings& settings) {
    flightManager.setPreflightArmAllowed(false);
    SystemTimer::applyMixerSettings(settings);
}
static void applyFailsafeTimeout(uint32_t timeoutMs) { rxManager.setFailsafeTimeoutMs(timeoutMs); }
static void applyRcMapping(uint8_t roll, uint8_t pitch, uint8_t throttle, uint8_t yaw, uint8_t mode) {
    flightManager.setPreflightArmAllowed(false);
    flightManager.applyRcMapping({roll, pitch, throttle, yaw, mode});
}
static void applyMavlinkRates(uint8_t attitudeHz, uint8_t rcHz, uint8_t sysStatusHz) { mavlink.setStreamRates(attitudeHz, rcHz, sysStatusHz); }
static void applyBlackboxRate(uint8_t logHz) { blackbox.setLogRateHz(logHz); }
static void applyPreflightQuality(uint8_t minQuality) { preflightRuntime.setMinSensorQuality(minQuality); }
static void applyBatteryProfile(uint8_t cells, float nominalVoltage, uint16_t capacityMah, uint8_t cRating,
                                float lowVoltage, float brownoutVoltage, float maxVoltage) {
    (void)nominalVoltage;
#if BATTERY_ADC_ENABLED
    batteryMonitor.init(provideBatteryVoltage, lowVoltage, maxVoltage, brownoutVoltage,
                        cells, capacityMah, cRating);
#else
    batteryMonitor.init(nullptr, lowVoltage, maxVoltage, brownoutVoltage,
                        cells, capacityMah, cRating);
#endif
}
static PreflightResult evaluatePreflight() {
    refreshModuleSetupFromParams();
    PreflightResult result = preflightRuntime.evaluate(
        rp2040.getFreeHeap(),
        SystemTimer::outputsReady(),
        SystemTimer::checkTimingBudgets()
    );
    latestBatteryCritical = preflightRuntime.latestBatteryCritical();
    mavlink.setBatteryMillivolts(preflightRuntime.latestBatteryMv());
    FlightData current{};
    if (result.canArm && (!flightManager.peekLatest(current) || !hasFreshAttitude(current, micros())))
        return {false, "Waiting for fresh attitude estimate", 1};
    if (!BoardSetup::rcMappingValid()) return {false, "Duplicate RC channel", 1};
    if (!BoardSetup::outputsConfigured()) return {false, "Invalid servo limits", 1};
    return result;
}

static void updatePreflightArmGate() {
    lastPreflightResult = evaluatePreflight();
    flightManager.setPreflightArmAllowed(lastPreflightResult.canArm && !serviceBusy());
}
static void runSensorUpdate() { flightManager.updateSensors(); }
static void runServiceCommandMailbox() { serviceCommandProcessor.process(); }
static void runRcUpdate() {
    // Telemetry and sensor tasks share core 0. Serialize RC mapping/override
    // and arm transitions without masking hardware interrupts.
    vTaskPreemptionDisable(nullptr);
    flightManager.updateRc();
    vTaskPreemptionEnable(nullptr);
}
static void runStatePublish() {
    vTaskPreemptionDisable(nullptr);
    flightManager.setBenchForceArmAllowed(benchAdminGate.forceArmActive());
    if (serviceBusy()) flightManager.setPreflightArmAllowed(false);
    flightManager.setSystemFaults(
        !SystemTimer::checkTimingBudgets(),
        latestBatteryCritical,
        !SystemTimer::outputsReady()
    );
    flightManager.publishState();
    vTaskPreemptionEnable(nullptr);
}
static void runWatchdogGate() {
#if WATCHDOG_HARDWARE_ENABLED
    WatchdogDecision watchdogDecision = evaluateWatchdogGate();
    if (watchdogDecision.shouldFeed) {
        watchdog_update();
        return;
    }

    uint32_t nowMs = millis();
    if (nowMs - lastWatchdogBlockLogMs >= WATCHDOG_BLOCK_LOG_PERIOD_MS) {
        lastWatchdogBlockLogMs = nowMs;
        UsbCdcTx::enqueueFormat("[WATCHDOG] Besleme durduruldu: %s age=%uus\n",
                                watchdogDecision.reason,
                                watchdogDecision.heartbeatAgeUs);
    }
#endif
}
static void runMavlinkTelemetry() {
    static bool reportedBoot = false;
    if (!reportedBoot && __atomic_load_n(&sensorBootComplete, __ATOMIC_ACQUIRE)) {
        reportedBoot = true;
        SensorDiagnostics::sendScan(sensorManager);
        SensorDiagnostics::sendHealth(sensorManager);
    }
    mavlink.update();
    ServiceCommandCompletion completion = {};
    while (serviceCommandMailbox.takeCompletion(completion)) {
        if (completion.reason[0] != '\0') {
            mavlink.sendStatusText(
                completion.reason,
                completion.result == MAV_RESULT_ACCEPTED || completion.result == MAV_RESULT_IN_PROGRESS
                    ? MAV_SEVERITY_INFO
                    : MAV_SEVERITY_WARNING
            );
        }
    }
#ifdef MAVLINK_PARAMS_ENABLED
    paramManager.processSendQueue(millis());
#endif
}

static void runBlackboxLog() {
    FlightData d;
    if (!flightManager.peekLatest(d)) return;
    blackbox.log(d.roll, d.pitch, d.yaw, d.gyroX, d.gyroY, d.gyroZ,
                 d.throttle, d.aileron, d.elevator, d.rudder, d.failsafe, d.sensorHealth);
}

static void runBlackboxDrain() { blackbox.drain(2); }
static void runHealthReport() {
    if (!__atomic_load_n(&sensorBootComplete, __ATOMIC_ACQUIRE)) return;
    const bool batteryCritical = runtimeHealthReporter.run(
        lastPreflightResult,
        sensorTaskHandle,
        flightTaskHandle,
        telemetryTaskHandle
    );
    latestBatteryCritical = moduleSetupRuntime.batteryRequired() && batteryCritical;
}

static void runDeferredSensorBoot() {
    flightManager.attachSensorDriver(&sensorManager);

    const bool bootImuOk = SensorBootSequence::run(sensorManager, calibrationStorage);
    const SensorCapabilityStatus sensorCapabilities = sensorManager.capabilities();
    const SensorCapabilityStatus gpsCapabilities = gpsManager.capabilities();
    const uint16_t functionMask = enabledSensorMask(
        sensorCapabilities.functionMask | gpsCapabilities.functionMask
    );
    BootLogger::printHealthReport(
        CONTROL_LOOP_HZ,
        bootImuOk,
        hasSensorCapability(functionMask, SENSOR_CAP_BARO),
        hasSensorCapability(functionMask, SENSOR_CAP_MAG),
        rxManager.isValid(),
        sensorManager.isDmaOk(),
        flightManager.isArmed(),
        rxManager.isFailsafe(),
        rp2040.getFreeHeap()
    );
    // Open the UART after calibration so old SBUS packets cannot look fresh.
    flightManager.attachRcDriver(&rxManager);
    BootLogger::info(SystemTimer::outputsReady() ? "PWM READY" : "PWM BLOCKED");
    BootLogger::printReadyMessage();
    __atomic_store_n(&sensorBootComplete, true, __ATOMIC_RELEASE);
}

void taskSensor(void* pvParameters) {
    // Let the host finish CDC enumeration before any sensor or calibration
    // transaction can occupy core 0. Telemetry has higher priority and keeps
    // servicing USB even if an I2C device stretches or times out.
    vTaskDelay(pdMS_TO_TICKS(750));
    runDeferredSensorBoot();
#if WATCHDOG_HARDWARE_ENABLED
    // From here on only the normal heartbeat gate feeds the watchdog.
    watchdog_enable(WATCHDOG_TIMEOUT_MS, true);
#endif

    core0Scheduler.reset();
    core0Scheduler.addTask("sensor", 200, runSensorUpdate);
    core0Scheduler.addTask("service", 50, runServiceCommandMailbox);
    core0Scheduler.addTask("rc", 150, runRcUpdate);
    core0Scheduler.addTask("state", 200, runStatePublish);
    core0Scheduler.addTask("preflight", 20, updatePreflightArmGate);
    core0Scheduler.addTask("watchdog", 100, runWatchdogGate);

    for (;;) {
        core0Scheduler.tick(micros());
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void taskFlight(void* pvParameters) { SystemTimer::init(); SystemTimer::core1_entry(); }

void taskTelemetry(void* pvParameters) {
    telemetryScheduler.reset();
    telemetryScheduler.addTask("mavlink", 50, runMavlinkTelemetry);
    telemetryScheduler.addTask("blackbox-drain", 100, runBlackboxDrain);
    telemetryScheduler.addTask("blackbox", 50, runBlackboxLog);
    telemetryScheduler.addTask("health", 1, runHealthReport);

    for (;;) {
        // Drain USB independently from MAVLink message generation. A valid
        // IMU enables the higher-rate telemetry streams; servicing CDC every
        // task iteration keeps that traffic from filling the bounded queue.
        mavlinkTransport.serviceUsbTx();
        telemetryScheduler.tick(micros());
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void setup() {
    Serial.begin(115200);
    delay(100);

    BootLogger::printBanner();

    if (watchdog_caused_reboot()) {
        BootLogger::warn("Watchdog", "Onceki oturum watchdog ile resetlendi");
    }

    Logger::init();
    benchAdminGate.init();
#ifdef MAVLINK_PARAMS_ENABLED
    paramManager.setArmStateProvider(provideArmState);
    paramManager.setServiceBusyProvider([] { return !__atomic_load_n(&sensorBootComplete, __ATOMIC_ACQUIRE) || serviceBusy(); });
    paramManager.setStorage(&paramStorage);
    paramManager.init();
#endif
    if (!BoardSetup::configure(sensorManager, buzzerFeedback)) {
        BootLogger::warn("Board pins", "Gecersiz pin haritasi, PWM devre disi");
    }
    batteryAdcChannel = BoardSetup::batteryPin() - 26u;
    configureMavlinkRuntime();
    mavlink.sendHeartbeat();
    mavlink.sendStatusText("BOOT_STAGE mavlink ready", MAV_SEVERITY_INFO);
#if BATTERY_ADC_ENABLED
    batteryAdc.init(BoardSetup::batteryPin(), batteryAdcChannel);
    batteryMonitor.init(provideBatteryVoltage, BATTERY_MIN_VOLTAGE, BATTERY_MAX_VOLTAGE, BATTERY_BROWNOUT_VOLTAGE);
#else
    batteryMonitor.init();
#endif
    flightManager.init();
    preflightRuntime.init({
        &sensorManager,
        &gpsManager,
        &rxManager,
        &batteryMonitor,
        &moduleSetupRuntime,
        &preflightHealth
    });
    refreshModuleSetupFromParams();
    const bool gpsEnabled = moduleSetupRuntime.snapshot().gpsEnabled;
    gpsManager.init(nullptr, gpsEnabled, GPS_UART_BAUD);
    if (gpsEnabled) BootLogger::warn("GPS", "UART baglantisi bekleniyor");
    else BootLogger::warn("GPS", "Kapali; takili degilse navigation devreye girmez");

    MavlinkServiceContext serviceContext = {};
    serviceContext.sensors = &sensorManager;
    serviceContext.receiver = &rxManager;
    serviceContext.isArmed = provideArmState;
    serviceContext.servoTestActive = SystemTimer::servoTestActive;
    serviceContext.evaluatePreflight = evaluatePreflight;
    serviceContext.requestServoTest = SystemTimer::requestServoTest;
    serviceContext.provideRcMapping = BoardSetup::provideRcMapping;
    serviceContext.lastPreflightResult = &lastPreflightResult;
    serviceContext.mailbox = &serviceCommandMailbox;
    mavlinkServiceCommands.init(serviceContext);

    ServiceCommandProcessorContext serviceProcessorContext = {};
    serviceProcessorContext.sensors = &sensorManager;
    serviceProcessorContext.calibrationStorage = &calibrationStorage;
    serviceProcessorContext.isArmed = provideArmState;
    serviceProcessorContext.mailbox = &serviceCommandMailbox;
    serviceCommandProcessor.init(serviceProcessorContext);

    mavlink.sendHeartbeat();
    mavlink.sendStatusText("Starting flight tasks", MAV_SEVERITY_INFO);
#if BLACKBOX_SD_ENABLED
    blackboxSpi.begin(PIN_BLACKBOX_SPI_SCK, PIN_BLACKBOX_SPI_MISO, PIN_BLACKBOX_SPI_MOSI);
    blackbox.setSink(&blackboxSdSink);
#endif
    blackbox.init();
    runtimeHealthReporter.init({
        &batteryMonitor,
        &blackbox,
        &mavlink,
        &sensorManager,
        &systemEventBus
    });
#ifdef MAVLINK_PARAMS_ENABLED
    ConfiguratorParamRuntime::bindAndApply(paramManager,
                                           applyPidGains,
                                           applyMixerSettings,
                                           applyFailsafeTimeout,
                                           applyRcMapping,
                                           applyMavlinkRates,
                                           applyBlackboxRate,
                                           applyPreflightQuality,
                                           applyBatteryProfile,
                                           refreshModuleSetupFromParams);
    refreshModuleSetupFromParams();
#endif
    const AppTaskHandles taskHandles = AppTasks::create(taskSensor, taskFlight, taskTelemetry);
    sensorTaskHandle = taskHandles.sensor; flightTaskHandle = taskHandles.flight; telemetryTaskHandle = taskHandles.telemetry;

#if WATCHDOG_HARDWARE_ENABLED
    watchdog_enable(WATCHDOG_BOOT_TIMEOUT_MS, true);
#else
    BootLogger::warn("Watchdog", "Hardware watchdog kapali; bench/diagnostic build");
#endif

    // Arduino-Pico runs setup() inside its already-started FreeRTOS scheduler.
    if (!sensorTaskHandle || !flightTaskHandle || !telemetryTaskHandle) {
        BootLogger::fail("FreeRTOS", "Task creation failed");
    }
}

void loop() {
    // The framework task has higher priority than the sensor and USB tasks.
    vTaskDelay(pdMS_TO_TICKS(100));
}
