#include "UsbCdcTx.h"

#include <algorithm>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if AEROPICO_RP2350_CDC
#include <USB.h>
#include <_freertos.h>
#endif

namespace {
#if AEROPICO_RP2350_CDC
// Arduino-Pico 5ff4b2e runs tud_task() in its USB task. Use precisely the
// same semaphore, with zero wait. SerialUSB::write may otherwise loop for
// a second, and SerialUSB::operator bool() can wait for the USB mutex.
class CdcLease {
  public:
    CdcLease() {
        if (!USB.initted) return;
        auto lock = __get_freertos_mutex_for_ptr(&USB.mutex);
        if (lock && xSemaphoreTake(lock, 0) == pdTRUE) _lock = lock;
    }
    ~CdcLease() { if (_lock) xSemaphoreGive(_lock); }
    explicit operator bool() const { return _lock != nullptr; }
    CdcLease(const CdcLease&) = delete;
    CdcLease& operator=(const CdcLease&) = delete;
  private:
    SemaphoreHandle_t _lock = nullptr;
};
#endif

constexpr size_t RX_BUDGET = 512;
uint8_t rx[RX_BUDGET];
size_t rxPos = 0;
size_t rxLen = 0;
bool rxCurrent = false;
}

bool UsbCdcTx::_connected = false;
bool UsbCdcTx::_writable = false;
bool UsbCdcTx::_congested = false;
uint32_t UsbCdcTx::_session = 0;
uint32_t UsbCdcTx::_lastWritableMs = 0;
uint8_t UsbCdcTx::_queue[UsbCdcTx::QUEUE_CAPACITY] = {};
size_t UsbCdcTx::_head = 0;
size_t UsbCdcTx::_tail = 0;
size_t UsbCdcTx::_count = 0;
uint8_t UsbCdcTx::_lock = 0;
uint32_t UsbCdcTx::_droppedWrites = 0;

bool UsbCdcTx::tryLock() {
    return !__atomic_test_and_set(&_lock, __ATOMIC_ACQUIRE);
}

void UsbCdcTx::unlock() {
    __atomic_clear(&_lock, __ATOMIC_RELEASE);
}

void UsbCdcTx::recordDrop() {
    __atomic_add_fetch(&_droppedWrites, 1u, __ATOMIC_RELAXED);
}

bool UsbCdcTx::enqueueLocked(const uint8_t* data, size_t len) {
    if (len > QUEUE_CAPACITY - _count) {
        return false;
    }

    const size_t first = std::min(len, QUEUE_CAPACITY - _head);
    memcpy(&_queue[_head], data, first);
    if (len > first) {
        memcpy(_queue, data + first, len - first);
    }
    _head = (_head + len) % QUEUE_CAPACITY;
    _count += len;
    return true;
}

bool UsbCdcTx::enqueue(const uint8_t* data, size_t len) {
    // Do not query the USB CDC object from the boot path. Arduino-Pico brings
    // TinyUSB up asynchronously, so producers only touch RAM here; service()
    // is the sole owner of the actual USB device access after the scheduler
    // has started.
    if (!data || len == 0 || len > QUEUE_CAPACITY) {
        recordDrop();
        return false;
    }
    if (!tryLock()) {
        recordDrop();
        return false;
    }

    const bool queued = enqueueLocked(data, len);
    unlock();
    if (!queued) {
        recordDrop();
    }
    return queued;
}

bool UsbCdcTx::enqueueText(const char* text) {
    if (!text) {
        recordDrop();
        return false;
    }
    return enqueue(reinterpret_cast<const uint8_t*>(text), strlen(text));
}

bool UsbCdcTx::enqueueLine(const char* text) {
    if (!text) {
        recordDrop();
        return false;
    }

    const size_t len = strlen(text);
    if (len + 1 > FORMAT_CAPACITY) {
        recordDrop();
        return false;
    }
    char buffer[FORMAT_CAPACITY];
    memcpy(buffer, text, len);
    buffer[len] = '\n';
    return enqueue(reinterpret_cast<const uint8_t*>(buffer), len + 1);
}

bool UsbCdcTx::enqueueFormat(const char* format, ...) {
    if (!format) {
        recordDrop();
        return false;
    }

    char buffer[FORMAT_CAPACITY];
    va_list args;
    va_start(args, format);
    const int len = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    if (len <= 0 || static_cast<size_t>(len) >= sizeof(buffer)) {
        recordDrop();
        return false;
    }
    return enqueue(reinterpret_cast<const uint8_t*>(buffer), static_cast<size_t>(len));
}

int UsbCdcTx::available() {
    return rxCurrent ? static_cast<int>(rxLen - rxPos) : 0;
}

int UsbCdcTx::read() {
    return available() ? rx[rxPos++] : -1;
}

void UsbCdcTx::service() {
    rxCurrent = false;
    _writable = false;
#if AEROPICO_RP2350_CDC
    CdcLease lease;
    if (!lease) return; // contention is not a disconnect
    const bool online = tud_cdc_connected();
#else
    const bool online = static_cast<bool>(Serial);
#endif
    if (!tryLock()) return;
    if (connected() && !online) {
        ++_session;
        // Never inherit a partial frame, an ACK or command bytes from the
        // previous session. Also clear bytes still queued in TinyUSB.
        _head = _tail = _count = 0;
#if AEROPICO_RP2350_CDC
        tud_cdc_write_clear();
#endif
    }
    __atomic_store_n(&_connected, online, __ATOMIC_RELEASE);
    if (!online) {
        _congested = false;
        _lastWritableMs = millis();
        rxPos = rxLen = 0;
#if AEROPICO_RP2350_CDC
        if (tud_cdc_available()) tud_cdc_read_flush();
#else
        for (size_t n = 0; n < RX_BUDGET && Serial.available() > 0; ++n)
            if (Serial.read() < 0) break;
#endif
        unlock();
        return;
    }

    if (rxPos == rxLen) {
        rxPos = rxLen = 0;
#if AEROPICO_RP2350_CDC
        if (tud_cdc_available()) rxLen = tud_cdc_read(rx, RX_BUDGET);
#else
        while (rxLen < RX_BUDGET && Serial.available() > 0) {
            const int byte = Serial.read();
            if (byte < 0) break;
            rx[rxLen++] = static_cast<uint8_t>(byte);
        }
#endif
    }
    rxCurrent = true;
#if AEROPICO_RP2350_CDC
    const int capacity = static_cast<int>(tud_cdc_write_available());
#else
    const int capacity = Serial.availableForWrite();
#endif
    const uint32_t now = millis();
    _writable = capacity > 0;
    if (_writable) _lastWritableMs = now;
    // Permit short CDC scheduling jitter. Reserve most of the queue for ACKs
    // and fault reports. Hysteresis stops repeated fill/drain oscillations.
    _congested = (uint32_t)(now - _lastWritableMs) >= 60u ||
                 _count >= (_congested ? 256u : 768u);
    if (_writable && _count) {
        const size_t chunk = std::min(
            std::min(_count, static_cast<size_t>(capacity)),
            QUEUE_CAPACITY - _tail
        );
#if AEROPICO_RP2350_CDC
        const size_t written = tud_cdc_write(&_queue[_tail], chunk);
        tud_cdc_write_flush();
#else
        const size_t written = Serial.write(&_queue[_tail], chunk);
#endif
        _writable = written == chunk && written < static_cast<size_t>(capacity);
        _tail = (_tail + written) % QUEUE_CAPACITY;
        _count -= written;
    }
    unlock();
}

size_t UsbCdcTx::queuedBytes() {
    if (!tryLock()) {
        return 0;
    }
    const size_t count = _count;
    unlock();
    return count;
}

uint32_t UsbCdcTx::droppedWrites() {
    return __atomic_load_n(&_droppedWrites, __ATOMIC_RELAXED);
}

#ifdef UNIT_TEST
void UsbCdcTx::resetForTest() {
    while (!tryLock()) {
    }
    _head = 0;
    _tail = 0;
    _count = 0;
    _droppedWrites = 0;
    rxPos = rxLen = 0;
    rxCurrent = false;
    _writable = false;
    _congested = false;
    _lastWritableMs = 0;
    _session = 0;
    _connected = false;
    unlock();
}
#endif
