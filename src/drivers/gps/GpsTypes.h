#pragma once

#include <stdint.h>
#include "board/Config.h"

struct GpsFix {
    int32_t latitudeE7;
    int32_t longitudeE7;
    float altitudeM;
    uint16_t hdopCm;  // Historical field name. Unitless HDOP scaled by 100.
    uint8_t satellites;  // Satellites used in the solution, not necessarily visible.
    bool valid;
    uint8_t quality;
    uint32_t utcMs;  // UTC milliseconds since midnight, no date in GGA.
};

struct GpsStatus {
    GpsFix fix;
    uint32_t lastFixMs;
    uint32_t sentences;
    uint32_t checksumErrors;
    bool enabled;
    bool hasGga;
    uint32_t lastGgaMs;
    bool courseValid;
    float courseDeg;  // Ground track only. This is not yaw or magnetic heading.
    uint32_t lastCourseMs;
};

inline bool gpsGgaFresh(const GpsStatus& s, uint32_t nowMs) {
    return s.enabled && s.hasGga && nowMs - s.lastGgaMs < GPS_FIX_STALE_TIMEOUT_MS;
}

inline bool gpsSatelliteSolution(uint8_t quality) {
    return quality == 1 || quality == 2 || quality == 4 || quality == 5;
}

inline bool gpsFixFresh(const GpsStatus& s, uint32_t nowMs) {
    return gpsGgaFresh(s, nowMs) && s.fix.valid && gpsSatelliteSolution(s.fix.quality) &&
           nowMs - s.lastFixMs < GPS_FIX_STALE_TIMEOUT_MS;
}

// Bench policy for position-dependent modes. Keep an actual weak solution
// visible in raw telemetry without treating it as navigable.
inline bool gpsUsable(const GpsStatus& s, uint32_t nowMs) {
    return gpsFixFresh(s, nowMs) && s.fix.satellites >= 6 &&
           s.fix.hdopCm > 0 && s.fix.hdopCm <= 250;
}
