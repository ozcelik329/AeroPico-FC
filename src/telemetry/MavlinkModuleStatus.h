#pragma once

#include <common/mavlink.h>
#include "../types.h"

// A configured device can be missing. A present device can have invalid data.
// No received channel packet or USB heartbeat can supply these health flags.
struct MavlinkModuleStatus {
    bool baroEnabled;
    bool magEnabled;
    bool gpsEnabled;
    bool rcEnabled;
    bool rcHealthy;
    bool gpsPresent;
};

struct MavlinkSensorBits {
    uint32_t present = 0;
    uint32_t enabled = 0;
    uint32_t healthy = 0;

    void report(uint32_t bits, bool detected, bool configured, bool valid) {
        if (detected) present |= bits;
        if (configured) enabled |= bits;
        if (detected && configured && valid) healthy |= bits;
    }

    MavlinkSensorBits(uint16_t caps, SensorHealth imuHealth, const MavlinkModuleStatus* config) {
        const bool imu = hasSensorCapability(caps, SENSOR_CAP_IMU);
        const bool baro = hasSensorCapability(caps, SENSOR_CAP_BARO);
        const bool mag = hasSensorCapability(caps, SENSOR_CAP_MAG);
        const bool gps = hasSensorCapability(caps, SENSOR_CAP_GPS);
        report(MAV_SYS_STATUS_SENSOR_3D_GYRO | MAV_SYS_STATUS_SENSOR_3D_ACCEL, imu,
               config || imu, imuHealth == SensorHealth::Ok);
        report(MAV_SYS_STATUS_SENSOR_ABSOLUTE_PRESSURE, baro, config ? config->baroEnabled : baro, baro);
        report(MAV_SYS_STATUS_SENSOR_3D_MAG, mag, config ? config->magEnabled : mag, mag);
        report(MAV_SYS_STATUS_SENSOR_GPS, config ? config->gpsPresent : gps,
               config ? config->gpsEnabled : gps, gps);
        if (config) {
            report(MAV_SYS_STATUS_SENSOR_RC_RECEIVER, config->rcHealthy,
                   config->rcEnabled, config->rcHealthy);
        }
    }
};
