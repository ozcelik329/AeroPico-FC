// Execute the opcodes shipped to the SM, not a waveform inferred from the PID
// output. Scope and load measurements still require a physical Pico 2.
#include <unity.h>
#include "drivers/Output.cpp"
#include "hal/rp2350/RP2350_PWM.cpp"

namespace {
struct Machine {
    uint32_t osr, isr, x = 0, y = 0;
    uint pc = 0;
    uint64_t clock = 0;
    uint32_t next = 0;
    bool high = false;
    explicit Machine(uint32_t safe) : osr(safe), isr(safe) {}

    void step() {
        const uint op = servo_frame_program_instructions[pc];
        uint after = pc == servo_frame_wrap ? servo_frame_wrap_target : pc + 1;
        switch (op & 0xe0ffu) {
            case 0x6030: x = osr & 65535u; osr >>= 16; break;
            case 0x6050: y = osr & 65535u; osr >>= 16; break;
            case 0xe001: high = true; break;
            case 0xe000: high = false; break;
            case 0xa026: x = isr; break;
            case 0x8080: osr = next ? next : x; next = 0; break;
            case 0xa027: x = osr; break;
            default:
                if ((op & 0xe0e0u) == 0x40u) { if (x-- != 0) after = op & 31; }
                else if ((op & 0xe0e0u) == 0x80u) { if (y-- != 0) after = op & 31; }
                else TEST_FAIL_MESSAGE("Unhandled PIO instruction");
        }
        pc = after;
        clock += 1 + ((op >> 8) & 31);
    }
    uint64_t edge(bool state) {
        const uint64_t start = clock;
        while (clock - start < 61000) {
            const auto t = clock;
            step();
            if (high == state) return t;
        }
        return UINT64_MAX;
    }
};

void test_every_width_and_lost_update_at_frame_boundary() {
    for (uint32_t idle : {1000u, 1500u}) {
        Machine m(packPulse(idle));
        auto rise = m.edge(true);
        TEST_ASSERT_EQUAL_UINT32(2, rise);
        TEST_ASSERT_EQUAL_UINT32(idle * 3, m.edge(false) - rise);
        for (uint32_t us = 1000; us <= 2000; ++us) {
            m.next = packPulse(us);
            auto nextRise = m.edge(true);
            TEST_ASSERT_EQUAL_UINT32(60000, nextRise - rise);
            TEST_ASSERT_EQUAL_UINT32(us * 3, m.edge(false) - nextRise);
            rise = nextRise;
        }
        // Neither task nor alarm writes another command. ISR must win.
        for (unsigned i=0; i<3; ++i) {
            auto nextRise = m.edge(true);
            TEST_ASSERT_EQUAL_UINT32(60000, nextRise - rise);
            TEST_ASSERT_EQUAL_UINT32(idle * 3, m.edge(false) - nextRise);
            rise = nextRise;
        }
    }
}

void test_cancel_during_low_period_replaces_an_earlier_command() {
    Machine m(packPulse(1000));
    m.edge(true);
    m.edge(false);
    m.next = packPulse(1850);
    while (m.clock < 59000) m.step();
    m.next = packPulse(1000);
    const auto rise = m.edge(true);
    TEST_ASSERT_EQUAL_UINT32(60002, rise);
    TEST_ASSERT_EQUAL_UINT32(3000, m.edge(false) - rise);
}

// A FIFO write can supersede queued data up to the last PULL. It cannot
// retract a command already sampled by the SM at the frame boundary.
void test_cancel_at_last_pull_or_one_cycle_later() {
    for (const uint64_t cancelAt : {59997u, 59998u}) {
        Machine m(packPulse(1000));
        m.edge(true);
        m.edge(false);
        while (m.clock < 12000) m.step();
        m.next = packPulse(1880);
        while (m.clock < cancelAt) m.step();
        m.next = packPulse(1000);
        auto rise = m.edge(true);
        TEST_ASSERT_EQUAL_UINT32(60002, rise);
        TEST_ASSERT_EQUAL_UINT32((cancelAt == 59997 ? 1000 : 1880) * 3, m.edge(false) - rise);
        rise = m.edge(true);
        TEST_ASSERT_EQUAL_UINT32(120002, rise);
        TEST_ASSERT_EQUAL_UINT32(3000, m.edge(false) - rise);
    }
}

void test_pio_routes_nonconsecutive_pins_and_expires_buffered_throttle() {
    RP2350PWM driver;
    RP2350PWM::configurePins({17,15,19,22}, true);
    mockAcceptTimer = true;
    driver.init();
    TEST_ASSERT_TRUE(driver.isReady());
    TEST_ASSERT_EQUAL(1000,simServo::pulse(22));
    TEST_ASSERT_EQUAL(0,simServo::pulse(16));
    driver.beginFrame();
    driver.write({1750,1300,1550,1600});
    mockTimer(nullptr);
    TEST_ASSERT_EQUAL(1300,simServo::pulse(17));
    TEST_ASSERT_EQUAL(1550,simServo::pulse(15));
    TEST_ASSERT_EQUAL(1600,simServo::pulse(19));
    TEST_ASSERT_EQUAL(1750,simServo::pulse(22));
    RP2350PWM::invalidate();
    driver.write({1900,1100,1200,1300}); // in flight at time of cancel
    mockTimer(nullptr);
    TEST_ASSERT_EQUAL(1000,simServo::pulse(22));
    for (int pin : {17,15,19}) TEST_ASSERT_EQUAL(1500,simServo::pulse(pin));
}
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_every_width_and_lost_update_at_frame_boundary);
    RUN_TEST(test_cancel_during_low_period_replaces_an_earlier_command);
    RUN_TEST(test_cancel_at_last_pull_or_one_cycle_later);
    RUN_TEST(test_pio_routes_nonconsecutive_pins_and_expires_buffered_throttle);
    return UNITY_END();
}
