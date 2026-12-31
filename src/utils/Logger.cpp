#include "Logger.h"
#include "UsbCdcTx.h"

void Logger::init() {
    // Arduino-Pico owns CDC startup. Logging never waits for a host.
    UsbCdcTx::enqueueLine("[Logger] Baslatildi.");
}

void Logger::log(const char* message) {
    UsbCdcTx::enqueueLine(message);
}

void Logger::logError(const char* error) {
    UsbCdcTx::enqueueFormat("[HATA] %s\n", error ? error : "(null)");
}
