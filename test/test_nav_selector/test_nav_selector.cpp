#include <unity.h>
#include "app/NavSelector.h"

namespace {
NavSelector::Selection hold(NavSelector& s, uint32_t& tick, int nav, int glide, uint32_t seq = 1) {
    NavSelector::Selection status;
    for (int i = 0; i < 30; ++i) {
        status = s.read(nav, glide, tick, seq, true, false);
        tick += 12;
    }
    return status;
}
void boot_and_stuck_switches_do_not_select_guidance() {
    NavSelector s;
    uint32_t t = 0;
    TEST_ASSERT_TRUE(hold(s, t, 1500, 1500).block);
    TEST_ASSERT_TRUE(hold(s, t, 2000, 1000).block);
    TEST_ASSERT_TRUE(hold(s, t, 1000, 2000).block);
    for (int i = 0; i < 1000; ++i) s.read(1000, 1000, t, 1, true, false);
    TEST_ASSERT_TRUE(hold(s, t, 1500, 1000).block);
}
void selection_waits_for_stable_physical_frames_and_resets_on_override() {
    NavSelector s;
    uint32_t t = UINT32_MAX - 200;
    TEST_ASSERT_FALSE(hold(s, t, 1000, 1000).block);
    TEST_ASSERT_TRUE(s.read(1500, 1000, t, 1, true, false).mode == GpsMode::Manual);
    TEST_ASSERT_TRUE(hold(s, t, 1500, 1000).mode == GpsMode::Auto);
    TEST_ASSERT_TRUE(s.read(1500, 1000, t, 1, true, true).block);
    TEST_ASSERT_TRUE(hold(s, t, 1500, 1000).block);
    hold(s, t, 1000, 1000);
    TEST_ASSERT_TRUE(hold(s, t, 2000, 1000).mode == GpsMode::ReturnHome);
    TEST_ASSERT_TRUE(hold(s, t, 1000, 2000).block);
    hold(s, t, 1000, 1000);
    TEST_ASSERT_TRUE(hold(s, t, 1000, 2000).mode == GpsMode::EmergencyGlide);
    TEST_ASSERT_TRUE(hold(s, t, 1000, 2000, 3).block);
}
void dropouts_and_ambiguous_switches_require_new_release() {
    NavSelector s;
    uint32_t t = 0;
    for (int invalid : {0, 999, 1201, 1399, 1601, 1799, 2001}) {
        hold(s, t, 1000, 1000);
        TEST_ASSERT_TRUE(s.read(invalid, 1000, t, 1, true, false).block);
        TEST_ASSERT_TRUE(hold(s, t, 1500, 1000).block);
    }
    hold(s, t, 1000, 1000);
    t += 120;
    TEST_ASSERT_TRUE(hold(s, t, 1500, 1000).block);
    hold(s, t, 1000, 1000);
    TEST_ASSERT_TRUE(s.read(1500, 1000, t, 1, false, false).block);
    TEST_ASSERT_TRUE(hold(s, t, 1500, 1000).block);
}
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(boot_and_stuck_switches_do_not_select_guidance);
    RUN_TEST(selection_waits_for_stable_physical_frames_and_resets_on_override);
    RUN_TEST(dropouts_and_ambiguous_switches_require_new_release);
    return UNITY_END();
}
