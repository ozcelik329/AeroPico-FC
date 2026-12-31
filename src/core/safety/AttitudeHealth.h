#pragma once
#include "../../types.h"

// A recovered raw IMU may precede a valid estimate. Share one freshness
// criterion between the preflight gate, heartbeat and attitude publisher.
inline bool hasFreshAttitude(const FlightData& data, uint32_t nowUs) {
    return data.estimatorValid &&
           data.sensorHealth == SensorHealth::Ok &&
           data.estimatorHealth == SensorHealth::Ok &&
           nowUs - data.timestamp < SENSOR_STALE_TIMEOUT_US;
}
