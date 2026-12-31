#include <unity.h>
#include <cstring>
#include <vector>
#include "board/Config.h"
#include "telemetry/BlackboxSink.h"

#undef BLACKBOX_OUTPUT_MODE
#define BLACKBOX_OUTPUT_MODE BLACKBOX_OUTPUT_BOTH

// Two byte streams with independently controllable output capacity.
class Capture : public IBlackboxSink {
  public:
    size_t space = 256;
    bool shortWrite = false;
    std::vector<std::vector<uint8_t>> records;
    bool begin() override { return true; }
    size_t availableForWrite() const override { return space; }
    size_t write(const uint8_t* bytes, size_t size) override {
        const size_t written = shortWrite ? size - 1 : size;
        records.emplace_back(bytes, bytes + written);
        return written;
    }
};
#define PIO_UART_H
static Capture telemetryUart, sd;
#include "../../src/utils/UsbCdcTx.cpp"
#include "../../src/telemetry/Blackbox.cpp"
#include "../../src/core/scheduling/Scheduler.cpp"

void setUp() {
    UsbCdcTx::resetForTest();
    Serial.connected = true;
    Serial.writeCapacity = 0;
    Serial.bytesWritten = 0;
    telemetryUart = Capture{};
    sd = Capture{};
    blackbox.setSink(&sd);
    setMockMillis(0);
    setMockMicros(0);
    blackbox.init();
}
void tearDown() {}

static void checkSequence(const std::vector<uint8_t>& bytes, uint32_t sequence) {
    BlackboxRecordHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    TEST_ASSERT_EQUAL_UINT32(sequence, header.sequence);
    TEST_ASSERT_EQUAL_UINT(sizeof(header) + header.payloadSize + 2, bytes.size());
    uint16_t checksum;
    std::memcpy(&checksum, bytes.data() + bytes.size() - 2, sizeof(checksum));
    TEST_ASSERT_EQUAL_HEX16(Blackbox::crc16(bytes.data(), bytes.size() - 2), checksum);
}

void test_full_uart_defers_both_paths_without_repeating_sd_or_blocking_usb() {
    telemetryUart.space = 0;
    blackbox.logTimingBudget({});
    for (unsigned i = 0; i < 1000; ++i) {
        setMockMillis(i * 5);
        UsbCdcTx::service();
        TEST_ASSERT_EQUAL_UINT8(0, blackbox.drain(2));
    }
    TEST_ASSERT_EQUAL_UINT(0, sd.records.size());
    TEST_ASSERT_EQUAL_UINT(0, telemetryUart.records.size());
    TEST_ASSERT_EQUAL_UINT(0, Serial.bytesWritten);
    TEST_ASSERT_GREATER_THAN_UINT(0, UsbCdcTx::queuedBytes());
    TEST_ASSERT_EQUAL_UINT8(1, blackbox.queuedRecords());
    TEST_ASSERT_EQUAL_UINT32(0, blackbox.droppedRecords());

    telemetryUart.space = 256;
    TEST_ASSERT_EQUAL_UINT8(1, blackbox.drain(1));
    TEST_ASSERT_EQUAL_UINT(1, sd.records.size());
    TEST_ASSERT_EQUAL_UINT(1, telemetryUart.records.size());
    checkSequence(sd.records[0], 0);
    TEST_ASSERT_TRUE(sd.records == telemetryUart.records);
    Serial.writeCapacity = 8;
    UsbCdcTx::service();
    TEST_ASSERT_EQUAL_UINT(8, Serial.bytesWritten);
}

void test_scheduled_drain_runs_before_new_sample_across_host_stalls() {
    // Same 5 ms USB service, 100 Hz drain and 50 Hz recording order as
    // taskTelemetry. Only the host clock and byte streams are controlled.
    Scheduler scheduler;
    blackbox.setLogRateHz(50);
    TEST_ASSERT_TRUE(scheduler.addTask("blackbox-drain", 100, [] { blackbox.drain(2); }));
    TEST_ASSERT_TRUE(scheduler.addTask("blackbox", 50, [] {
        blackbox.log(0, 0, 0, 0, 0, 0, 1000, 1500, 1500, 1500, true, SensorHealth::Invalid);
    }));
    auto tick = [&](unsigned ms) {
        setMockMillis(ms);
        setMockMicros(ms * 1000);
        UsbCdcTx::service();
        scheduler.tick(micros());
    };
    telemetryUart.space = 0;
    for (unsigned ms = 5; ms <= 5000; ms += 5) tick(ms);
    TEST_ASSERT_EQUAL_UINT32(500, scheduler.getTask(0)->runCount);
    TEST_ASSERT_EQUAL_UINT32(250, scheduler.getTask(1)->runCount);
    TEST_ASSERT_EQUAL_UINT(0, sd.records.size());
    TEST_ASSERT_EQUAL_UINT(0, Serial.bytesWritten);
    TEST_ASSERT_EQUAL_UINT32(243, blackbox.droppedRecords());
    TEST_ASSERT_EQUAL_UINT8(7, blackbox.queuedRecords());

    Serial.writeCapacity = 8;
    telemetryUart.space = 256;
    tick(5005);
    TEST_ASSERT_EQUAL_UINT(8, Serial.bytesWritten);
    TEST_ASSERT_EQUAL_UINT(0, sd.records.size());
    for (unsigned ms = 5010; ms <= 5050; ms += 5) tick(ms);
    TEST_ASSERT_EQUAL_UINT8(0, blackbox.queuedRecords());
    TEST_ASSERT_EQUAL_UINT(9, sd.records.size());
    TEST_ASSERT_TRUE(sd.records == telemetryUart.records);
    for (unsigned i = 0; i < 7; ++i) checkSequence(sd.records[i], i);
    checkSequence(sd.records[7], 250);
    checkSequence(sd.records[8], 251);
    TEST_ASSERT_EQUAL_UINT32(243, blackbox.droppedRecords());
    tick(5055);
    tick(5060);
    TEST_ASSERT_EQUAL_UINT8(1, blackbox.queuedRecords());
    TEST_ASSERT_EQUAL_UINT(9, sd.records.size());
}

void test_short_write_is_counted_once_and_does_not_jam_future_records() {
    for (auto* endpoint : {&sd, &telemetryUart}) {
        setUp();
        blackbox.logTimingBudget({});
        blackbox.logTimingBudget({});
        endpoint->shortWrite = true;
        TEST_ASSERT_EQUAL_UINT8(0, blackbox.drain());
        TEST_ASSERT_EQUAL_UINT8(1, blackbox.queuedRecords());
        TEST_ASSERT_EQUAL_UINT32(1, blackbox.droppedRecords());
        endpoint->shortWrite = false;
        TEST_ASSERT_EQUAL_UINT8(1, blackbox.drain());
        TEST_ASSERT_EQUAL_UINT8(0, blackbox.queuedRecords());
        TEST_ASSERT_EQUAL_UINT32(1, blackbox.droppedRecords());
        TEST_ASSERT_EQUAL_UINT(2, sd.records.size());
        TEST_ASSERT_EQUAL_UINT(2, telemetryUart.records.size());
        checkSequence(sd.records[1], 1);
        checkSequence(telemetryUart.records[1], 1);
    }
}
void test_overflow_keeps_fifo_order_and_exposes_gap_after_recovery() {
    sd.space = 0;
    for (int i = 0; i < 100; ++i) {
        blackbox.logTimingBudget({});
        TEST_ASSERT_EQUAL_UINT8(0, blackbox.drain(2));
    }
    constexpr uint8_t capacity = Blackbox::QUEUE_SLOTS - 1;
    TEST_ASSERT_EQUAL_UINT8(capacity, blackbox.queuedRecords());
    TEST_ASSERT_EQUAL_UINT32(100 - capacity, blackbox.droppedRecords());
    sd.space = 256;
    TEST_ASSERT_EQUAL_UINT8(0, blackbox.drain(0));
    TEST_ASSERT_EQUAL_UINT8(2, blackbox.drain(2));
    blackbox.logTimingBudget({});
    TEST_ASSERT_EQUAL_UINT8(capacity - 1, blackbox.drain());
    TEST_ASSERT_EQUAL_UINT(capacity + 1, sd.records.size());
    TEST_ASSERT_TRUE(sd.records == telemetryUart.records);
    for (uint8_t i = 0; i < capacity; ++i) checkSequence(sd.records[i], i);
    checkSequence(sd.records.back(), 100);
}
void test_rate_limiting_survives_millis_wrap() {
    blackbox.setLogRateHz(50);
    for (uint32_t t : {UINT32_MAX - 9u, 8u, 10u, 11u}) {
        setMockMillis(t);
        blackbox.log(0, 0, 0, 0, 0, 0, 1000, 1500, 1500, 1500, true, SensorHealth::Invalid);
    }
    TEST_ASSERT_EQUAL_UINT8(2, blackbox.drain());
    checkSequence(sd.records[0], 0);
    checkSequence(sd.records[1], 1);
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_full_uart_defers_both_paths_without_repeating_sd_or_blocking_usb);
    RUN_TEST(test_scheduled_drain_runs_before_new_sample_across_host_stalls);
    RUN_TEST(test_short_write_is_counted_once_and_does_not_jam_future_records);
    RUN_TEST(test_overflow_keeps_fifo_order_and_exposes_gap_after_recovery);
    RUN_TEST(test_rate_limiting_survives_millis_wrap);
    return UNITY_END();
}
