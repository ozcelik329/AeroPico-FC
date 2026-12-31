#include <unity.h>
#include "board/PinValidation.h"

static void test_uart1_ownership_is_checked_for_every_pin_role() {
    uint8_t roles[] = {16, 17, 18, 19, 4, 5, 22};
    auto routed = [&](bool enabled) {
        return BoardPins::gpsRouteValid(enabled, {roles[0], roles[1], roles[2], roles[3]},
                                         roles[4], roles[5], roles[6]);
    };
    TEST_ASSERT_TRUE(routed(true));
    for (uint8_t& pin : roles) {
        const uint8_t old = pin;
        for (uint8_t uartPin : {PIN_GPS_TX, PIN_GPS_RX}) {
            pin = uartPin;
            TEST_ASSERT_FALSE(routed(true));
            TEST_ASSERT_TRUE(routed(false));
        }
        pin = old;
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_uart1_ownership_is_checked_for_every_pin_role);
    return UNITY_END();
}
