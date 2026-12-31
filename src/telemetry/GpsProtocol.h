#pragma once
#include <common/mavlink.h>
#include "../drivers/gps/GpsTypes.h"
#include <cmath>

// GGA does not establish a 3D fix or count satellites in view. Report a
// conservative 2D fix and transport the count in use separately. Do not
// invent a course, heading, velocity, VDOP or accuracy.
namespace GpsProtocol {
inline void pack(mavlink_message_t& out, uint8_t system, uint8_t component,
                 const GpsStatus& status, uint32_t nowMs) {
    const bool seen = gpsGgaFresh(status, nowMs);
    const bool valid = gpsFixFresh(status, nowMs);
    const uint8_t type = valid ? GPS_FIX_TYPE_2D_FIX :
                         seen ? GPS_FIX_TYPE_NO_FIX : GPS_FIX_TYPE_NO_GPS;
    const GpsFix& fix = status.fix;
    const bool track = gpsUsable(status, nowMs) && status.courseValid &&
        nowMs - status.lastCourseMs < GPS_FIX_STALE_TIMEOUT_MS &&
        std::isfinite(status.courseDeg) && status.courseDeg >= 0 && status.courseDeg < 360;
    const uint16_t cog = track ? uint16_t(lroundf(status.courseDeg * 100.0f) % 36000L) : UINT16_MAX;
    mavlink_msg_gps_raw_int_pack(system, component, &out,
        seen ? uint64_t(status.lastGgaMs) * 1000u : 0, type,
        valid ? fix.latitudeE7 : 0, valid ? fix.longitudeE7 : 0,
        valid ? int32_t(lroundf(fix.altitudeM * 1000.0f)) : 0,
        valid && fix.hdopCm ? fix.hdopCm : UINT16_MAX,
        UINT16_MAX, UINT16_MAX, cog, UINT8_MAX, 0,
        0, 0, 0, 0, 0);  // GGA provides none of the optional accuracy or yaw extensions.
}

using Stage = bool (*)(int32_t, int32_t, float);
inline uint8_t stage(const mavlink_command_int_t& cmd, Stage handler, bool armed) {
    if (cmd.command != MAV_CMD_USER_2 || !handler) return MAV_RESULT_UNSUPPORTED;
    if (armed || cmd.frame != MAV_FRAME_GLOBAL || cmd.current || cmd.autocontinue ||
        !std::isfinite(cmd.param1) || cmd.param2 != 0 || cmd.param3 != 0 ||
        cmd.param4 != 0 || cmd.z != 0) return MAV_RESULT_DENIED;
    return handler(cmd.x, cmd.y, cmd.param1) ? MAV_RESULT_ACCEPTED : MAV_RESULT_DENIED;
}
}  // namespace GpsProtocol
