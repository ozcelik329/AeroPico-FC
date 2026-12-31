#pragma once
#include <string>
#include <cstdio>
#include "drivers/gps/GpsManager.h"

// Native-only serial replay. All status/position fields come from the same
// checksum, parser, expiry and quality code that runs in firmware.
struct ReplayPort : IHALUART {
    std::string bytes;
    size_t pos = 0;
    unsigned reads = 0, starts = 0;
    void begin(uint32_t) override { ++starts; }
    int available() override { return int(bytes.size() - pos); }
    int read() override { ++reads; return available() ? bytes[pos++] : -1; }
    size_t write(uint8_t) override { return 0; }
    size_t write(const uint8_t*, size_t) override { return 0; }
};

inline std::string frameGga(const std::string& body) {
    uint8_t checksum = 0;
    for (unsigned char c : body) checksum ^= c;
    char suffix[8];
    std::snprintf(suffix, sizeof suffix, "*%02X\r\n", unsigned(checksum));
    return "$" + body + suffix;
}

struct GgaReplay {
    ReplayPort port;
    GpsManager manager;
    GgaReplay() { manager.init(&port, true); }
    GpsStatus feed(uint32_t ms, const std::string& bytes) {
        port.bytes = bytes;
        port.pos = 0;
        do { manager.update(ms); } while (port.available());
        return manager.status();
    }
    GpsStatus record(uint32_t ms, const std::string& time,
                     const std::string& fields = "4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,") {
        return feed(ms, frameGga("GPGGA," + time + "," + fields));
    }
};
