#pragma once

#include <cstddef>
#include <cstdint>

#ifndef SERIAL_8E2
#define SERIAL_8E2 0x431u  // ArduinoCore-API: 8 data bits, even parity, 2 stop bits.
#endif

// Byte FIFO at the UART boundary. SBUS framing and reception are left to
// the actual Bolder Flight library and RX.cpp, compiled without UNIT_TEST.
class HardwareSerial {
  public:
    int rxPin = -1, txPin = -1;
    bool overrun = false;
    explicit operator bool() const { return beginCount > 0; }
    bool overflow() { const bool flag = overrun; overrun = false; return flag; }
    bool setTX(uint8_t pin) {
        if (beginCount && pin != txPin) return false;
        txPin = pin;
        return true;
    }
    size_t write(uint8_t value) { return write(&value, 1); }
    unsigned long baud = 0;
    uint16_t config = 0;
    size_t fifoSize = 32;
    size_t beginCount = 0, flushCount = 0;
    size_t bytesReceived = 0, bytesRead = 0, droppedBytes = 0, bytesWritten = 0;
    size_t highWater = 0;

    bool setRX(uint8_t pin) {
        if (beginCount && pin != rxPin) return false;
        rxPin = pin;
        return true;
    }

    bool setFIFOSize(size_t size) {
        if (beginCount || !size || size > sizeof(fifo)) return false;
        fifoSize = size;
        return true;
    }

    void begin(unsigned long rate, uint16_t format) {
        baud = rate;
        config = format;
        ++beginCount;
        head = count = 0;
    }

    void flush() { ++flushCount; }  // TX drain does not discard RX bytes.
    int available() const { return static_cast<int>(count); }

    int read() {
        if (!count) return -1;
        const uint8_t byte = fifo[head];
        head = (head + 1) % fifoSize;
        --count;
        ++bytesRead;
        return byte;
    }

    size_t write(const uint8_t*, size_t len) {
        bytesWritten += len;
        return len;
    }

    bool receive(uint8_t byte) {
        ++bytesReceived;
        if (!beginCount || count >= fifoSize) {
            overrun = true;
            ++droppedBytes;
            return false;
        }
        fifo[(head + count) % fifoSize] = byte;
        if (++count > highWater) highWater = count;
        return true;
    }

  private:
    uint8_t fifo[128] = {};
    size_t head = 0, count = 0;
};

using SerialUART = HardwareSerial;
inline SerialUART Serial1, Serial2;
#define SERIAL_8N1 0x413u

namespace simSbus {
// Channels 0..4 are raw SBUS units, CH9/10 default to center.
// Return false if any byte was dropped. The FIFO retains the accepted prefix.
inline bool frame(uint16_t roll, uint16_t pitch, uint16_t throttle,
                  uint16_t rudder, uint16_t mode,
                  bool failsafe = false, bool lost = false,
                  uint16_t nav = 992, uint16_t glide = 992) {
    const uint16_t controls[] = {roll, pitch, throttle, rudder, mode, 992, 992, 992, nav, glide};
    for (uint16_t value : controls) {
        if (value < 172 || value > 1811) return false;
    }

    uint8_t wire[25] = {0x0f};
    for (unsigned i = 0; i < 16; ++i) {
        const uint16_t raw = i < 10 ? controls[i] : 992;
        for (unsigned bit = 0; bit < 11; ++bit) {
            const unsigned offset = 11 * i + bit;
            if (raw & (1u << bit))
                wire[1 + offset / 8] |= static_cast<uint8_t>(1u << (offset % 8));
        }
    }
    wire[23] = (failsafe ? 0x08 : 0) | (lost ? 0x04 : 0);
    wire[24] = 0;
    bool ok = true;
    for (uint8_t byte : wire) ok &= Serial1.receive(byte);
    return ok;
}
} // namespace simSbus
