#pragma once
#include <stdint.h>

// QST QMC5883L rev. B, sections 2.1 and 9.2. Unlike the HMC, the
// QMC stores little-endian XYZ and has a status flag for overflow.
namespace Qmc5883lBackend {
constexpr uint8_t ADDRESS = 0x0D;
constexpr uint8_t ID_REG = 0x0D;
constexpr uint8_t CHIP_ID = 0xFF;
constexpr uint8_t PERIOD_REG = 0x0B;
constexpr uint8_t PERIOD = 0x01;
constexpr uint8_t CONTROL_REG = 0x09;
constexpr uint8_t CONTROL = 0x05; // 512x, +/-2 G, 50 Hz continuous
constexpr uint8_t STATUS_REG = 0x06;
constexpr float MILLIGAUSS_PER_COUNT = 1000.0f / 12000.0f;

inline int16_t axis(const uint8_t* bytes) {
    return static_cast<int16_t>(bytes[0] | (uint16_t(bytes[1]) << 8));
}

inline bool validAxis(int16_t value) {
    return value != INT16_MIN && value != INT16_MAX;
}
}
