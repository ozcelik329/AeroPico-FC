#if AEROPICO_USB_SMOKE
#include <Arduino.h>
#include <FreeRTOS.h>
#include <task.h>
#include "hardware/watchdog.h"
#include "board/Config.h"
#include "../utils/BootLogger.h"
#include "../utils/UsbCdcTx.h"

#if !WATCHDOG_HARDWARE_ENABLED
#error "USB smoke requires the hardware watchdog"
#endif
// Arduino-Pico's FreeRTOS USB task starts CDC itself. No Serial wait,
// command parser, sensor access, PWM pin setup or flight tasks here.
void setup() {
    watchdog_enable(WATCHDOG_TIMEOUT_MS, true);
    BootLogger::printBanner();
}

void loop() {
    static bool reported = false;
    static uint32_t lastMs = 0;
    UsbCdcTx::service();
    const uint32_t now = millis();
    if (!UsbCdcTx::connected()) reported = false;
    else if ((!reported || now - lastMs >= 1000u) && UsbCdcTx::writableNow() &&
             !UsbCdcTx::congested()) {
        reported = UsbCdcTx::enqueueFormat("USB_SMOKE uptime_ms=%lu watchdog_reset=%u\n",
                                           (unsigned long)now, (unsigned)watchdog_caused_reboot());
        lastMs = now;
    }
    watchdog_update();
    vTaskDelay(pdMS_TO_TICKS(5));
}
#endif
