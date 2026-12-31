#pragma once

#include <math.h>
#include <stdint.h>

namespace GpsGeometry {
struct Leg {
    float distanceM;
    float bearingDeg;
};

inline bool inRange(int32_t lat, int32_t lon) {
    return lat >= -900000000 && lat <= 900000000 &&
           lon >= -1800000000 && lon <= 1800000000;
}

// Shortest great-circle leg on a spherical earth. Subtract in E7 before
// converting to float so a short leg near 180° does not lose precision.
inline Leg between(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2) {
    constexpr float radPerE7 = 1.745329252e-9f;
    constexpr float earthM = 6371008.8f;
    int64_t dLonE7 = int64_t(lon2) - lon1;
    if (dLonE7 > 1800000000LL) dLonE7 -= 3600000000LL;
    if (dLonE7 < -1800000000LL) dLonE7 += 3600000000LL;
    const float dLon = float(dLonE7) * radPerE7;
    const float dLat = float(int64_t(lat2) - lat1) * radPerE7;
    const float a = float(lat1) * radPerE7;
    const float b = float(lat2) * radPerE7;
    const float sLat = sinf(dLat * 0.5f);
    const float sLon = sinf(dLon * 0.5f);
    const float h = sLat * sLat + cosf(a) * cosf(b) * sLon * sLon;
    if (h <= 0) return {};
    const float distance = earthM * 2.0f * asinf(sqrtf(h > 1.0f ? 1.0f : h));
    const float east = sinf(dLon) * cosf(b);
    const float north = sinf(dLat) + sinf(a) * cosf(b) * 2.0f * sLon * sLon;
    float direction = atan2f(east, north) * 57.29577951f;
    if (direction < 0.0f) direction += 360.0f;
    if (direction >= 360.0f) direction = 0;
    return {distance, direction};
}
}  // namespace GpsGeometry
