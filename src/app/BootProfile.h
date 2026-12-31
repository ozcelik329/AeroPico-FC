#pragma once

#include "BoardSetup.h"
#include "../utils/BootLogger.h"
#include "../utils/Logger.h"
#include "board/Config.h"
#include "hardware/watchdog.h"
#if AEROPICO_BENCH
#include "../hal/rp2350/RP2350_PWM.h"
#endif

#if AEROPICO_RP2350_CDC && !WATCHDOG_HARDWARE_ENABLED
#error "Pico builds require the hardware watchdog"
#endif

namespace BootProfile {
#if AEROPICO_BENCH
constexpr bool inhibitPwm = true;
#else
constexpr bool inhibitPwm = false;
#endif

inline void start() {
#if WATCHDOG_HARDWARE_ENABLED
    // Guard all boot work, including parameter load and task creation.
    watchdog_enable(WATCHDOG_BOOT_TIMEOUT_MS, true);
#endif
#if !AEROPICO_RP2350_CDC
    Serial.begin(115200);
#endif

    BootLogger::printBanner();

    if (watchdog_caused_reboot()) {
        BootLogger::warn("Watchdog", "Onceki oturum watchdog ile resetlendi");
    }

    Logger::init();
}

inline void configure(SensorManager& sensorManager, BuzzerFeedback& buzzerFeedback) {
    if (!BoardSetup::configure(sensorManager, buzzerFeedback)) {
        BootLogger::warn("Board pins", "Gecersiz pin haritasi, PWM devre disi");
    }
#if AEROPICO_BENCH
    // BoardSetup records the real sensor pin map. Invalidate the PWM binding
    // before any task can call RP2350PWM::init or switch a GPIO to PWM.
    RP2350PWM::configurePins(BoardSetup::snapshot().servoPins, false);
    BootLogger::info("BENCH_NO_PWM: ARM and servo tests inhibited");
#endif
}
}
