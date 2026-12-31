#include "GpsGuidance.h"
#include "../../drivers/gps/GpsGeometry.h"
#include <cmath>

bool GpsGuidance::setWaypoint(int32_t latE7, int32_t lonE7,
                              float fenceRadiusM, bool armed) {
    if (armed || _wasArmed || !GpsGeometry::inRange(latE7, lonE7) ||
        !std::isfinite(fenceRadiusM) || fenceRadiusM < 50 || fenceRadiusM > 2000)
        return false;
    _waypointLat = latE7;
    _waypointLon = lonE7;
    _fenceM = fenceRadiusM;
    _waypointSet = true;
    _geometryValid = false;
    return true;
}

bool GpsGuidance::clearWaypoint(bool armed) {
    if (armed || _wasArmed) return false;
    _waypointSet = false;
    _waypointInside = false;
    _geometryValid = false;
    _fenceM = DEFAULT_FENCE_M;
    return true;
}

GpsGuidanceOutput GpsGuidance::update(const GpsGuidanceInput& in) {
    GpsGuidanceOutput result;
    auto captureMap = [&]() {
        result.homeSet = _homeSet;
        result.waypointSet = _waypointSet;
        if (_homeSet) {
            result.homeLatE7 = _homeLat;
            result.homeLonE7 = _homeLon;
            result.fenceRadiusM = _fenceM;
        }
        if (_waypointSet) {
            result.waypointLatE7 = _waypointLat;
            result.waypointLonE7 = _waypointLon;
        }
    };
    const bool justArmed = in.armed && !_wasArmed && _sawDisarmed;
    const bool justDisarmed = !in.armed && _wasArmed;
    _wasArmed = in.armed;
    if (!in.armed) {
        _sawDisarmed = true;
        _switchReady = _returnLatched = _homeSet = _geometryValid = false;
        if (justDisarmed) clearWaypoint(false);
        captureMap();
        return result;
    }

    const GpsFix& fix = in.gps.fix;
    const bool usable = gpsUsable(in.gps, in.nowMs) &&
                        GpsGeometry::inRange(fix.latitudeE7, fix.longitudeE7);
    if (justArmed && !in.bench && !in.hardFault && in.imuValid && in.rcValid && usable) {
        _homeLat = fix.latitudeE7;
        _homeLon = fix.longitudeE7;
        _homeSet = true;
        // Keep the whole arrival region inside the horizontal fence.
        if (_waypointSet) {
            const auto leg = GpsGeometry::between(_homeLat, _homeLon, _waypointLat, _waypointLon);
            _waypointInside = leg.distanceM + ARRIVAL_RADIUS_M <= _fenceM;
        }
    }
    captureMap();
    auto inhibit = [&](GpsReason reason) {
        _switchReady = false;
        result.reason = reason;
        return result;
    };
    if (in.bench) return inhibit(GpsReason::Bench);
    if (in.hardFault) return inhibit(GpsReason::Fault);
    if (!in.rcValid) return inhibit(GpsReason::RcLost);
    if (!in.imuValid) return inhibit(GpsReason::ImuLost);

    if (_homeSet && usable) {
        // Compute trigonometry on position changes, not every control tick.
        if (!_geometryValid || _geometryLat != fix.latitudeE7 || _geometryLon != fix.longitudeE7) {
            const auto home = GpsGeometry::between(fix.latitudeE7, fix.longitudeE7,
                                                    _homeLat, _homeLon);
            _distanceHome = home.distanceM;
            _bearingHome = home.bearingDeg;
            if (_waypointSet) {
                const auto wp = GpsGeometry::between(fix.latitudeE7, fix.longitudeE7,
                                                      _waypointLat, _waypointLon);
                _distanceWaypoint = wp.distanceM;
                _bearingWaypoint = wp.bearingDeg;
            }
            _geometryLat = fix.latitudeE7;
            _geometryLon = fix.longitudeE7;
            _geometryValid = true;
        }
        result.homeDistanceM = _distanceHome;
        result.fenceChecked = true;
        result.fenceBreached = _distanceHome >= _fenceM;
    } else {
        _geometryValid = false;
    }
    if (in.pilotOverride) return inhibit(GpsReason::Override);
    if (in.request == GpsMode::Manual) {
        _switchReady = true;
        _returnLatched = false;
        result.reason = GpsReason::Manual;
        return result;
    }
    // A high switch at boot/ARM, or held across any fault, may not initiate
    // control. Require a healthy manual observation before the next request.
    if (!_switchReady) return inhibit(GpsReason::SwitchReset);
    if (in.request == GpsMode::EmergencyGlide) {
        result.active = true;
        result.mode = GpsMode::EmergencyGlide;
        result.reason = GpsReason::Glide;
        // Level attitude, throttle cut. No airspeed, sink-rate or flare law.
        result.cutThrottle = true;
        return result;
    }
    if (in.request != GpsMode::Auto && in.request != GpsMode::ReturnHome)
        return inhibit(GpsReason::InvalidRequest);
    if (!gpsFixFresh(in.gps, in.nowMs)) return inhibit(GpsReason::NoFix);
    if (!usable) return inhibit(GpsReason::WeakFix);
    if (!_homeSet) return inhibit(GpsReason::NoHome);
    if (in.request == GpsMode::Auto && !_waypointSet) return inhibit(GpsReason::NoWaypoint);
    if (in.request == GpsMode::Auto && !_waypointInside) return inhibit(GpsReason::OutsideFence);

    // Fence return stays latched after crossing back inside. Manual release
    // remains available and there is no automatic resumption of the mission.
    if (result.fenceBreached) _returnLatched = true;
    const bool returning = _returnLatched || in.request == GpsMode::ReturnHome;
    result.distanceM = returning ? _distanceHome : _distanceWaypoint;
    result.bearingDeg = returning ? _bearingHome : _bearingWaypoint;
    if (result.distanceM <= ARRIVAL_RADIUS_M) return inhibit(GpsReason::Arrived);

    const bool course = in.gps.courseValid &&
                        in.nowMs - in.gps.lastCourseMs < GPS_FIX_STALE_TIMEOUT_MS;
    if (!in.headingValid && !course) return inhibit(GpsReason::NoHeading);
    const float heading = in.headingValid ? in.headingDeg : in.gps.courseDeg;
    if (!std::isfinite(heading) || heading < 0 || heading >= 360)
        return inhibit(GpsReason::NoHeading);

    float error = result.bearingDeg - heading;
    if (error > 180.0f) error -= 360.0f;
    if (error < -180.0f) error += 360.0f;
    const float requestedBank = error * 0.5f;
    result.targetRollDeg = requestedBank > MAX_BANK_DEG ? MAX_BANK_DEG :
                           requestedBank < -MAX_BANK_DEG ? -MAX_BANK_DEG : requestedBank;
    result.active = true;
    result.mode = returning ? GpsMode::ReturnHome : GpsMode::Auto;
    result.reason = _returnLatched ? GpsReason::FenceReturn :
                    returning ? GpsReason::ReturnHome : GpsReason::Auto;
    return result;
}

const char* GpsGuidance::reasonToken(GpsReason reason) {
    switch (reason) {
        case GpsReason::Manual: return "MANUAL";
        case GpsReason::Disarmed: return "DISARMED";
        case GpsReason::Bench: return "BENCH";
        case GpsReason::Fault: return "FAULT";
        case GpsReason::RcLost: return "RC_LOSS";
        case GpsReason::Override: return "OVERRIDE";
        case GpsReason::ImuLost: return "IMU_LOSS";
        case GpsReason::SwitchReset: return "SWITCH_RESET";
        case GpsReason::NoFix: return "NO_FIX";
        case GpsReason::WeakFix: return "WEAK_FIX";
        case GpsReason::NoHome: return "NO_HOME";
        case GpsReason::NoWaypoint: return "NO_WAYPOINT";
        case GpsReason::OutsideFence: return "WP_OUTSIDE";
        case GpsReason::NoHeading: return "NO_HEADING";
        case GpsReason::Auto: return "AUTO";
        case GpsReason::ReturnHome: return "RETURN_HOME";
        case GpsReason::FenceReturn: return "FENCE_RETURN";
        case GpsReason::Arrived: return "ARRIVED";
        case GpsReason::Glide: return "EMERGENCY_GLIDE";
        default: return "BAD_REQUEST";
    }
}
