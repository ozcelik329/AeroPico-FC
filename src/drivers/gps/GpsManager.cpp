#include "GpsManager.h"
#include "GpsGeometry.h"

namespace {
constexpr uint32_t DAY_MS = 86400000u;

uint32_t utcDelta(uint32_t now, uint32_t previous) {
    return now >= previous ? now - previous : DAY_MS - previous + now;
}

SensorCapabilityStatus gpsCapability(bool available) {
    SensorCapabilityStatus capability{};
    capability.gpsAvailable = available;
    if (available) capability.functionMask = SENSOR_CAP_GPS;
    return capability;
}
}  // namespace

void GpsManager::init(IHALUART* uart, bool enabled, uint32_t baud) {
    _uart = uart;
    _parser = {};
    _status = {};
    _haveUtc = false;
    _trackStart = {};
    _status.enabled = enabled;
    if (enabled && _uart) _uart->begin(baud);
    _published.publish(_status);
}

void GpsManager::loseFix() {
    _status.fix = {};
    _status.courseValid = false;
    _status.courseDeg = 0;
    _trackStart = {};
}

void GpsManager::invalidate() {
    _parser.reset();
    loseFix();
    _status.hasGga = false;
    // Keep the UTC watermark so buffered duplicates cannot restore a fix.
    _published.publish(_status);
}

void GpsManager::estimateCourse(uint32_t nowMs) {
    if (!gpsUsable(_status, nowMs)) {
        _trackStart = {};
        _status.courseValid = false;
        return;
    }
    const GpsFix& end = _status.fix;
    if (_trackStart.valid) {
        const uint32_t dt = utcDelta(end.utcMs, _trackStart.utcMs);
        const uint32_t localDt = nowMs - _trackStartMs;
        if (dt && dt < GPS_FIX_STALE_TIMEOUT_MS && localDt < GPS_FIX_STALE_TIMEOUT_MS &&
            dt <= localDt + 500u && localDt <= dt + 500u) {
            const auto leg = GpsGeometry::between(_trackStart.latitudeE7, _trackStart.longitudeE7,
                                                   end.latitudeE7, end.longitudeE7);
            // Avoid computing a direction from sub-noise motion at high GGA rates.
            // Keep accumulating for at most one second before dropping the track.
            if (leg.distanceM < 8.0f && dt < 1000u) return;
            const float metresPerSecond = 1000.0f * leg.distanceM / float(dt);
            _status.courseValid = leg.distanceM >= 8.0f && dt >= 100u &&
                                  metresPerSecond >= 3.0f && metresPerSecond <= 80.0f;
            if (_status.courseValid) {
                _status.courseDeg = leg.bearingDeg;
                _status.lastCourseMs = nowMs;
            }
        } else {
            _status.courseValid = false;
        }
    }
    _trackStart = end;
    _trackStartMs = nowMs;
}

void GpsManager::consume(const GpsFix& fix, uint32_t nowMs) {
    if (_parser.frame() == GpsParser::Frame::RejectedGga) {
        loseFix();
        return;
    }
    if (_parser.frame() == GpsParser::Frame::NoFix) {
        loseFix();
        _status.fix = fix;  // Preserves measured quality and satellite count only.
        _status.hasGga = true;
        _status.lastGgaMs = nowMs;
        return;
    }
    // A receiver may keep retransmitting its last sentence after losing
    // reception. A checksum alone cannot renew the position lease.
    if (_haveUtc) {
        const uint32_t step = utcDelta(fix.utcMs, _previousUtc);
        if (!step || (step >= DAY_MS / 2u && nowMs - _previousMs < DAY_MS / 2u)) return;
    }
    _haveUtc = true;
    _previousUtc = fix.utcMs;
    _previousMs = nowMs;
    _status.fix = fix;
    _status.hasGga = true;
    _status.lastGgaMs = _status.lastFixMs = nowMs;
    estimateCourse(nowMs);
}

void GpsManager::update(uint32_t nowMs) {
    if (!_status.enabled || !_uart) return;

    if (_status.hasGga && !gpsGgaFresh(_status, nowMs)) {
        _status.hasGga = false;
        loseFix();
    }
    if (_status.courseValid && nowMs - _status.lastCourseMs >= GPS_FIX_STALE_TIMEOUT_MS)
        _status.courseValid = false;

    GpsFix fix{};
    for (unsigned i = 0; i < READ_BUDGET && _uart->available() > 0; ++i) {
        const int byte = _uart->read();
        if (byte < 0) break;
        _parser.push(char(byte), fix);
        if (_parser.frame() != GpsParser::Frame::None) consume(fix, nowMs);
    }
    _status.sentences = _parser.sentences();
    _status.checksumErrors = _parser.checksumErrors();
    _published.publish(_status);
}

GpsStatus GpsManager::status() const {
    GpsStatus result{};
    _published.read(result);
    return result;
}

// Legacy no-argument queries describe the most recent update. Safety callers
// can also supply the time of use to expire a snapshot if the producer stops.
bool GpsManager::isAvailable() const {
    const auto s = status();
    return gpsUsable(s, s.lastFixMs);
}

SensorCapabilityStatus GpsManager::capabilities() const {
    return gpsCapability(isAvailable());
}

SensorCapabilityStatus GpsManager::capabilities(uint32_t nowMs) const {
    return gpsCapability(isAvailable(nowMs));
}
