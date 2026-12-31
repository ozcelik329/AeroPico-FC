#pragma once
#include <stdint.h>
// Register model only. Actual waveform quality requires a scope.
struct pwm_config { float divider; uint16_t wrap; };
struct MockSlice {
    pwm_config config;
    bool enabled;
    unsigned initCount;
    uint16_t counter;
    uint16_t levels[2];
};
inline MockSlice mockSlices[8] = {};
inline pwm_config pwm_get_default_config() { return {1, 65535}; }
inline void pwm_config_set_clkdiv(pwm_config* c, float d) { c->divider = d; }
inline void pwm_config_set_wrap(pwm_config* c, uint16_t w) { c->wrap = w; }
inline unsigned pwm_gpio_to_slice_num(unsigned pin) { return (pin / 2) % 8; }
inline void pwm_init(unsigned i, const pwm_config* c, bool enabled) {
    mockSlices[i].config = *c;
    mockSlices[i].enabled = enabled;
    ++mockSlices[i].initCount;
}
inline void pwm_set_gpio_level(unsigned pin, uint16_t level) {
    mockSlices[pwm_gpio_to_slice_num(pin)].levels[pin % 2] = level;
}
inline void pwm_set_counter(unsigned i, uint16_t counter) { mockSlices[i].counter = counter; }
inline void pwm_set_enabled(unsigned i, bool enabled) { mockSlices[i].enabled = enabled; }
inline void pwm_set_both_levels(unsigned slice, uint16_t a, uint16_t b) {
    mockSlices[slice].levels[0] = a;
    mockSlices[slice].levels[1] = b;
}
