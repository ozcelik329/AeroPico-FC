#include "BoardSetup.h"
#include "../drivers/Sensors.h"
#include "../drivers/BuzzerFeedback.h"
#include "../hal/rp2350/RP2350_PWM.h"
#ifdef MAVLINK_PARAMS_ENABLED
#include "../telemetry/ParamManager.h"
#endif

namespace {
ModuleSetupSnapshot boot;
uint8_t bootBatteryPin = PIN_BATTERY_ADC;
bool valid = false;
}

static ModuleServoPinConfig moduleServoPinsFromParams() {
#ifdef MAVLINK_PARAMS_ENABLED
    return {
        paramManager.getPinAileron(),
        paramManager.getPinElevator(),
        paramManager.getPinRudder(),
        paramManager.getPinThrottle()
    };
#else
    return {PIN_AILERON, PIN_ELEVATOR, PIN_RUDDER, PIN_THROTTLE};
#endif
}

ModuleSetupSnapshot BoardSetup::snapshot() {
    ModuleSetupSnapshot snapshot = {};
    snapshot.baroEnabled = true;
    snapshot.magEnabled = true;
    snapshot.gpsEnabled = GPS_MODULE_ENABLED != 0;
    snapshot.batteryEnabled = false;
    snapshot.rcEnabled = true;
    snapshot.imuType = 1;
    snapshot.baroType = 1;
    snapshot.magType = 0;
    snapshot.gpsType = 1;
    snapshot.rcType = 1;
    snapshot.batteryType = 0;
    snapshot.servoPins = moduleServoPinsFromParams();
    snapshot.i2cSda = PIN_SDA;
    snapshot.i2cScl = PIN_SCL;
    snapshot.buzzerPin = PIN_BUZZER;
#ifdef MAVLINK_PARAMS_ENABLED
    snapshot.baroEnabled = paramManager.isBaroEnabled();
    snapshot.magEnabled = paramManager.isMagEnabled();
    snapshot.gpsEnabled = paramManager.isGpsEnabled();
    snapshot.batteryEnabled = paramManager.isBatteryEnabled();
    snapshot.rcEnabled = paramManager.isRcEnabled();
    snapshot.imuType = paramManager.getImuType();
    snapshot.baroType = paramManager.getBaroType();
    snapshot.magType = paramManager.getMagType();
    snapshot.gpsType = paramManager.getGpsType();
    snapshot.rcType = paramManager.getRcType();
    snapshot.batteryType = paramManager.getBatteryType();
    snapshot.i2cSda = paramManager.getPinI2cSda();
    snapshot.i2cScl = paramManager.getPinI2cScl();
    snapshot.buzzerPin = paramManager.getPinBuzzer();
#endif
    return snapshot;
}

uint8_t BoardSetup::batteryPin() {
#ifdef MAVLINK_PARAMS_ENABLED
    return paramManager.getPinBatteryAdc();
#else
    return PIN_BATTERY_ADC;
#endif
}

bool BoardSetup::configure(SensorManager& sensors, BuzzerFeedback& buzzer) {
    boot = snapshot();
    bootBatteryPin = batteryPin();
    const bool busOk = ModuleSetupRuntime::validateI2cPinSetup(boot.i2cSda, boot.i2cScl);
    valid = busOk && BoardPins::gpsRouteValid(boot.gpsEnabled, boot.servoPins,
                                               boot.i2cSda, boot.i2cScl, boot.buzzerPin) &&
            ModuleSetupRuntime::validateBuzzerPinSetup(boot.buzzerPin) &&
            boot.buzzerPin != boot.i2cSda && boot.buzzerPin != boot.i2cScl &&
            ModuleSetupRuntime::validateServoPinSetup(boot.servoPins, boot.i2cSda,
                                                       boot.i2cScl, boot.buzzerPin);
#ifdef MAVLINK_PARAMS_ENABLED
    valid = valid && paramManager.bootValuesValid();
#endif
    RP2350PWM::configurePins(boot.servoPins, valid);
    sensors.configureI2CPins(boot.i2cSda, boot.i2cScl);
    if (valid) {
        buzzer.init(boot.buzzerPin);
        buzzer.bootChirp();
    }
    return valid;
}

bool BoardSetup::pinsMatchBoot(const ModuleSetupSnapshot& settings) {
    const auto& a = settings.servoPins;
    const auto& b = boot.servoPins;
    return valid && settings.gpsEnabled == boot.gpsEnabled &&
           (!boot.gpsEnabled || settings.gpsType == boot.gpsType) &&
           settings.i2cSda == boot.i2cSda && settings.i2cScl == boot.i2cScl &&
           settings.buzzerPin == boot.buzzerPin && batteryPin() == bootBatteryPin &&
           a.aileron == b.aileron && a.elevator == b.elevator &&
           a.rudder == b.rudder && a.throttle == b.throttle;
}

void BoardSetup::provideRcMapping(uint8_t& roll, uint8_t& pitch, uint8_t& throttle, uint8_t& yaw, uint8_t& mode) {
#ifdef MAVLINK_PARAMS_ENABLED
    roll = paramManager.getRcRollChannel();
    pitch = paramManager.getRcPitchChannel();
    throttle = paramManager.getRcThrottleChannel();
    yaw = paramManager.getRcYawChannel();
    mode = paramManager.getRcModeChannel();
#else
    roll = RC_ROLL_CHANNEL;
    pitch = RC_PITCH_CHANNEL;
    throttle = RC_THROTTLE_CHANNEL;
    yaw = RC_YAW_CHANNEL;
    mode = RC_MODE_CHANNEL;
#endif
}

bool BoardSetup::outputsConfigured() {
#ifdef MAVLINK_PARAMS_ENABLED
    return paramManager.outputsConfigured();
#else
    return PWM_MIN < PWM_NEUTRAL && PWM_NEUTRAL < PWM_MAX;
#endif
}

bool BoardSetup::rcMappingValid() {
#ifdef MAVLINK_PARAMS_ENABLED
    return paramManager.rcMappingValid();
#else
    return true;
#endif
}
