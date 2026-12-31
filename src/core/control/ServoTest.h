#pragma once
#include "board/Config.h"

// One producer (the MAVLink task), one consumer (the flight task).
// The request remains immutable until the consumer releases the slot.
class ServoTest {
  public:
    bool request(uint8_t surface, uint16_t pulseUs, uint16_t durationMs, uint32_t nowUs) {
        if (surface > 3 || pulseUs < PWM_MIN || pulseUs > PWM_MAX ||
            durationMs < 100 || durationMs > 1500 || active()) return false;

        _surface = surface;
        _pulse = pulseUs;
        _start = nowUs;
        _duration = (uint32_t)durationMs * 1000U;
        __atomic_store_n(&_active, true, __ATOMIC_RELEASE);
        return true;
    }

    bool active() const {
        return __atomic_load_n(&_active, __ATOMIC_ACQUIRE);
    }

    bool sample(uint32_t nowUs, bool armed, uint8_t& surface, uint16_t& pulseUs) {
        if (!active()) return false;
        if (armed || (uint32_t)(nowUs - _start) >= _duration) {
            __atomic_store_n(&_active, false, __ATOMIC_RELEASE);
            return false;
        }
        surface = _surface;
        pulseUs = _pulse;
        return true;
    }

  private:
    bool _active = false;
    uint8_t _surface = 0;
    uint16_t _pulse = PWM_NEUTRAL;
    uint32_t _start = 0;
    uint32_t _duration = 0;
};
