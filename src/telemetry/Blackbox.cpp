#include "Blackbox.h"
#include "../utils/UsbCdcTx.h"

#include <string.h>

Blackbox blackbox;

void Blackbox::init() {
    _enabled = true;
    _sequence = 0;
    _lastLogMs = 0;
    _droppedRecords = 0;
    _queue.reset();
    if (_sink && !_sink->begin()) {
        _sink = nullptr;
        UsbCdcTx::enqueueLine("[BLACKBOX] SD sink baslatilamadi.");
    } else if (_sink) {
        UsbCdcTx::enqueueLine("[BLACKBOX] SPI sink aktif.");
    }
#if BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_TELEMETRY
    UsbCdcTx::enqueueLine("[BLACKBOX] Cikis: telemetri.");
#elif BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_SD
    UsbCdcTx::enqueueLine("[BLACKBOX] Cikis: SD kart.");
#elif BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_BOTH
    UsbCdcTx::enqueueLine("[BLACKBOX] Cikis: SD kart + telemetri.");
#else
    UsbCdcTx::enqueueLine("[BLACKBOX] Cikis modu gecersiz, kayit tutulmayacak.");
#endif
}

void Blackbox::setSink(IBlackboxSink* sink) {
    _sink = sink;
}

void Blackbox::setLogRateHz(uint8_t hz) {
    if (hz < 1) hz = 1;
    if (hz > 50) hz = 50;
    _logPeriodMs = (uint16_t)(1000u / hz);
}

void Blackbox::log(float roll, float pitch, float yaw,
                   float gx, float gy, float gz,
                   uint16_t throttle, uint16_t aileron,
                   uint16_t elevator, uint16_t rudder,
                   bool failsafe,
                   SensorHealth sensorHealth) {
    if (!_enabled) return;

    const uint32_t nowMs = millis();
    if (nowMs - _lastLogMs < _logPeriodMs) {
        return;
    }
    _lastLogMs = nowMs;

    BlackboxFlightPayload payload = {
        roll, pitch, yaw,
        gx, gy, gz,
        throttle, aileron, elevator, rudder,
        (uint8_t)(failsafe ? 1 : 0),
        (uint8_t)sensorHealth
    };
    writeRecord(BlackboxRecordType::Flight, &payload, sizeof(payload));
}

void Blackbox::logTimingBudget(const TimingBudgetStatus& status) {
    if (!_enabled) return;
    writeRecord(BlackboxRecordType::Timing, &status, sizeof(status));
}

void Blackbox::logRuntimeHealth(const RuntimeHealthStatus& status) {
    if (!_enabled) return;
    writeRecord(BlackboxRecordType::RuntimeHealth, &status, sizeof(status));
}

uint8_t Blackbox::drain(uint8_t maxRecords) {
    if (!_enabled) return 0;

    uint8_t drained = 0;
    Frame frame;
    // Only the telemetry task drains this FIFO. Check all destinations
    // before writing any bytes so a busy UART never duplicates SD frames.
    while (drained < maxRecords && _queue.peek(frame)) {
#if BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_SD || BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_BOTH
        if (!_sink || _sink->availableForWrite() < frame.size) break;
#endif
#if BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_TELEMETRY || BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_BOTH
#if TELEMETRY_UART_ENABLED
        if (telemetryUart.availableForWrite() < frame.size) break;
#else
        break;
#endif
#endif
#if BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_TELEMETRY || BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_SD || BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_BOTH
        bool complete = true;
#if BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_SD || BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_BOTH
        complete = _sink->write(frame.bytes, frame.size) == frame.size;
#endif
#if TELEMETRY_UART_ENABLED && (BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_TELEMETRY || BLACKBOX_OUTPUT_MODE == BLACKBOX_OUTPUT_BOTH)
        if (telemetryUart.write(frame.bytes, frame.size) != frame.size) complete = false;
#endif
        // A short write has already modified the stream. Retrying the
        // same frame can duplicate the other output and block every
        // subsequent record. Count the affected sequence only once.
        _queue.pop(frame);
        if (!complete) {
            ++_droppedRecords;
            break;
        }
        ++drained;
#else
        break;
#endif
    }
    return drained;
}

uint16_t Blackbox::crc16(const uint8_t* data, size_t length) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < length; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

bool Blackbox::writeRecord(BlackboxRecordType type, const void* payload, uint16_t payloadSize) {
    constexpr uint16_t MAGIC = 0x4242;
    constexpr uint8_t VERSION = 1;
    static_assert(sizeof(BlackboxFlightPayload) <= MAX_PAYLOAD_SIZE, "Blackbox payload limit");

    if (!payload || payloadSize > MAX_PAYLOAD_SIZE) {
        _droppedRecords++;
        return false;
    }

    BlackboxRecordHeader header = {
        MAGIC, VERSION, (uint8_t)type, payloadSize, _sequence++, (uint32_t)millis()
    };
    Frame frame = {};
    memcpy(frame.bytes, &header, sizeof(header));
    memcpy(frame.bytes + sizeof(header), payload, payloadSize);
    const size_t bodySize = sizeof(header) + payloadSize;
    const uint16_t crc = crc16(frame.bytes, bodySize);
    memcpy(frame.bytes + bodySize, &crc, sizeof(crc));
    frame.size = (uint16_t)(bodySize + sizeof(crc));

    if (!_queue.push(frame)) {
        _droppedRecords++;
        return false;
    }
    return true;
}
