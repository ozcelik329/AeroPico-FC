#pragma once

#include <algorithm>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Deterministic single-threaded CDC model. All device writes within one
// simulated step share one allowance, even if UsbCdcTx::service runs twice.
class SimSerial {
    struct Fifo {
        static constexpr size_t capacity = 4096;
        uint8_t bytes[capacity] = {};
        size_t head = 0, size = 0;

        size_t room() const { return capacity - size; }
        void clear() { head = size = 0; }
        void push(const uint8_t* src, size_t n) {
            const size_t tail = (head + size) % capacity;
            const size_t first = std::min(n, capacity - tail);
            std::memcpy(bytes + tail, src, first);
            if (n > first) std::memcpy(bytes, src + first, n - first);
            size += n;
        }
        int pop() {
            if (!size) return -1;
            const int c = bytes[head];
            head = (head + 1) % capacity;
            --size;
            return c;
        }
    };

    Fifo rx, tx;

  public:
    void (*capture)(const uint8_t*,uint16_t)=nullptr;
    bool connected = true;
    size_t writeCapacity = 64;
    uint32_t baud = 0, session = 0;
    uint64_t bytesWritten = 0, bytesRead = 0, discardedTx = 0, discardedRx = 0;
    uint32_t rejectedInjections = 0;

    void begin(uint32_t rate) { baud = rate; }
    void end() { setConnected(false); }
    operator bool() const { return connected; }
    void flush() {}  // Host draining is explicit via SimGcs::poll.

    void setConnected(bool online) {
        if (connected == online) return;
        connected = online;
        if (!online && capture) capture(nullptr,0);
        ++session;
        discardedTx += tx.size;
        discardedRx += rx.size;
        tx.clear();
        rx.clear();
    }
    void beginStep(size_t byteBudget = 64) { writeCapacity = byteBudget; }
    int availableForWrite() const {
        return connected ? static_cast<int>(std::min(tx.room(), writeCapacity)) : 0;
    }
    size_t write(const uint8_t* data, size_t len) {
        if (!data || !len) return 0;
        const size_t n = std::min(len, static_cast<size_t>(availableForWrite()));
        if (n) {
            tx.push(data, n);
            if(capture) capture(data,n);
            writeCapacity -= n;
            bytesWritten += n;
        }
        return n;
    }
    size_t write(uint8_t c) { return write(&c, 1); }
    size_t print(const char* s) {
        return s ? write(reinterpret_cast<const uint8_t*>(s), std::strlen(s)) : 0;
    }
    size_t printf(const char* format, ...) {
        char line[512];
        va_list args;
        va_start(args, format);
        const int n = std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        if (n <= 0) return 0;
        return write(reinterpret_cast<const uint8_t*>(line),
                     std::min(static_cast<size_t>(n), sizeof(line) - 1));
    }
    size_t println(const char* s = "") {
        const size_t n = print(s);
        return n + print("\r\n");
    }
    size_t println(int n) { return printf("%d\r\n", n); }
    size_t println(unsigned long n) { return printf("%lu\r\n", n); }

    int available() const { return connected ? static_cast<int>(rx.size) : 0; }
    int peek() const { return available() ? rx.bytes[rx.head] : -1; }
    int read() {
        if (!available()) return -1;
        ++bytesRead;
        return rx.pop();
    }

    // Host end. Admit a complete packet or reject it without injecting a prefix.
    bool inject(const uint8_t* data, size_t len) {
        if (!connected || !data || !len || len > rx.room()) {
            ++rejectedInjections;
            return false;
        }
        rx.push(data, len);
        return true;
    }
    int hostRead() { return connected ? tx.pop() : -1; }
    size_t txPending() const { return tx.size; }
};

inline SimSerial Serial;
