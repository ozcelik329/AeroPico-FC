#include <unity.h>
#undef MAVLINK_PARAMS_ENABLED
#include "telemetry/MavlinkHandler.h"
#include "../../src/utils/UsbCdcTx.cpp"
#include "../../src/utils/BootLogger.cpp"
#include "../../src/utils/Logger.cpp"
#include "../../src/telemetry/MavlinkTransport.cpp"
#include "../../src/telemetry/MavlinkHandler.cpp"

PioUart telemetryUart;

void setUp() {
    setMockMillis(0);
    setMockMicros(0);
    Serial.connected = false;
    Serial.rxData = nullptr;
    Serial.rxSize = 0;
    Serial.writeCapacity = 0;
    Serial.bytesWritten = 0;
    UsbCdcTx::resetForTest();
    mavlinkTransport = MavlinkTransport{};
    mavlink_reset_channel_status(MAVLINK_COMM_1);
}

void tearDown() {}

static unsigned countHeartbeats() {
    mavlink_message_t msg{};
    mavlink_status_t status{};
    unsigned count = 0;
    for (size_t i = 0; i < mavlinkTransport.captureSize(); ++i) {
        if (mavlink_parse_char(MAVLINK_COMM_1, mavlinkTransport.capture()[i], &msg, &status) &&
            msg.msgid == MAVLINK_MSG_ID_HEARTBEAT) {
            TEST_ASSERT_FALSE(mavlink_msg_heartbeat_get_base_mode(&msg) & MAV_MODE_FLAG_SAFETY_ARMED);
            ++count;
        }
    }
    return count;
}

void test_boot_logs_never_wait_or_write_before_session() {
    BootLogger::printBanner();
    Logger::init();
    BootLogger::printBootComplete();
    const auto initial = UsbCdcTx::queuedBytes();
    TEST_ASSERT_GREATER_THAN(0, initial);
    for (unsigned i = 0; i < 200; ++i) {
        setMockMillis(i * 5);
        mavlinkTransport.serviceUsbTx();
    }
    TEST_ASSERT_EQUAL(0, Serial.bytesWritten);
    TEST_ASSERT_EQUAL(initial, UsbCdcTx::queuedBytes());
    TEST_ASSERT_FALSE(UsbCdcTx::writableNow());
    Serial.connected = true;
    Serial.writeCapacity = 7;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL(7, Serial.bytesWritten);
    TEST_ASSERT_EQUAL(initial - 7, UsbCdcTx::queuedBytes());
}

void test_first_writable_update_requests_actual_heartbeat_on_each_attach() {
    MavlinkHandler handler;
    handler.update();
    TEST_ASSERT_EQUAL(0, mavlinkTransport.captureSize());
    Serial.connected = true;
    handler.update(); // millis() == 0 must not imply that TX has space
    TEST_ASSERT_FALSE(UsbCdcTx::writableNow());
    TEST_ASSERT_EQUAL(0, mavlinkTransport.captureSize());
    Serial.writeCapacity = 64;
    setMockMillis(20);
    handler.update();
    TEST_ASSERT_EQUAL(1, countHeartbeats());
    mavlinkTransport.resetCapture();
    setMockMillis(40);
    handler.update();
    TEST_ASSERT_EQUAL(0, countHeartbeats());
    Serial.connected = false;
    mavlinkTransport.serviceUsbTx();
    Serial.connected = true;
    setMockMillis(60);
    handler.update();
    TEST_ASSERT_EQUAL(1, countHeartbeats());
    TEST_ASSERT_EQUAL(1, UsbCdcTx::session());
}

void test_unparsed_rx_is_discarded_on_disconnect() {
    uint8_t input[] = {0xfd, 3, 1};
    Serial.connected = true;
    Serial.rxData = input;
    Serial.rxSize = sizeof(input);
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL(sizeof(input), mavlinkTransport.available());
    Serial.connected = false;
    mavlinkTransport.serviceUsbTx();
    Serial.connected = true;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL(0, mavlinkTransport.available());
    TEST_ASSERT_EQUAL(-1, mavlinkTransport.read());
}

void test_one_bounded_rx_window_and_no_lost_tail() {
    uint8_t input[520];
    for (unsigned i = 0; i < sizeof(input); ++i) input[i] = static_cast<uint8_t>(i);
    Serial.connected = true;
    Serial.rxData = input;
    Serial.rxSize = sizeof(input);
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL(512, mavlinkTransport.available());
    TEST_ASSERT_EQUAL(8, Serial.available());
    TEST_ASSERT_EQUAL(input[0], mavlinkTransport.read());
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL(511, mavlinkTransport.available());
    for (unsigned i = 1; i < 512; ++i) TEST_ASSERT_EQUAL(input[i], mavlinkTransport.read());
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_EQUAL(8, mavlinkTransport.available());
    for (unsigned i = 512; i < sizeof(input); ++i) TEST_ASSERT_EQUAL(input[i], mavlinkTransport.read());
    TEST_ASSERT_EQUAL(-1, mavlinkTransport.read());
}

void test_wraparound_does_not_make_an_unwritable_fifo_writable() {
    Serial.connected = true;
    Serial.writeCapacity = 32;
    setMockMillis(UINT32_MAX - 10);
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_TRUE(UsbCdcTx::writableNow());
    Serial.writeCapacity = 0;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_FALSE(UsbCdcTx::writableNow());
    setMockMillis(50);
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_TRUE(UsbCdcTx::congested());
    Serial.writeCapacity = 32;
    mavlinkTransport.serviceUsbTx();
    TEST_ASSERT_TRUE(mavlinkTransport.heartbeatDue());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_boot_logs_never_wait_or_write_before_session);
    RUN_TEST(test_first_writable_update_requests_actual_heartbeat_on_each_attach);
    RUN_TEST(test_unparsed_rx_is_discarded_on_disconnect);
    RUN_TEST(test_one_bounded_rx_window_and_no_lost_tail);
    RUN_TEST(test_wraparound_does_not_make_an_unwritable_fifo_writable);
    return UNITY_END();
}
