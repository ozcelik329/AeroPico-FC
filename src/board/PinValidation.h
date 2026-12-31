#ifndef PIN_VALIDATION_H
#define PIN_VALIDATION_H

#include "board/Config.h"

struct ServoPinConfig {
    uint8_t aileron;
    uint8_t elevator;
    uint8_t rudder;
    uint8_t throttle;
};

namespace BoardPins {

// Pico 2 header GPIOs. GP23–25 are board-internal, GP26–28 are
// reserved for the configurable ADC. UART0 also configures TX on GP0.
constexpr bool isFreeDigitalPin(uint8_t pin) {
    return pin <= 22 && pin != 0 && pin != PIN_SBUS_RX &&
           pin != PIN_BENCH_ADMIN_GND && pin != PIN_BENCH_ADMIN_SENSE &&
           pin != PIN_DEBUG_CONSUME && pin != PIN_DEBUG_PID && pin != PIN_DEBUG_MIXER &&
           (!TELEMETRY_UART_ENABLED || (pin != PIN_TELEM_TX && pin != PIN_TELEM_RX)) &&
           (!BLACKBOX_SD_ENABLED || (pin != PIN_BLACKBOX_SPI_SCK && pin != PIN_BLACKBOX_SPI_MOSI &&
                                     pin != PIN_BLACKBOX_SPI_MISO && pin != PIN_BLACKBOX_SPI_CS));
}

// EN_GPS is a persisted runtime choice. A compile-time default cannot
// tell whether UART1 owns these pins on the next boot.
inline bool gpsRouteValid(bool gps, const ServoPinConfig& pins,
                          uint8_t sda, uint8_t scl, uint8_t buzzer) {
    if (!gps) return true;
    if (SBUS_UART_INDEX == 1) return false;
    const uint8_t used[] = {pins.aileron, pins.elevator, pins.rudder,
                            pins.throttle, sda, scl, buzzer};
    for (uint8_t pin : used) {
        if (pin == PIN_GPS_TX || pin == PIN_GPS_RX) return false;
    }
    return true;
}

// Retain the same allowed pin maps as RC4/5 and the Configurator. PIO0
// has independent SMs, but an old rejected flash map must not become live
// merely because the output driver changed.
inline bool distinctPwmChannels(const ServoPinConfig& pins) {
    const uint8_t gpios[] = {pins.aileron, pins.elevator, pins.rudder, pins.throttle};
    uint32_t used = 0;
    for (uint8_t pin : gpios) {
        const uint32_t bit = 1u << (pin & 15u);
        if (!isFreeDigitalPin(pin) || (used & bit)) return false;
        used |= bit;
    }
    return true;
}


constexpr bool isUart0RxPin(int pin) {
    return pin == 1 || pin == 13 || pin == 17 || pin == 29;
}

constexpr bool isUart1RxPin(int pin) {
    return pin == 5 || pin == 9 || pin == 21 || pin == 25;
}

#if SBUS_UART_INDEX == 0
static_assert(isUart0RxPin(PIN_SBUS_RX), "PIN_SBUS_RX is not a valid UART0 RX pin");
#elif SBUS_UART_INDEX == 1
static_assert(isUart1RxPin(PIN_SBUS_RX), "PIN_SBUS_RX is not a valid UART1 RX pin");
#else
static_assert(SBUS_UART_INDEX == 0 || SBUS_UART_INDEX == 1, "SBUS_UART_INDEX must be 0 or 1");
#endif

}  // namespace BoardPins

#endif
