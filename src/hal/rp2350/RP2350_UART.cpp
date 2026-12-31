#include "RP2350_UART.h"

#if !defined(UNIT_TEST)
void RP2350UART::begin(uint32_t baud) {
    if (_ready) return;
    if (_rxPin >= 0 && !_serial.setRX((uint8_t)_rxPin)) return;
    if (_txPin >= 0 && !_serial.setTX((uint8_t)_txPin)) return;
    if (!_serial.setFIFOSize(128)) return;
    _serial.begin(baud, _config);
    _ready = bool(_serial);
}

int RP2350UART::available() {
    return _ready ? _serial.available() : 0;
}

int RP2350UART::read() {
    return _ready ? _serial.read() : -1;
}

size_t RP2350UART::write(uint8_t value) {
    return _ready ? _serial.write(value) : 0;
}

size_t RP2350UART::write(const uint8_t* data, size_t length) {
    return _ready ? _serial.write(data, length) : 0;
}
#endif
