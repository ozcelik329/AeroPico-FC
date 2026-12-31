#ifndef AEROPICO_BUILD_INFO_H
#define AEROPICO_BUILD_INFO_H

#define AEROPICO_FIRMWARE_NAME "AeroPico FC"
#if AEROPICO_BENCH
#define AEROPICO_VERSION "v1.0.0-rc5-bench"
#else
#define AEROPICO_VERSION "v1.0.0-rc5"
#endif
#define AEROPICO_TARGET "Raspberry Pi Pico 2"
#define AEROPICO_MCU "RP2350"
#define AEROPICO_FLIGHT_SW_VERSION ((1UL << 24) | (0UL << 16) | (0UL << 8) | 192UL)

#endif
