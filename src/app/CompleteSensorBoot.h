#pragma once
#include <stdint.h>

class FlightManager;
class SensorManager;
class RXManager;
class GpsManager;
class RPFlashCalibrationStorage;

void completeSensorBoot(FlightManager& flightManager, SensorManager& sensorManager,
                        RXManager& rxManager, RPFlashCalibrationStorage& calibrationStorage,
                        GpsManager& gpsManager, uint16_t (*enabledSensorMask)(uint16_t),
                        uint32_t loopHz);
