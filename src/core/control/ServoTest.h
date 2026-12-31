#pragma once
#include "board/Config.h"
#include "../../drivers/Output.h"

// One producer (the MAVLink task), one consumer (the flight task).
// The request remains immutable until the consumer releases the slot.
class ServoTest {
  public:
    bool request(uint8_t surface, uint16_t pulseUs, uint16_t durationMs, uint32_t nowUs) {
        if (surface > 3 || pulseUs < PWM_MIN || pulseUs > PWM_MAX ||
            durationMs < 100 || durationMs > 1500 || active()) return false;

        _surface = surface;
        _pulse = pulseUs;
        _start = _lastSample = nowUs;
        _duration = (uint32_t)durationMs * 1000U;
        __atomic_store_n(&_state, Running, __ATOMIC_RELEASE);
        return true;
    }

    bool active() const {
        return __atomic_load_n(&_state, __ATOMIC_ACQUIRE) != Idle;
    }

    void cancel() {
        // Do not free a slot while the flight task could still be reading
        // the request. Only sample() returns ownership to the producer.
        uint8_t expected = Running;
        __atomic_compare_exchange_n(&_state, &expected, Cancelled, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    }

    bool sample(uint32_t nowUs, bool blocked, uint8_t& surface, uint16_t& pulseUs) {
        const uint8_t state = __atomic_load_n(&_state, __ATOMIC_ACQUIRE);
        if (state == Idle) return false;
        // A stopped flight task lets the alarm return to safe pulses. Never
        // move the surface again just because the task subsequently resumed.
        if (state == Cancelled || blocked || (uint32_t)(nowUs - _start) >= _duration ||
            (uint32_t)(nowUs - _lastSample) >= ServoPwm::TIMEOUT_US) {
            __atomic_store_n(&_state, Idle, __ATOMIC_RELEASE);
            return false;
        }
        _lastSample = nowUs;
        surface = _surface;
        pulseUs = _pulse;
        return true;
    }

  private:
    enum : uint8_t { Idle, Running, Cancelled };
    uint8_t _state = Idle;
    uint32_t _lastSample = 0;
    uint8_t _surface = 0;
    uint16_t _pulse = PWM_NEUTRAL;
    uint32_t _start = 0;
    uint32_t _duration = 0;
};
