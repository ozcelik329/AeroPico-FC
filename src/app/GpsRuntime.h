#pragma once

#include "../core/control/GpsGuidance.h"
#include "../drivers/gps/GpsManager.h"
#include "../hal/rp2350/RP2350_UART.h"
#include "NavSelector.h"

#ifndef AEROPICO_NAV_OUTPUTS
#define AEROPICO_NAV_OUTPUTS 0
#endif
#if AEROPICO_NAV_OUTPUTS && (AEROPICO_BENCH || !WATCHDOG_HARDWARE_ENABLED)
#error "Guidance cannot control outputs in diagnostics or without a watchdog"
#endif

// Serial2 is dedicated to GPS. The sensor task owns RX and the guidance
// calculation. The higher priority telemetry task on core 0 may stage a
// waypoint only while disarmed, outside the serialized publish section.
class MavlinkHandler;
class GpsRuntime {
  public:
    explicit GpsRuntime(GpsManager& gps) : _gps(gps) {}
    void begin(bool enabled, bool pinsValid);
    void poll();
    void report(MavlinkHandler& link);
    void apply(FlightData& data, const RcInputState& rc, uint16_t nav, uint16_t glide);
    bool stage(int32_t lat, int32_t lon, float fenceM, bool armed);
    GpsGuidanceOutput guidance() const { return _result; }
    static constexpr bool controlsEnabled() { return AEROPICO_NAV_OUTPUTS != 0; }
    bool enabled() const { return _enabled; }
  private:
    GpsManager& _gps;
    RP2350UART _uart{Serial2, PIN_GPS_RX, PIN_GPS_TX};
    GpsGuidance _guidance;
    GpsGuidanceOutput _result{};
    NavSelector _selector;
    uint32_t _lastPublishedUs = 0;
    bool _published = false;
    uint32_t _lastReport = 0;
    uint32_t _lastPoll = 0;
    uint32_t _lastEpoch = 0;
    bool _enabled = false;
};
