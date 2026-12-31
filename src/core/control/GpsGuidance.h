#pragma once

#include "../../drivers/gps/GpsTypes.h"

enum class GpsMode : uint8_t { Manual, Auto, ReturnHome, EmergencyGlide };
enum class GpsReason : uint8_t {
    Manual, Disarmed, Bench, Fault, RcLost, Override, ImuLost, SwitchReset,
    NoFix, WeakFix, NoHome, NoWaypoint, OutsideFence, NoHeading,
    Auto, ReturnHome, FenceReturn, Arrived, Glide, InvalidRequest
};

struct GpsGuidanceInput {
    GpsStatus gps{};
    uint32_t nowMs = 0;
    GpsMode request = GpsMode::Manual;
    bool armed = false;
    bool bench = false;
    bool rcValid = false;
    bool imuValid = false;
    bool hardFault = false;  // Includes timing, watchdog and actuator faults.
    bool pilotOverride = false;
    bool headingValid = false;  // Only a fresh absolute true heading is admissible.
    float headingDeg = 0;
};

struct GpsGuidanceOutput {
    GpsMode mode = GpsMode::Manual;
    GpsReason reason = GpsReason::Disarmed;
    bool active = false;
    bool homeSet = false;
    bool waypointSet = false;
    bool fenceChecked = false;
    bool fenceBreached = false;
    bool cutThrottle = false;
    // Map coordinates are populated only while their corresponding flag is true.
    int32_t homeLatE7 = 0, homeLonE7 = 0;
    int32_t waypointLatE7 = 0, waypointLonE7 = 0;
    float fenceRadiusM = 0;
    float targetRollDeg = 0;
    float targetPitchDeg = 0;
    float distanceM = 0;
    float bearingDeg = 0;
    float homeDistanceM = 0;
};

// One serialized owner. No driver, actuator, ARM or persistent-storage access.
class GpsGuidance {
  public:
    bool setWaypoint(int32_t latE7, int32_t lonE7, float fenceRadiusM, bool armed);
    bool clearWaypoint(bool armed);
    GpsGuidanceOutput update(const GpsGuidanceInput& input);
    static const char* reasonToken(GpsReason reason);

    static constexpr float ARRIVAL_RADIUS_M = 15.0f;
    static constexpr float DEFAULT_FENCE_M = 300.0f;
    static constexpr float MAX_BANK_DEG = 15.0f;

  private:
    bool _sawDisarmed = false;
    bool _wasArmed = false;
    bool _switchReady = false;
    bool _returnLatched = false;
    bool _homeSet = false;
    bool _waypointSet = false;
    bool _waypointInside = false;
    int32_t _homeLat = 0, _homeLon = 0;
    int32_t _waypointLat = 0, _waypointLon = 0;
    float _fenceM = DEFAULT_FENCE_M;
    int32_t _geometryLat = 0, _geometryLon = 0;
    bool _geometryValid = false;
    float _distanceHome = 0, _bearingHome = 0;
    float _distanceWaypoint = 0, _bearingWaypoint = 0;
};
