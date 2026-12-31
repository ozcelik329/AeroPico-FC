#pragma once
#include "../core/safety/ModuleSetupRuntime.h"

class SensorManager;
class BuzzerFeedback;

namespace BoardSetup {
ModuleSetupSnapshot snapshot();
bool configure(SensorManager& sensors, BuzzerFeedback& buzzer);
bool outputsConfigured();
bool rcMappingValid();
bool pinsMatchBoot(const ModuleSetupSnapshot& settings);
uint8_t batteryPin();
void provideRcMapping(uint8_t& roll, uint8_t& pitch, uint8_t& throttle, uint8_t& yaw, uint8_t& mode);
}
