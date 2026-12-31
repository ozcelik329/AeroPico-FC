#pragma once
#include "../core/control/GpsGuidance.h"

// CH1..8 are remappable pilot controls. CH9/10 are dedicated switches.
// Unassigned channels commonly sit at their midpoint. Both switches must
// first be held LOW on multiple distinct physical frames after each arm.
class NavSelector {
  public:
    struct Selection {
        GpsMode mode = GpsMode::Manual;
        bool block = true;
    };

    Selection read(uint16_t nav, uint16_t glide, uint32_t sampleMs,
                   uint32_t armSequence, bool healthy, bool overrideActive) {
        if (armSequence != _epoch || !healthy || overrideActive || !(armSequence & 1u)) {
            _epoch = armSequence;
            reset();
            return {};
        }
        const bool navLow = low(nav);
        const bool glideLow = low(glide);
        if (navLow && glideLow) {
            _engaged = false;
            if (!_releasing || sampleMs - _lastMs >= 100u) {
                _releasing = true;
                _ready = false;
                _candidate = GpsMode::Manual;
                _start = sampleMs;
            }
            _lastMs = sampleMs;
            if (sampleMs - _start >= 250u) _ready = true;
            return {GpsMode::Manual, !_ready};
        }
        _releasing = false;
        if (!_ready || sampleMs - _lastMs >= 100u) {
            reset();
            return {};
        }
        _lastMs = sampleMs;
        GpsMode wanted = GpsMode::Manual;
        if (glideLow && nav >= 1400 && nav <= 1600) wanted = GpsMode::Auto;
        if (glideLow && high(nav)) wanted = GpsMode::ReturnHome;
        if (navLow && high(glide)) wanted = GpsMode::EmergencyGlide;
        // Never reinterpret an ambiguous switch transition or jump directly
        // from one active mode to another. Release to both LOW to request again.
        if (wanted == GpsMode::Manual || (_engaged && _candidate != wanted)) {
            reset();
            return {};
        }
        if (wanted != _candidate) {
            _candidate = wanted;
            _start = sampleMs;
        }
        if (sampleMs - _start < 250u) return {GpsMode::Manual, false};
        _engaged = true;
        return {wanted, false};
    }
    void reset() {
        _ready = _releasing = _engaged = false;
        _candidate = GpsMode::Manual;
    }
  private:
    static bool low(uint16_t v) { return v >= 1000 && v <= 1200; }
    static bool high(uint16_t v) { return v >= 1800 && v <= 2000; }
    uint32_t _epoch = 0, _lastMs = 0, _start = 0;
    bool _ready = false, _releasing = false, _engaged = false;
    GpsMode _candidate = GpsMode::Manual;
};
