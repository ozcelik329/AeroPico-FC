#include <unity.h>
#include <cmath>
#include "../gps_replay.h"
#include "../../src/drivers/gps/GpsParser.cpp"
#include "../../src/drivers/gps/GpsManager.cpp"
#include "../../src/core/control/GpsGuidance.cpp"

namespace {
constexpr int32_t LAT = 481173000, LON = 115166667;

struct Scenario {
    GgaReplay source;
    GpsGuidance nav;
    GpsGuidanceInput in;
    Scenario() {
        in.rcValid = in.imuValid = true;
        nav.update(in);
    }
    void position(uint32_t ms, const char* utc, const char* lat = "4807.038") {
        in.nowMs = ms;
        in.gps = source.record(ms, utc, std::string(lat) + ",N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,");
    }
    void arm() {
        TEST_ASSERT_TRUE(nav.setWaypoint(LAT + 10000, LON, 220, false));
        position(0, "123519");
        in.armed = true;
        TEST_ASSERT_TRUE(nav.update(in).homeSet);
        position(1000, "123520", "4807.044");
        TEST_ASSERT_TRUE(in.gps.courseValid);
    }
    GpsGuidanceOutput request(GpsMode m) {
        in.request = m;
        return nav.update(in);
    }
};

void test_navigation_map_uses_latched_coordinates_and_forgets_them_on_disarm() {
    Scenario s;
    auto empty = s.nav.update(s.in);
    TEST_ASSERT_FALSE(empty.homeSet || empty.waypointSet);
    s.arm();
    const auto active = s.request(GpsMode::Manual);
    TEST_ASSERT_TRUE(active.homeSet && active.waypointSet);
    TEST_ASSERT_EQUAL_INT32(LAT, active.homeLatE7);
    TEST_ASSERT_EQUAL_INT32(LON, active.homeLonE7);
    TEST_ASSERT_EQUAL_INT32(LAT + 10000, active.waypointLatE7);
    TEST_ASSERT_EQUAL_INT32(LON, active.waypointLonE7);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 220, active.fenceRadiusM);
    TEST_ASSERT_TRUE(active.fenceChecked);
    s.in.hardFault = true;
    const auto fault = s.request(GpsMode::Manual);
    TEST_ASSERT_TRUE(fault.homeSet);
    TEST_ASSERT_FALSE(fault.fenceChecked);
    s.in.hardFault = false;
    s.in.armed = false;
    empty = s.nav.update(s.in);
    TEST_ASSERT_FALSE(empty.homeSet || empty.waypointSet);
    TEST_ASSERT_EQUAL_INT32(0, empty.homeLatE7);
    TEST_ASSERT_EQUAL_INT32(0, empty.waypointLatE7);
}

void expectInhibit(const GpsGuidanceOutput& out, GpsReason reason) {
    TEST_ASSERT_FALSE(out.active);
    TEST_ASSERT_TRUE(out.mode == GpsMode::Manual);
    TEST_ASSERT_EQUAL_STRING(GpsGuidance::reasonToken(reason), GpsGuidance::reasonToken(out.reason));
    TEST_ASSERT_FALSE(out.cutThrottle);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, out.targetRollDeg);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.0f, out.targetPitchDeg);
}

void test_spherical_shortest_path_at_equator_and_dateline() {
    auto v = GpsGeometry::between(0,0,0,10000000);
    TEST_ASSERT_FLOAT_WITHIN(5,111195,v.distanceM);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,90,v.bearingDeg);
    v = GpsGeometry::between(0,1799999000,0,-1799999000);
    TEST_ASSERT_FLOAT_WITHIN(0.02f,22.239f,v.distanceM);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,90,v.bearingDeg);
    v = GpsGeometry::between(0,-1799999000,0,1799999000);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,270,v.bearingDeg);
    v = GpsGeometry::between(LAT,LON,LAT + 10000,LON);
    TEST_ASSERT_FLOAT_WITHIN(0.01f,111.195f,v.distanceM);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,0,v.bearingDeg);
}

void test_arm_observation_and_switch_interlock() {
    Scenario s;
    TEST_ASSERT_TRUE(s.nav.setWaypoint(LAT + 10000, LON, 220, false));
    s.position(0, "123519");
    s.in.armed = true;
    auto out = s.request(GpsMode::Auto);
    TEST_ASSERT_TRUE(out.homeSet);
    expectInhibit(out, GpsReason::SwitchReset);
    s.position(1000,"123520","4807.044");
    expectInhibit(s.request(GpsMode::Auto), GpsReason::SwitchReset);
    expectInhibit(s.request(GpsMode::Manual), GpsReason::Manual);
    TEST_ASSERT_TRUE(s.request(GpsMode::Auto).active);
    TEST_ASSERT_FALSE(s.nav.setWaypoint(LAT, LON, 220, false));
    TEST_ASSERT_FALSE(s.nav.clearWaypoint(false));
    s.in.armed = false;
    out = s.request(GpsMode::Auto);
    expectInhibit(out, GpsReason::Disarmed);
    TEST_ASSERT_FALSE(out.homeSet);
    TEST_ASSERT_FALSE(out.waypointSet);
    // Starting the navigation component during an existing ARM session
    // cannot capture its current position as a launch point.
    GpsGuidance late;
    s.in.armed = true;
    s.in.request = GpsMode::Manual;
    TEST_ASSERT_FALSE(late.update(s.in).homeSet);
    s.in.request = GpsMode::ReturnHome;
    expectInhibit(late.update(s.in), GpsReason::NoHome);
}

void test_no_fix_no_home_no_waypoint() {
    Scenario s;
    s.in.armed = true;
    s.request(GpsMode::Manual);
    expectInhibit(s.request(GpsMode::Auto), GpsReason::NoFix);
    s.position(1000,"123520");
    s.request(GpsMode::Manual);
    expectInhibit(s.request(GpsMode::ReturnHome), GpsReason::NoHome);
    s.in.armed = false;
    s.request(GpsMode::Manual);
    s.in.armed = true;
    TEST_ASSERT_TRUE(s.request(GpsMode::Manual).homeSet);
    expectInhibit(s.request(GpsMode::Auto), GpsReason::NoWaypoint);
    s.request(GpsMode::Manual);
    expectInhibit(s.request(GpsMode::ReturnHome), GpsReason::Arrived);
}

void test_auto_stale_exit_with_no_automatic_resume() {
    Scenario s;
    s.arm();
    auto out = s.request(GpsMode::Auto);
    TEST_ASSERT_TRUE(out.active && out.mode == GpsMode::Auto);
    TEST_ASSERT_FLOAT_WITHIN(0.1f,100.08f,out.distanceM);
    s.in.nowMs = 3999;
    TEST_ASSERT_TRUE(s.request(GpsMode::Auto).active);
    s.in.nowMs = 4000;  // Producer stopped. Consumer must expire independently.
    expectInhibit(s.request(GpsMode::Auto), GpsReason::NoFix);
    s.position(4100,"123523","4807.062");
    s.position(5100,"123524","4807.068");
    expectInhibit(s.request(GpsMode::Auto), GpsReason::SwitchReset);
    s.request(GpsMode::Manual);
    TEST_ASSERT_TRUE(s.request(GpsMode::ReturnHome).active);
    s.in.gps = s.source.feed(5200, frameGga("GPGGA,,,,,,0,00,99.99,,,,,,"));
    s.in.nowMs = 5200;
    expectInhibit(s.request(GpsMode::ReturnHome), GpsReason::NoFix);
}

void test_quality_and_heading_required() {
    Scenario s;
    s.arm();
    s.in.gps = s.source.record(2000, "123521", "4807.050,N,01131.000,E,1,05,0.9,545.4,M,46.9,M,,");
    s.in.nowMs = 2000;
    expectInhibit(s.request(GpsMode::Auto), GpsReason::WeakFix);
    s.position(3000,"123522","4807.056");
    s.request(GpsMode::Manual);
    expectInhibit(s.request(GpsMode::Auto), GpsReason::NoHeading);
    s.in.headingValid = true;
    for (float heading : {NAN, INFINITY, -1.0f, 360.0f}) {
        s.in.headingDeg = heading;
        s.request(GpsMode::Manual);
        expectInhibit(s.request(GpsMode::Auto), GpsReason::NoHeading);
    }
    s.in.headingDeg = 359.0f;
    s.request(GpsMode::Manual);
    TEST_ASSERT_FLOAT_WITHIN(0.01f,0.5f,s.request(GpsMode::Auto).targetRollDeg);
    s.in.headingDeg = 90;
    TEST_ASSERT_FLOAT_WITHIN(0.01f,-15,s.request(GpsMode::Auto).targetRollDeg);
    s.in.headingDeg = 270;
    TEST_ASSERT_FLOAT_WITHIN(0.01f,15,s.request(GpsMode::Auto).targetRollDeg);
}

void test_fault_and_override_always_inhibit_every_guidance_mode() {
    for (GpsMode m : {GpsMode::Auto, GpsMode::ReturnHome, GpsMode::EmergencyGlide}) {
        for (unsigned bit = 0; bit < 5; ++bit) {
            Scenario s;
            s.arm();
            s.position(2000,"123521","4807.050");
            TEST_ASSERT_TRUE(s.request(m).active);
            bool* gates[] = {&s.in.hardFault, &s.in.rcValid, &s.in.imuValid, &s.in.bench, &s.in.pilotOverride};
            const GpsReason results[] = {GpsReason::Fault,GpsReason::RcLost,GpsReason::ImuLost,
                                        GpsReason::Bench,GpsReason::Override};
            *gates[bit] = !*gates[bit];
            expectInhibit(s.request(m),results[bit]);
            *gates[bit] = !*gates[bit];
            expectInhibit(s.request(m),GpsReason::SwitchReset);
            s.request(GpsMode::Manual);
            TEST_ASSERT_TRUE(s.request(m).active);
        }
    }
}

void test_fence_latch_and_pilot_release() {
    Scenario s;
    TEST_ASSERT_TRUE(s.nav.setWaypoint(LAT+3000,LON,50,false));
    s.position(0,"123519");
    s.in.armed = true;
    s.request(GpsMode::Manual);
    s.position(1000,"123520","4807.044");
    TEST_ASSERT_TRUE(s.request(GpsMode::Auto).active);
    s.position(2000,"123521","4807.068");
    auto out = s.request(GpsMode::Auto);
    TEST_ASSERT_TRUE(out.fenceBreached && out.active && out.mode == GpsMode::ReturnHome);
    TEST_ASSERT_TRUE(out.reason == GpsReason::FenceReturn);
    TEST_ASSERT_FLOAT_WITHIN(0.01f,180.0f,out.bearingDeg);
    s.position(3000,"123522","4807.060");
    out = s.request(GpsMode::Auto);
    TEST_ASSERT_FALSE(out.fenceBreached);
    TEST_ASSERT_TRUE(out.mode == GpsMode::ReturnHome && out.active);
    s.position(4000,"123523","4807.042");
    expectInhibit(s.request(GpsMode::Auto), GpsReason::Arrived);
    s.request(GpsMode::Manual);
    s.position(5000,"123524","4807.070");
    out = s.request(GpsMode::Manual);
    TEST_ASSERT_TRUE(out.fenceBreached);
    expectInhibit(out, GpsReason::Manual);
}

void test_waypoint_limits_and_glide() {
    Scenario s;
    TEST_ASSERT_FALSE(s.nav.setWaypoint(LAT,LON,100,true));
    TEST_ASSERT_FALSE(s.nav.setWaypoint(900000001,LON,100,false));
    TEST_ASSERT_FALSE(s.nav.setWaypoint(LAT,-1800000001,100,false));
    for (float radius : {NAN, INFINITY, 49.9f, 2000.1f})
        TEST_ASSERT_FALSE(s.nav.setWaypoint(LAT,LON,radius,false));
    TEST_ASSERT_TRUE(s.nav.setWaypoint(LAT+10000,LON,100,false));
    s.position(0,"123519");
    s.in.armed = true;
    s.request(GpsMode::Manual);
    expectInhibit(s.request(GpsMode::Auto), GpsReason::OutsideFence);
    s.request(GpsMode::Manual);
    s.in.nowMs = 4000;
    const auto out = s.request(GpsMode::EmergencyGlide);
    TEST_ASSERT_TRUE(out.cutThrottle && out.active && out.mode == GpsMode::EmergencyGlide);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,0,out.targetRollDeg);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,0,out.targetPitchDeg);
    expectInhibit(s.request(static_cast<GpsMode>(255)), GpsReason::InvalidRequest);
}

// Closed-loop kinematic SIL. Feed NMEA bytes, never set fix.valid or a course
// manually. A constant-speed no-wind point turns according to commanded bank.
// No actuator, sensor-health, aerodynamic or flight-performance claim follows.
void test_gga_to_bank_to_track_closed_loop() {
    Scenario s;
    TEST_ASSERT_TRUE(s.nav.setWaypoint(LAT, LON+24000, 300, false));
    s.position(0,"123519");
    s.in.armed = true;
    s.request(GpsMode::Manual);
    constexpr double rad = 0.017453292519943295;
    constexpr double speed = 12.0;
    double north = 0.0, east = 0.0, track = 0.0;
    unsigned steps = 0;
    for (unsigned t = 1; t < 40; ++t) {
        north += std::cos(track) * speed;
        east += std::sin(track) * speed;
        const double latitudeMin = 7.038 + north / 1853.25;
        const double longitudeMin = 31.0 + east / (1853.25 * std::cos(LAT * 1.e-7 * rad));
        char body[100];
        std::snprintf(body, sizeof body, "GPGGA,1235%02u,48%09.6f,N,011%09.6f,E,1,08,0.9,545.4,M,46.9,M,,",
                      19 + t, latitudeMin, longitudeMin);
        s.in.nowMs = 1000 * t;
        s.in.gps = s.source.feed(s.in.nowMs, frameGga(body));
        const auto out = s.request(GpsMode::Auto);
        TEST_ASSERT_FALSE(out.fenceBreached);
        if (out.reason == GpsReason::Arrived) {
            TEST_ASSERT_FALSE(out.active);
            TEST_ASSERT_LESS_OR_EQUAL_FLOAT(GpsGuidance::ARRIVAL_RADIUS_M, out.distanceM);
            break;
        }
        TEST_ASSERT_TRUE(out.active && !out.cutThrottle && out.mode == GpsMode::Auto);
        TEST_ASSERT_LESS_OR_EQUAL_FLOAT(GpsGuidance::MAX_BANK_DEG, std::fabs(out.targetRollDeg));
        track += 9.80665 * std::tan(out.targetRollDeg * rad) / speed;
        ++steps;
    }
    TEST_ASSERT_GREATER_THAN_UINT32(10,steps);
    TEST_ASSERT_LESS_THAN_UINT32(39,steps);
    // Verify independently against the point state and intended leg.
    const double targetEast = 0.0024 * 111195.0 * std::cos(LAT * 1.e-7 * rad);
    TEST_ASSERT_TRUE(std::hypot(north, east - targetEast) < 15.1);
    std::printf("GPS_SIL steps=%u final_error_m=%.2f\n", steps, std::hypot(north, east - targetEast));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_navigation_map_uses_latched_coordinates_and_forgets_them_on_disarm);
    RUN_TEST(test_spherical_shortest_path_at_equator_and_dateline);
    RUN_TEST(test_arm_observation_and_switch_interlock);
    RUN_TEST(test_no_fix_no_home_no_waypoint);
    RUN_TEST(test_auto_stale_exit_with_no_automatic_resume);
    RUN_TEST(test_quality_and_heading_required);
    RUN_TEST(test_fault_and_override_always_inhibit_every_guidance_mode);
    RUN_TEST(test_fence_latch_and_pilot_release);
    RUN_TEST(test_waypoint_limits_and_glide);
    RUN_TEST(test_gga_to_bank_to_track_closed_loop);
    return UNITY_END();
}
