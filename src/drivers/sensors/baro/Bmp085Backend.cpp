#include "Bmp085Backend.h"

static int16_t baroToInt16(uint8_t hi, uint8_t lo) {
    return (int16_t)((hi << 8) | lo);
}

static uint16_t baroToUint16(uint8_t hi, uint8_t lo) {
    return (uint16_t)((hi << 8) | lo);
}

bool Bmp085Backend::loadCalibration(const uint8_t calibrationData[22]) {
    // A corrupt reload must not retain the previous device's calibration.
    _calibrated = false;
    _rawTemperature = -1;
    if (!calibrationData) return false;
    for (unsigned i = 0; i < 22; i += 2) {
        const uint16_t word = baroToUint16(calibrationData[i], calibrationData[i + 1]);
        if (word == 0 || word == UINT16_MAX) return false; // Bosch BMP085/180 §3.4
    }
    _ac1 = baroToInt16(calibrationData[0], calibrationData[1]);
    _ac2 = baroToInt16(calibrationData[2], calibrationData[3]);
    _ac3 = baroToInt16(calibrationData[4], calibrationData[5]);
    _ac4 = baroToUint16(calibrationData[6], calibrationData[7]);
    _ac5 = baroToUint16(calibrationData[8], calibrationData[9]);
    _ac6 = baroToUint16(calibrationData[10], calibrationData[11]);
    _b1 = baroToInt16(calibrationData[12], calibrationData[13]);
    _b2 = baroToInt16(calibrationData[14], calibrationData[15]);
    _mb = baroToInt16(calibrationData[16], calibrationData[17]);
    _mc = baroToInt16(calibrationData[18], calibrationData[19]);
    _md = baroToInt16(calibrationData[20], calibrationData[21]);
    _calibrated = true;
    return true;
}

void Bmp085Backend::setOversampling(uint8_t oversampling) {
    _oversampling = oversampling > 3 ? 3 : oversampling;
}

void Bmp085Backend::setRawTemperature(int32_t rawTemperature) {
    _rawTemperature = rawTemperature;
}

bool Bmp085Backend::applyRawPressure(int32_t rawPressure, SensorBuffer& buffer) const {
    buffer.baroValid = false;
    buffer.pressureHpa = 0.0f;
    if (!_calibrated || _rawTemperature < 0 || _rawTemperature > UINT16_MAX ||
        rawPressure < 0 || rawPressure >= (65536 << _oversampling)) return false;

    // Bosch integer compensation. Keep signed products wide, including
    // MC (negative on typical factory calibrations) and B6 squared.
    const int64_t x1 = ((int64_t)(_rawTemperature - _ac6) * _ac5) >> 15;
    const int64_t denominator = x1 + _md;
    if (denominator == 0) return false;
    const int64_t b5 = x1 + ((int64_t)_mc * 2048) / denominator;
    const int64_t tempTenths = (b5 + 8) >> 4;
    if (tempTenths < -400 || tempTenths > 850) return false;

    const int64_t b6 = b5 - 4000;
    const int64_t square = (b6 * b6) >> 12;
    const int64_t x3 = ((_b2 * square) >> 11) + ((_ac2 * b6) >> 11);
    const int64_t b3 = ((_ac1 * 4 + x3) * (1 << _oversampling) + 2) >> 2;
    const int64_t x3p = (((_ac3 * b6) >> 13) + ((_b1 * square) >> 16) + 2) >> 2;
    const int64_t b4 = (_ac4 * (x3p + 32768)) >> 15;
    if (b4 <= 0 || rawPressure <= b3) return false;

    const int64_t b7 = (rawPressure - b3) * (50000 >> _oversampling);
    const int64_t p = b7 < 0x80000000LL ? (b7 * 2) / b4 : (b7 / b4) * 2;
    if (p > 200000) return false;
    const int64_t correction1 = ((p >> 8) * (p >> 8) * 3038) >> 16;
    const int64_t correction2 = (-7357 * p) >> 16;
    const int64_t pressure = p + ((correction1 + correction2 + 3791) >> 4);
    if (pressure < 30000 || pressure > 110000) return false;

    buffer.pressureHpa = (float)pressure * 0.01f;
    buffer.tempC = (float)tempTenths / 10.0f;
    buffer.baroValid = true;
    return true;
}
