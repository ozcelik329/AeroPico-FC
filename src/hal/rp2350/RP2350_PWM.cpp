#include "RP2350_PWM.h"
#include "../../drivers/Output.h"
#include "../../core/data/SeqlockTopic.h"
#include <hardware/clocks.h>
#include <hardware/gpio.h>
#include <hardware/pwm.h>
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

void setLevels(const HALPwmOutputs& outputs) {
    // pwm_init owns both channels of each configured slice. Keep any unused
    // channel at zero. On RP2350 even GPIOs select A and odd GPIOs select B.
    struct SliceLevels {
        uint slice;
        uint16_t channel[2];
    };
    SliceLevels groups[4] = {};
    uint count = 0;
    const auto assign = [&](uint8_t pin, uint16_t level) {
        const uint slice = pwm_gpio_to_slice_num(pin);
        uint i = 0;
        while (i < count && groups[i].slice != slice) ++i;
        if (i == count) groups[count++].slice = slice;
        groups[i].channel[pin & 1u] = level;
    };
    assign(pins.throttle, outputs.throttle);
    assign(pins.aileron, outputs.aileron);
    assign(pins.elevator, outputs.elevator);
    assign(pins.rudder, outputs.rudder);

    // A full CC store is idempotent when the alarm and task both go safe.
    // Per-channel read/XOR/write can restore the old pulse in that race.
    for (uint i = 0; i < count; ++i) {
        const auto& group = groups[i];
        pwm_set_both_levels(group.slice, group.channel[0], group.channel[1]);
    }
}

// The IRQ normally updates the running hardware. A stalled flight task cannot
// leave throttle latched. Compare registers take effect at the next wrap.
bool serviceCommand(repeating_timer*) {
    static uint32_t consumedSequence = 0;
    static Command latest = {};
    static bool live = false;
    // If we interrupt a publication, retain the last complete frame only
    // until its original deadline. Never revive it after the timer wraps.
    if (pending.sequence() != consumedSequence && pending.read(latest, &consumedSequence)) {
        live = true;
    }
    const uint32_t now = time_us_32();
    if (live && (ServoPwm::expired(now, latest.timestampUs) ||
                 latest.generation != __atomic_load_n(&outputGeneration, __ATOMIC_ACQUIRE))) {
        live = false;
    }
    setLevels(live ? latest.outputs : ServoPwm::safeOutputs());
    // Also cover disarm during a register write if the alarm runs on another core.
    if (live && latest.generation != __atomic_load_n(&outputGeneration, __ATOMIC_ACQUIRE)) {
        live = false;
        setLevels(ServoPwm::safeOutputs());
    }
    __atomic_store_n(&lastServiceUs, now, __ATOMIC_RELEASE);
    return true;
}
}

void RP2350PWM::configurePins(const ServoPinConfig& config, bool valid) {
    if (__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    pins = config;
    configured = valid && BoardPins::distinctPwmChannels(config);
}

void RP2350PWM::init() {
    if (!configured || __atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    const float divider = (float)clock_get_hz(clk_sys) / 1000000.0f;
    if (divider < 1.0f || divider >= 256.0f) return;
    pwm_config config = pwm_get_default_config();
    pwm_config_set_clkdiv(&config, divider);
    pwm_config_set_wrap(&config, ServoPwm::WRAP);

    const uint8_t gpios[] = {pins.aileron, pins.elevator, pins.rudder, pins.throttle};
    uint32_t sliceMask = 0;
    for (uint8_t pin : gpios) {
        const uint slice = pwm_gpio_to_slice_num(pin);
        if (sliceMask & (1u << slice)) continue;
        pwm_init(slice, &config, false);
        pwm_set_counter(slice, ServoPwm::WRAP);
        sliceMask |= 1u << slice;
    }
    setLevels(ServoPwm::safeOutputs());
    __atomic_store_n(&lastServiceUs, time_us_32(), __ATOMIC_RELEASE);
    if (!add_repeating_timer_us(-2000, serviceCommand, nullptr, &commandTimer)) return;

    for (uint8_t pin : gpios) gpio_set_function(pin, GPIO_FUNC_PWM);
    for (uint slice = 0; sliceMask; ++slice, sliceMask >>= 1) {
        if (sliceMask & 1u) pwm_set_enabled(slice, true);
    }
    __atomic_store_n(&started, true, __ATOMIC_RELEASE);
}

void RP2350PWM::invalidate() {
    __atomic_add_fetch(&outputGeneration, 1u, __ATOMIC_ACQ_REL);
    if (__atomic_load_n(&started, __ATOMIC_ACQUIRE)) setLevels(ServoPwm::safeOutputs());
}

void RP2350PWM::beginFrame() {
    _frameGeneration = __atomic_load_n(&outputGeneration, __ATOMIC_ACQUIRE);
}

void RP2350PWM::write(const HALPwmOutputs& outputs) {
    if (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    if (!isReady()) {
        // Reciprocal guard if the alarm itself fails and the task is alive.
        const HALPwmOutputs safe = ServoPwm::safeOutputs();
        pending.publish({safe, time_us_32(), _frameGeneration});
        setLevels(safe);
        return;
    }
    pending.publish({ServoPwm::clampOutputs(outputs), time_us_32(), _frameGeneration});
}

bool RP2350PWM::isReady() const {
    if (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return false;
    const uint32_t last = __atomic_load_n(&lastServiceUs, __ATOMIC_ACQUIRE);
    return !ServoPwm::expired(time_us_32(), last);
}
