#ifndef MAVLINK_TRANSPORT_H
#define MAVLINK_TRANSPORT_H

#include <Arduino.h>
#include <common/mavlink.h>
#include "board/Config.h"
#include "../drivers/PioUart.h"
#include "../utils/UsbCdcTx.h"

class MavlinkTransport {
  public:
    void init(uint32_t baud);
    // Called only by the telemetry task, or before tasks start.
    bool writeMessage(mavlink_message_t& msg);
    bool heartbeatDue() const {
        return _refreshHeartbeat && UsbCdcTx::connected() && !UsbCdcTx::congested() && UsbCdcTx::writableNow();
    }
    uint32_t usbPausedSamples() const { return _usbPausedSamples; }
    uint32_t pioRateLimited() const { return _pioRateLimited; }
    void serviceUsbTx();
    int available();
    int read();
    uint32_t usbDroppedPackets() const { return _usbDroppedPackets; }

#ifdef UNIT_TEST
    void resetCapture();
    const uint8_t* capture() const { return _capture; }
    size_t captureSize() const { return _captureSize; }
#endif

  private:
#ifdef UNIT_TEST
    static constexpr size_t CAPTURE_CAPACITY = 768;
    uint8_t _capture[CAPTURE_CAPACITY] = {};
    size_t _captureSize = 0;
#endif
    bool _readUsbNext = false;
    bool pioDue(unsigned stream, uint16_t periodMs);
    uint32_t _lastRadioMs[5] = {};
    uint8_t _radioStarted = 0;
    uint32_t _pioRateLimited = 0;
    bool _refreshHeartbeat = false;
    uint32_t _usbPausedSamples = 0;
    mavlink_status_t _usbStatus = {};
    mavlink_status_t _radioStatus = {};
    uint32_t _usbDroppedPackets = 0;
};

extern MavlinkTransport mavlinkTransport;

#endif
