#include "MavlinkTransport.h"

MavlinkTransport mavlinkTransport;

void MavlinkTransport::init(uint32_t baud) {
#if TELEMETRY_UART_ENABLED
    telemetryUart.init(baud);
#else
    (void)baud;
#endif
}

bool MavlinkTransport::pioDue(unsigned stream, uint16_t periodMs) {
    const uint32_t now = millis();
    const uint8_t bit = (uint8_t)(1u << stream);
    if ((_radioStarted & bit) && now - _lastRadioMs[stream] < periodMs) {
        ++_pioRateLimited;
        return false;
    }
    _lastRadioMs[stream] = now;
    _radioStarted |= bit;
    return true;
}

bool MavlinkTransport::writeMessage(mavlink_message_t& msg) {
    const mavlink_msg_entry_t* entry = mavlink_get_msg_entry(msg.msgid);
    if (!entry) return false;
    // USB can run fast streams. GP12 shares 57600 baud with up to 50
    // blackbox frames/s. Schedule its independent live feed at 10/5/2 Hz.
    bool radio = TELEMETRY_UART_ENABLED;
    bool periodic = true;
    switch (msg.msgid) {
    case MAVLINK_MSG_ID_ATTITUDE:    radio = radio && pioDue(0, 100); break;
    case MAVLINK_MSG_ID_VFR_HUD:     radio = radio && pioDue(1, 100); break;
    case MAVLINK_MSG_ID_RC_CHANNELS: radio = radio && pioDue(2, 200); break;
    case MAVLINK_MSG_ID_SYS_STATUS:  radio = radio && pioDue(3, 500); break;
    case MAVLINK_MSG_ID_GPS_RAW_INT: radio = radio && pioDue(4, 500); break;
    case MAVLINK_MSG_ID_HEARTBEAT:   break;
    default: periodic = false; break;
    }
    // The radio is TX-only on this board. Parameter responses belong to
    // the USB requester, not to the flight log / downlink.
    if (!MAVLINK_TELEMETRY_RX_ENABLED && msg.msgid == MAVLINK_MSG_ID_PARAM_VALUE)
        radio = false;

    // The two links have different schedules. Re-finalize local, unsigned
    // common messages so each link gets its own contiguous MAVLink sequence.
    uint8_t bytes[MAVLINK_MAX_PACKET_LEN];
    auto encode = [&](mavlink_status_t& status) -> size_t {
        mavlink_finalize_message_buffer(&msg, msg.sysid, msg.compid, &status,
                                        msg.len, msg.len, entry->crc_extra);
        return mavlink_msg_to_send_buffer(bytes, &msg);
    };
    bool sent = false;
#if TELEMETRY_UART_ENABLED
    if (radio) {
        const size_t len = encode(_radioStatus);
        sent = telemetryUart.write(bytes, len) == len;
    }
#endif
#if MAVLINK_USB_ENABLED
    if (!UsbCdcTx::connected()) return sent;
    // Don't queue a heartbeat carrying an old ARM bit while the host is
    // blocked. Request a freshly sampled state on the next writable tick.
    if (msg.msgid == MAVLINK_MSG_ID_HEARTBEAT) {
        _refreshHeartbeat = UsbCdcTx::congested() || !UsbCdcTx::writableNow();
    }
    if (periodic && (UsbCdcTx::congested() ||
        (msg.msgid == MAVLINK_MSG_ID_HEARTBEAT && _refreshHeartbeat))) {
        ++_usbPausedSamples;
        return sent;
    }
    const size_t len = encode(_usbStatus);
    if (!UsbCdcTx::enqueue(bytes, len)) {
        ++_usbDroppedPackets;
        return sent;
    }
    sent = true;
#ifdef UNIT_TEST
    const size_t room = CAPTURE_CAPACITY - _captureSize;
    const size_t count = len < room ? len : room;
    memcpy(_capture + _captureSize, bytes, count);
    _captureSize += count;
#endif
#endif
    return sent;
}

void MavlinkTransport::serviceUsbTx() {
#if MAVLINK_USB_ENABLED
    UsbCdcTx::service();
    // CDC bytes can survive DTR going low. Discard them without dispatching
    // any command. Bound the work even if the host keeps writing offline.
    if (!UsbCdcTx::connected()) {
        for (unsigned n = 0; n < 512 && Serial.available() > 0; ++n)
            if (Serial.read() < 0) break;
    }
#endif
}

int MavlinkTransport::available() {
#if MAVLINK_USB_ENABLED && TELEMETRY_UART_ENABLED
#if MAVLINK_TELEMETRY_RX_ENABLED
    return telemetryUart.available() || (UsbCdcTx::connected() && Serial.available());
#else
    return UsbCdcTx::connected() ? Serial.available() : 0;
#endif
#elif MAVLINK_USB_ENABLED
    return UsbCdcTx::connected() ? Serial.available() : 0;
#elif TELEMETRY_UART_ENABLED
    return telemetryUart.available();
#else
    return 0;
#endif
}

int MavlinkTransport::read() {
#if MAVLINK_USB_ENABLED && TELEMETRY_UART_ENABLED
#if MAVLINK_TELEMETRY_RX_ENABLED
    if (_readUsbNext && UsbCdcTx::connected() && Serial.available()) {
        _readUsbNext = false;
        return UsbCdcTx::connected() ? Serial.read() : -1;
    }
    if (telemetryUart.available()) {
        _readUsbNext = true;
        return telemetryUart.read();
    }
    if (UsbCdcTx::connected() && Serial.available()) {
        return UsbCdcTx::connected() ? Serial.read() : -1;
    }
    return -1;
#else
    return Serial.available() ? Serial.read() : -1;
#endif
#elif MAVLINK_USB_ENABLED
    return Serial.available() ? Serial.read() : -1;
#elif TELEMETRY_UART_ENABLED
    return telemetryUart.read();
#else
    return -1;
#endif
}

#ifdef UNIT_TEST
void MavlinkTransport::resetCapture() {
    _captureSize = 0;
}
#endif
