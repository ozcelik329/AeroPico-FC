#ifndef USB_CDC_TX_H
#define USB_CDC_TX_H

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

class UsbCdcTx {
  public:
    static bool enqueue(const uint8_t* data, size_t len);
    static bool enqueueText(const char* text);
    static bool enqueueLine(const char* text);
    static bool enqueueFormat(const char* format, ...);
    static void service();
    static bool connected() { return __atomic_load_n(&_connected, __ATOMIC_ACQUIRE); }
    // Used by the telemetry task only. Never poll the USB driver in producers.
    static uint32_t session() { return _session; }
    static bool writableNow() { return _writable; }
    // A bounded read snapshot, consumed on the same task as service().
    static int available();
    static int read();
    static bool congested() { return _congested; }
    static size_t queuedBytes();
    static uint32_t droppedWrites();

#ifdef UNIT_TEST
    static void resetForTest();
#endif

  private:
    static bool _connected;
    static bool _congested;
    static bool _writable;
    static uint32_t _session;
    static uint32_t _lastWritableMs;
    static constexpr size_t QUEUE_CAPACITY = 4096;
    static constexpr size_t FORMAT_CAPACITY = 192;

    static bool tryLock();
    static void unlock();
    static bool enqueueLocked(const uint8_t* data, size_t len);
    static void recordDrop();

    static uint8_t _queue[QUEUE_CAPACITY];
    static size_t _head;
    static size_t _tail;
    static size_t _count;
    static uint8_t _lock;
    static uint32_t _droppedWrites;
};

#endif
