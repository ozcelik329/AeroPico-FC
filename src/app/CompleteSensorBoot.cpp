#include "CompleteSensorBoot.h"
#include "SensorBootSequence.h"
#include "../core/flight/FlightManager.h"
#include "../core/scheduling/SystemTimer.h"
#include "../drivers/Sensors.h"
#include "../drivers/RX.h"
#include "../drivers/gps/GpsManager.h"
#include "../utils/BootLogger.h"

void completeSensorBoot(FlightManager& flightManager, SensorManager& sensorManager,
                        RXManager& rxManager, RPFlashCalibrationStorage& calibrationStorage,
                        GpsManager& gpsManager, uint16_t (*enabledSensorMask)(uint16_t),
                        uint32_t loopHz) {
    flightManager.attachSensorDriver(&sensorManager);

    const bool bootImuOk = SensorBootSequence::run(sensorManager, calibrationStorage);
    const SensorCapabilityStatus sensorCapabilities = sensorManager.capabilities();
    const SensorCapabilityStatus gpsCapabilities = gpsManager.capabilities(millis());
    const uint16_t functionMask = enabledSensorMask(
        sensorCapabilities.functionMask | gpsCapabilities.functionMask
    );
    BootLogger::printHealthReport(
        loopHz,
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
    BootLogger::printBootComplete();
}
