#include "GpsRuntime.h"
#include "../telemetry/MavlinkHandler.h"
#include "../core/safety/AttitudeHealth.h"
#include "../utils/BootLogger.h"

void GpsRuntime::begin(bool enabled, bool pinsValid) {
    _gps.init(&_uart, enabled && pinsValid, GPS_UART_BAUD);
    _enabled = enabled && pinsValid && _uart.ready();
    _lastPoll = millis();
    if (_enabled) BootLogger::info("GPS UART1 GP9 RX: awaiting NMEA");
    else if (enabled) BootLogger::warn("GPS", "UART or pin configuration invalid");
    else BootLogger::info("GPS disabled");
}

void GpsRuntime::poll() {
    if (!_enabled) return;
    const uint32_t now = millis();
    const bool overrun = _uart.overflow();
    // At 9600 baud a 128-byte FIFO spans about 133 ms. A backlog
    // without arrival timestamps cannot be made fresh by reading it now.
    if (overrun || now - _lastPoll > 100u) {
        _gps.invalidate();
        for (unsigned i = 0; i < 128 && _uart.available() > 0; i++) _uart.read();
    } else {
        _gps.update(now);
    }
    _lastPoll = now;
}

bool GpsRuntime::stage(int32_t lat, int32_t lon, float fenceM, bool armed) {
    if (!_enabled || armed) return false;
    if (fenceM == 0.0f && !lat && !lon) return _guidance.clearWaypoint(armed);
    return _guidance.setWaypoint(lat, lon, fenceM, armed);
}

static bool moved(uint16_t pwm) {
    return pwm < PWM_NEUTRAL - 80 || pwm > PWM_NEUTRAL + 80;
}

void GpsRuntime::apply(FlightData& data, const RcInputState& rc, uint16_t nav, uint16_t glide) {
    if (!_enabled) return;
    GpsGuidanceInput in{};
    in.gps = _gps.status();
    in.nowMs = millis();
    in.armed = data.armed;
    in.bench = data.benchSession;
    in.rcValid = !rc.failsafe && in.nowMs - rc.timestampMs < 100u;
    in.imuValid = hasFreshAttitude(data, micros());
    in.hardFault = data.failsafe || data.timingExceeded || data.actuatorFault || data.batteryCritical;
    const bool pilot = rc.overrideActive || moved(rc.aileron) || moved(rc.elevator) ||
                       moved(rc.rudder) || rc.controlMode != ControlMode::Stabilize;
    // DISARM and ARM can both arrive between publish calls. Do not carry
    // home, navigation intent or a failure latch into a new arm epoch.
    if (_lastEpoch != data.armSequence && (_lastEpoch & 1u) && data.armed) {
        GpsGuidanceInput off{};
        _guidance.update(off);
    }
    _lastEpoch = data.armSequence;
    const auto selected = _selector.read(nav, glide, rc.timestampMs, data.armSequence,
        in.armed && !in.bench && in.rcValid && in.imuValid && !in.hardFault, pilot);
    in.request = selected.mode;
    in.pilotOverride = pilot || selected.block;
    // Fused yaw is relative to boot. Heading is deliberately left invalid.
    // Guidance uses only a recent ground track derived from GNSS positions.
    _result = _guidance.update(in);
    _lastPublishedUs = micros();
    _published = true;
    if (_result.active && controlsEnabled() && !in.pilotOverride &&
        in.armed && !in.bench && in.rcValid && in.imuValid && !in.hardFault) {
        data.guidanceActive = true;
        data.guidanceRollDeg = _result.targetRollDeg;
        data.guidancePitchDeg = _result.targetPitchDeg;
        if (_result.cutThrottle) data.throttle = PWM_MIN;
    }
}

void GpsRuntime::report(MavlinkHandler& link) {
    const uint32_t now = millis();
    // A blocked sensor task must not keep telling the UI navigation is active.
    if (!_enabled || !_published || micros() - _lastPublishedUs >= SENSOR_STALE_TIMEOUT_US ||
        now - _lastReport < 1000u) return;
    _lastReport = now;
    const auto status = _gps.status();
    const unsigned sats = gpsGgaFresh(status, now) ? status.fix.satellites : UINT8_MAX;
    char text[51];
    const int size = snprintf(text, sizeof(text), "NAV M=%u R=%s H=%u W=%u F=%u S=%u O=%u",
        unsigned(_result.mode), GpsGuidance::reasonToken(_result.reason),
        unsigned(_result.homeSet), unsigned(_result.waypointSet),
        unsigned(_result.fenceBreached), sats, unsigned(controlsEnabled()));
    if (size > 0 && size < int(sizeof(text))) link.sendStatusText(text, MAV_SEVERITY_INFO);
    // One bounded update per second. Use the published decision's snapshot,
    // never the editor's draft or the current position as a guessed home.
    if (_result.homeSet) {
        // Preserve the two decimal places accepted by the Configurator.
        // H=1 can outlive the latest valid position or a safety inhibit.
        const unsigned cm = unsigned(_result.fenceRadiusM * 100.0f + 0.5f);
        const int n = snprintf(text, sizeof(text), "NAV_HOME %ld %ld %u.%02u V=%u",
            long(_result.homeLatE7), long(_result.homeLonE7),
            cm / 100u, cm % 100u, unsigned(_result.fenceChecked));
        if (n > 0 && n < 50) link.sendStatusText(text, MAV_SEVERITY_INFO);
    }
    if (_result.waypointSet) {
        const int n = snprintf(text, sizeof(text), "NAV_WP %ld %ld",
            long(_result.waypointLatE7), long(_result.waypointLonE7));
        if (n > 0 && n < 50) link.sendStatusText(text, MAV_SEVERITY_INFO);
    }
}
