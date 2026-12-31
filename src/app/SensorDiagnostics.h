#pragma once

class SensorManager;

namespace SensorDiagnostics {
void sendScan(SensorManager& sensorManager);
void sendHealth(SensorManager& sensorManager);
}
