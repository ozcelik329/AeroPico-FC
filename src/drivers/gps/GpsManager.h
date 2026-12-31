#pragma once

#include "board/Config.h"
#include "../../hal/HAL_UART.h"
#include "../../types.h"
#include "../../core/data/SeqlockTopic.h"
#include "GpsParser.h"

class GpsManager {
  public:
    // init/update/invalidate are single-writer operations. Never restart an
    // already-running UART to recover from stale or malformed input.
    void init(IHALUART* uart, bool enabled = GPS_MODULE_ENABLED, uint32_t baud = GPS_UART_BAUD);
    void update(uint32_t nowMs);
    void invalidate();
    GpsStatus status() const;
    bool isAvailable() const;
    bool isAvailable(uint32_t nowMs) const { return gpsUsable(status(), nowMs); }
    SensorCapabilityStatus capabilities() const;
    SensorCapabilityStatus capabilities(uint32_t nowMs) const;
    static constexpr unsigned READ_BUDGET = 96;

  private:
    void consume(const GpsFix& fix, uint32_t nowMs);
    void estimateCourse(uint32_t nowMs);
    void loseFix();
    IHALUART* _uart = nullptr;
    GpsParser _parser;
    GpsStatus _status{};
    SeqlockTopic<GpsStatus> _published;
    bool _haveUtc = false;
    uint32_t _previousUtc = 0;
    uint32_t _previousMs = 0;
    GpsFix _trackStart{};
    uint32_t _trackStartMs = 0;
};
