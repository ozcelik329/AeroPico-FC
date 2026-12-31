#include "RP2350_PWM.h"
#include "../../drivers/Output.h"
#include "../../drivers/servo_frame.pio.h"
#include "../../core/data/SeqlockTopic.h"
#include <hardware/clocks.h>
#include <pico/critical_section.h>
#include <pico/time.h>

namespace {
struct Command {
    HALPwmOutputs outputs;
    uint32_t timestampUs;
    uint32_t generation;
};

ServoPinConfig pins = {};
bool configured = false;
bool started = false;
uint32_t lastServiceUs = 0;
uint32_t outputGeneration = 0;
SeqlockTopic<Command> pending;
repeating_timer commandTimer;
critical_section_t writers;
constexpr uint32_t PIO_HZ = 3000000;
constexpr uint CHANNEL_COUNT = 4;
static_assert(ServoPwm::FRAME_US == 20000 && PWM_MIN >= 2 &&
              PWM_MAX <= ServoPwm::FRAME_US - 3, "Invalid servo timing");

// Every PIO0 state machine uses the same 9 instructions. PIO1 is reserved
// for telemetry. There is never a wait for FIFO space or a queue of frames.
uint32_t packPulse(uint16_t width) {
    return ((ServoPwm::FRAME_US - width - 3u) << 16) | (width - 2u);
}

void putLatest(uint sm, uint16_t width) {
    // During the high pulse the SM does not drain its FIFO. Invalidate
    // a pending word before replacing it, including on DISARM.
    if (!pio_sm_is_tx_fifo_empty(pio0, sm)) pio_sm_clear_fifos(pio0, sm);
    pio_sm_put(pio0, sm, packPulse(width));
}

void setLevels(const HALPwmOutputs& out) {
    putLatest(3, out.throttle);
    putLatest(0, out.aileron);
    putLatest(1, out.elevator);
    putLatest(2, out.rudder);
}

bool serviceCommand(repeating_timer*) {
    static uint32_t consumedSequence = 0;
    static Command latest = {};
    static bool live = false;
    if (pending.sequence() != consumedSequence && pending.read(latest, &consumedSequence)) {
        live = true;
    }
    // Only protect the generation check and the four non-blocking writes.
    // A cancellation on either core must be final for its generation.
    critical_section_enter_blocking(&writers);
    const uint32_t now = time_us_32();
    if (live && (ServoPwm::expired(now, latest.timestampUs) ||
                 latest.generation != __atomic_load_n(&outputGeneration, __ATOMIC_ACQUIRE))) {
        live = false;
    }
    setLevels(live ? latest.outputs : ServoPwm::safeOutputs());
    __atomic_store_n(&lastServiceUs, now, __ATOMIC_RELEASE);
    critical_section_exit(&writers);
    return true;
}

void releaseResources(uint claimed, int offset) {
    while (claimed) {
        const uint sm = --claimed;
        pio_sm_set_enabled(pio0, sm, false);
        pio_sm_unclaim(pio0, sm);
    }
    if (offset >= 0) pio_remove_program(pio0, &servo_frame_program, uint(offset));
}
}

void RP2350PWM::configurePins(const ServoPinConfig& config, bool valid) {
    if (__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    pins = config;
    configured = valid && BoardPins::distinctPwmChannels(config);
}

void RP2350PWM::init() {
    if (!configured || __atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    const float divider = float(clock_get_hz(clk_sys)) / PIO_HZ;
    if (divider < 1.0f || divider >= 65536.0f) return;
    // Claim all four or leave every pad untouched. No fallback to a second
    // output driver and no partial allocation if another PIO client is active.
    for (uint i = 0; i < CHANNEL_COUNT; ++i) {
        const int sm = pio_claim_unused_sm(pio0, false);
        if (sm != int(i)) {
            if (sm >= 0) pio_sm_unclaim(pio0, uint(sm));
            releaseResources(i, -1);
            return;
        }
    }
    const int offset = pio_add_program(pio0, &servo_frame_program);
    if (offset < 0) {
        releaseResources(CHANNEL_COUNT, -1);
        return;
    }
    const uint8_t gpios[] = {pins.aileron, pins.elevator, pins.rudder, pins.throttle};
    const auto safe = ServoPwm::safeOutputs();
    const uint16_t startup[] = {safe.aileron, safe.elevator, safe.rudder, safe.throttle};
    for (uint sm = 0; sm < CHANNEL_COUNT; ++sm) {
        const uint pin = gpios[sm];
        auto config = servo_frame_program_get_default_config(offset);
        sm_config_set_set_pins(&config, pin, 1);
        sm_config_set_out_shift(&config, true, false, 32);
        sm_config_set_clkdiv(&config, divider);
        if (pio_sm_init(pio0, sm, offset, &config) != 0 ||
            pio_sm_set_consecutive_pindirs(pio0, sm, pin, 1, true) != 0) {
            releaseResources(CHANNEL_COUNT, offset);
            return;
        }
        pio_sm_exec(pio0, sm, pio_encode_set(pio_pins, 0));
        pio_sm_put(pio0, sm, packPulse(startup[sm]));
        pio_sm_exec(pio0, sm, pio_encode_pull(false, false));
        pio_sm_exec(pio0, sm, pio_encode_mov(pio_isr, pio_osr));
    }
    critical_section_init(&writers);
    __atomic_store_n(&lastServiceUs, time_us_32(), __ATOMIC_RELEASE);
    if (!add_repeating_timer_us(-2000, serviceCommand, nullptr, &commandTimer)) {
        critical_section_deinit(&writers);
        releaseResources(CHANNEL_COUNT, offset);
        return;
    }
    for (uint8_t pin : gpios) pio_gpio_init(pio0, pin);
    pio_enable_sm_mask_in_sync(pio0, (1u << CHANNEL_COUNT) - 1u);
    __atomic_store_n(&started, true, __ATOMIC_RELEASE);
}

void RP2350PWM::invalidate() {
    __atomic_add_fetch(&outputGeneration, 1u, __ATOMIC_ACQ_REL);
    if (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    critical_section_enter_blocking(&writers);
    setLevels(ServoPwm::safeOutputs());
    critical_section_exit(&writers);
}

void RP2350PWM::beginFrame() {
    _frameGeneration = __atomic_load_n(&outputGeneration, __ATOMIC_ACQUIRE);
}

void RP2350PWM::write(const HALPwmOutputs& outputs) {
    if (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    if (!isReady()) {
        const auto safe = ServoPwm::safeOutputs();
        pending.publish({safe, time_us_32(), _frameGeneration});
        critical_section_enter_blocking(&writers);
        setLevels(safe);
        critical_section_exit(&writers);
        return;
    }
    pending.publish({ServoPwm::clampOutputs(outputs), time_us_32(), _frameGeneration});
}

bool RP2350PWM::isReady() const {
    if (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return false;
    const uint32_t last = __atomic_load_n(&lastServiceUs, __ATOMIC_ACQUIRE);
    return !ServoPwm::expired(time_us_32(), last);
}
