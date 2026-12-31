#include <unity.h>
#include "../gps_replay.h"
#include "../../src/drivers/gps/GpsParser.cpp"
#include "../../src/drivers/gps/GpsManager.cpp"

static const std::string reference =
    "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n";

static void test_reference_precision_and_bounds() {
    GgaReplay r;
    auto s = r.feed(123, reference);
    TEST_ASSERT_TRUE(gpsUsable(s, 123));
    TEST_ASSERT_EQUAL_INT32(481173000, s.fix.latitudeE7);
    TEST_ASSERT_EQUAL_INT32(115166667, s.fix.longitudeE7);
    TEST_ASSERT_EQUAL_UINT32(45319000, s.fix.utcMs);
    TEST_ASSERT_EQUAL_UINT8(1, s.fix.quality);
    s = r.feed(1123, frameGga("GNGGA,123520.12345,9000.000,S,18000.000,W,4,18,0.5,-2.2,M,0,M,,"));
    TEST_ASSERT_EQUAL_INT32(-900000000, s.fix.latitudeE7);
    TEST_ASSERT_EQUAL_INT32(-1800000000, s.fix.longitudeE7);
    TEST_ASSERT_EQUAL_UINT32(45320123, s.fix.utcMs);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -2.2f, s.fix.altitudeM);
    s = r.record(2123, "123521", "0000.0000,N,00000.0000,E,2,06,2.5,0,M,,,,");
    TEST_ASSERT_TRUE(gpsUsable(s, 2123));
    TEST_ASSERT_EQUAL_INT32(0, s.fix.longitudeE7);
    TEST_ASSERT_EQUAL_INT32(0, s.fix.latitudeE7);
}

static void test_malformed_fields_and_non_satellite_solutions() {
    const std::string body = "GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,";
    const char* changes[][2] = {
        {"GPGGA", "XXGGA"}, {"123519","240000"}, {"123519","236000"},
        {"123519","235960"}, {"123519", "12"}, {"123519", "123519."},
        {"4807.038","4860.000"}, {"4807.038","9000.001"}, {"4807.038","4807.0000000001"},
        {"4807.038","-807.038"}, {"4807.038","48.038"}, {"01131.000","18000.0001"},
        {"01131.000","01131.0A"}, {",N,", ",SN,"}, {",E,", ",N,"}, {",E,", ",e,"},
        {",1,08",",0,08"}, {",1,08",",3,08"}, {",1,08",",6,08"}, {",1,08",",7,08"},
        {",1,08",",8,08"}, {",1,08",",9,08"}, {",1,08",",1X,08"}, {",1,08",",1,00"},
        {",1,08",",1,02"}, {",1,08",",1,255"}, {",1,08",",1,1x"}, {"0.9,", "0,"}, {"0.9,", "NaN,"},
        {"0.9,", "655.35,"}, {"0.9,", "1e-3,"}, {"545.4,", "Inf,"}, {"545.4,", "-2001,"},
        {"545.4,", "1.2x,"}, {"545.4,", ","}, {"545.4,M", "545.4,F"}, {"46.9,", "NaN,"},
        {"46.9,M,,", "46.9,M,"}, {"46.9,M,,", "46.9,M,,,"}, {"46.9,M,,", "46.9,M,xx,"}
    };
    for (const auto& change : changes) {
        GgaReplay r;
        std::string invalid = body;
        invalid.replace(invalid.find(change[0]), strlen(change[0]), change[1]);
        TEST_ASSERT_FALSE_MESSAGE(r.feed(1000, frameGga(invalid)).fix.valid, invalid.c_str());
    }
}

static void test_exact_checksum_framing_and_resync() {
    GgaReplay r;
    const auto n = reference.find('*');
    const auto payload = reference.substr(0,n);
    for (const char* suffix : {"\n", "*\n", "*4\n", "*4G\n", "*47x\n", "*47*47\n",
                              "*47\r\r\n", "*4\r7\n", "*00\n"})
        TEST_ASSERT_FALSE(r.feed(10, payload + suffix).hasGga);
    TEST_ASSERT_FALSE(r.feed(10, payload + std::string(1,'\0') + "*47\n").fix.valid);
    TEST_ASSERT_FALSE(r.feed(10, "$" + std::string(200,'A') + "*00\n").fix.valid);
    auto s = r.feed(13, "junk$GPGGA," + reference);
    TEST_ASSERT_TRUE(gpsUsable(s, 13));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(7, s.checksumErrors);
    s = r.feed(128, payload + "*00\n");
    TEST_ASSERT_EQUAL_UINT32(13, s.lastFixMs);
}

static void test_no_fix_and_malformed_gga_cancel_previous_solution_immediately() {
    GgaReplay r;
    TEST_ASSERT_TRUE(r.feed(1000, reference).fix.valid);
    auto s = r.feed(1100, frameGga("GPGGA,,,,,,0,00,99.99,,,,,,"));
    TEST_ASSERT_TRUE(gpsGgaFresh(s,1100));
    TEST_ASSERT_FALSE(s.fix.valid);
    TEST_ASSERT_FALSE(s.courseValid);
    TEST_ASSERT_EQUAL_INT32(0, s.fix.latitudeE7);
    TEST_ASSERT_FALSE(r.feed(1200, reference).fix.valid);
    TEST_ASSERT_TRUE(r.record(2000,"123520").fix.valid);
    s = r.record(2100, "123521", "4807.038,S,01131.000,X,1,08,0.9,545.4,M,46.9,M,,");
    TEST_ASSERT_FALSE(s.fix.valid);
    TEST_ASSERT_EQUAL_UINT32(2000, s.lastGgaMs);
    r.manager.update(5000);
    TEST_ASSERT_FALSE(r.manager.status().hasGga);
}

static void test_dead_reckoning_is_not_a_fix_and_bad_nofix_is_not_live() {
    GgaReplay r;
    TEST_ASSERT_TRUE(r.feed(100, reference).fix.valid);
    auto s = r.record(1100,"123520","4807.038,N,01131.000,E,6,08,0.9,545.4,M,46.9,M,,");
    TEST_ASSERT_TRUE(gpsGgaFresh(s,1100));
    TEST_ASSERT_FALSE(gpsFixFresh(s,1100));
    TEST_ASSERT_EQUAL_INT32(0,s.fix.latitudeE7);
    TEST_ASSERT_EQUAL_INT32(0,s.fix.longitudeE7);
    TEST_ASSERT_EQUAL_UINT8(6,s.fix.quality);
    s = r.record(2100,"123521","BAD,N,01131.000,E,0,00,9.9,545.4,M,46.9,M,,");
    TEST_ASSERT_EQUAL_UINT32(1100,s.lastGgaMs);
    TEST_ASSERT_FALSE(s.fix.valid);
}

static void test_time_zero_expiry_and_untrusted_replay() {
    GgaReplay r;
    TEST_ASSERT_TRUE(r.feed(0, reference).fix.valid);
    for (uint32_t ms : {1000u, 2000u, 2999u}) {
        TEST_ASSERT_EQUAL_UINT32(0, r.feed(ms, reference).lastFixMs);
        TEST_ASSERT_TRUE(r.manager.isAvailable(ms));
    }
    TEST_ASSERT_FALSE(r.manager.isAvailable(3000));
    TEST_ASSERT_FALSE(r.feed(3000, reference).fix.valid);
    TEST_ASSERT_FALSE(r.record(3200, "123518").fix.valid);
    TEST_ASSERT_TRUE(r.record(3400, "123520").fix.valid);
}

static void test_midnight_and_millisecond_wrap() {
    GgaReplay r;
    TEST_ASSERT_TRUE(r.record(UINT32_MAX-499u, "235959.999").fix.valid);
    auto s = r.record(500, "000000.999");
    TEST_ASSERT_EQUAL_UINT32(500, s.lastFixMs);
    TEST_ASSERT_EQUAL_UINT32(999, s.fix.utcMs);
    TEST_ASSERT_FALSE(r.manager.capabilities(3500).gpsAvailable);
    TEST_ASSERT_TRUE(r.manager.capabilities(3499).gpsAvailable);
    GgaReplay wrap;
    wrap.feed(UINT32_MAX-9u, reference);
    wrap.manager.update(2989);
    TEST_ASSERT_TRUE(wrap.manager.isAvailable());
    wrap.manager.update(2990);
    TEST_ASSERT_FALSE(wrap.manager.isAvailable());
}

static void test_weak_fix_not_usable() {
    GgaReplay r;
    auto s = r.record(0, "123519", "4807.038,N,01131.000,E,1,05,0.9,545.4,M,46.9,M,,");
    TEST_ASSERT_TRUE(gpsFixFresh(s, 0));
    TEST_ASSERT_FALSE(r.manager.capabilities().gpsAvailable);
    s = r.record(1000, "123520", "4807.038,N,01131.000,E,1,06,2.51,545.4,M,46.9,M,,");
    TEST_ASSERT_TRUE(gpsFixFresh(s, 1000));
    TEST_ASSERT_FALSE(gpsUsable(s, 1000));
    s = r.record(2000, "123521", "4807.038,N,01131.000,E,1,06,2.50,545.4,M,46.9,M,,");
    TEST_ASSERT_TRUE(gpsUsable(s, 2000));
}

static void test_uart_bound_and_invalidation() {
    GgaReplay r;
    r.port.bytes = std::string(GpsManager::READ_BUDGET, 'x') + reference;
    r.manager.update(1000);
    TEST_ASSERT_EQUAL_UINT32(GpsManager::READ_BUDGET, r.port.reads);
    TEST_ASSERT_FALSE(r.manager.isAvailable());
    r.manager.update(1020);
    TEST_ASSERT_TRUE(r.manager.isAvailable());
    const std::string second = frameGga("GPGGA,123520,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,");
    r.feed(1040, second.substr(0,11));
    r.manager.invalidate();
    TEST_ASSERT_FALSE(r.manager.status().hasGga);
    TEST_ASSERT_FALSE(r.feed(1080, second.substr(11)).fix.valid);
    TEST_ASSERT_FALSE(r.feed(1120, reference).fix.valid);
    TEST_ASSERT_TRUE(r.feed(1200, second).fix.valid);
    TEST_ASSERT_EQUAL_UINT32(1, r.port.starts);
    r.manager.init(&r.port, false);
    r.manager.update(1500);
    TEST_ASSERT_FALSE(r.manager.status().enabled);
    TEST_ASSERT_FALSE(r.manager.isAvailable());
    TEST_ASSERT_EQUAL_UINT32(1, r.port.starts);
    r.manager.init(nullptr, true);
    r.manager.update(2000);
    TEST_ASSERT_FALSE(r.manager.isAvailable());
}

static void test_course_requires_motion_and_recent_fixes() {
    GgaReplay r;
    TEST_ASSERT_FALSE(r.record(0,"123519").courseValid);
    TEST_ASSERT_FALSE(r.record(1000,"123520").courseValid);
    auto s = r.record(2000,"123521","4807.044,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,");
    TEST_ASSERT_TRUE(s.courseValid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,0,s.courseDeg);
    s = r.record(3000,"123522","4807.044,N,01131.010,E,1,08,0.9,545.4,M,46.9,M,,");
    TEST_ASSERT_TRUE(s.courseValid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f,90,s.courseDeg);
    TEST_ASSERT_FALSE(r.record(4000,"123523","4907.044,N,01131.010,E,1,08,0.9,545.4,M,46.9,M,,").courseValid);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_reference_precision_and_bounds);
    RUN_TEST(test_malformed_fields_and_non_satellite_solutions);
    RUN_TEST(test_exact_checksum_framing_and_resync);
    RUN_TEST(test_no_fix_and_malformed_gga_cancel_previous_solution_immediately);
    RUN_TEST(test_dead_reckoning_is_not_a_fix_and_bad_nofix_is_not_live);
    RUN_TEST(test_time_zero_expiry_and_untrusted_replay);
    RUN_TEST(test_midnight_and_millisecond_wrap);
    RUN_TEST(test_weak_fix_not_usable);
    RUN_TEST(test_uart_bound_and_invalidation);
    RUN_TEST(test_course_requires_motion_and_recent_fixes);
    return UNITY_END();
}
