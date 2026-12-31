#include <unity.h>
#include <Arduino.h>
#include <thread>
#include "hardware/flash.h"

// Compile both on-device branches with a bounded RAM peripheral model.
// The regular UNIT_TEST branches deliberately reject physical access.
#undef UNIT_TEST
#define __FREERTOS 1
#include "../../src/storage/RPFlashWriter.cpp"
#include "../../src/storage/ParamStorage.cpp"
#include "../../src/storage/CalibrationStorage.cpp"

namespace {
using namespace JournalTest;
ParamStorageBlob params(float value) {
    return ParamStorage::makeBlob(&value, 1);
}
CalibrationBlob cal(float value) {
    ImuCalibration imu = {};
    imu.gyroBiasX = value;
    imu.valid = true;
    return CalibrationStorage::makeBlob(imu, {});
}
template <class T>
void seed(unsigned sector, const T& blob) {
    std::memcpy(JournalTest::data + sector * FLASH_SECTOR_SIZE, &blob, sizeof(blob));
}

void test_alternating_pages_survive_every_truncated_parameter_record() {
    RPFlashParamStorage journal;
    const auto first = params(1), next = params(2);
    ParamStorageBlob out{};
    for (unsigned length = 0; length < sizeof(ParamStorageBlob); ++length) {
        reset();
        TEST_ASSERT_TRUE(journal.save(first));
        writeLimit = length;
        TEST_ASSERT_FALSE(journal.save(next));
        TEST_ASSERT_TRUE(journal.load(out));
        TEST_ASSERT_EQUAL_FLOAT(1, out.values[0]);
        TEST_ASSERT_EQUAL_UINT32(4, programs); // first save and three attempts
        TEST_ASSERT_EQUAL_UINT32(programs, lockouts);
        TEST_ASSERT_FALSE(parked);
    }
}
void test_alternating_pages_survive_every_truncated_calibration_record() {
    RPFlashCalibrationStorage journal;
    const auto first = cal(1), next = cal(2);
    CalibrationBlob out{};
    for (unsigned length = 0; length < sizeof(CalibrationBlob); ++length) {
        reset();
        TEST_ASSERT_TRUE(journal.save(first));
        writeLimit = length;
        TEST_ASSERT_FALSE(journal.save(next));
        TEST_ASSERT_EQUAL_STRING("VERIFY_FAILED", journal.lastError());
        TEST_ASSERT_TRUE(journal.load(out));
        TEST_ASSERT_EQUAL_FLOAT(1, out.imu.gyroBiasX);
        TEST_ASSERT_EQUAL_UINT32(4, programs);
        TEST_ASSERT_EQUAL_UINT32(programs, lockouts);
        TEST_ASSERT_FALSE(parked);
    }
}
void test_newest_flash_slot_survives_generation_wrap_and_next_erase_failure() {
    // Either physical sector can contain the most recent record.
    for (int slot : {0, 1}) {
        reset();
        RPFlashParamStorage p;
        RPFlashCalibrationStorage c;
        seed(4 + slot, ParamStorage::withGeneration(params(1), UINT32_MAX));
        seed(2 + slot, CalibrationStorage::withGeneration(cal(1), UINT32_MAX));
        ParamStorageBlob pv{};
        CalibrationBlob cv{};
        TEST_ASSERT_TRUE(p.save(params(2)));
        TEST_ASSERT_TRUE(c.save(cal(2)));
        TEST_ASSERT_TRUE(p.load(pv));
        TEST_ASSERT_TRUE(c.load(cv));
        TEST_ASSERT_EQUAL_UINT32(1, pv.generation);
        TEST_ASSERT_EQUAL_UINT32(1, cv.generation);
        TEST_ASSERT_EQUAL_FLOAT(2, pv.values[0]);
        TEST_ASSERT_EQUAL_FLOAT(2, cv.imu.gyroBiasX);
        writeLimit = 0;
        TEST_ASSERT_FALSE(p.save(params(3)));
        TEST_ASSERT_FALSE(c.save(cal(3)));
        TEST_ASSERT_TRUE(p.load(pv));
        TEST_ASSERT_TRUE(c.load(cv));
        TEST_ASSERT_EQUAL_FLOAT(2, pv.values[0]);
        TEST_ASSERT_EQUAL_FLOAT(2, cv.imu.gyroBiasX);
        writeLimit = FLASH_PAGE_SIZE;
        TEST_ASSERT_TRUE(p.save(params(3)));
        TEST_ASSERT_TRUE(c.save(cal(3)));
        TEST_ASSERT_TRUE(p.load(pv));
        TEST_ASSERT_TRUE(c.load(cv));
        TEST_ASSERT_EQUAL_UINT32(2, pv.generation);
        TEST_ASSERT_EQUAL_UINT32(2, cv.generation);
    }
}
void test_concurrent_journal_users_fail_fast_and_unlock_on_scope_exit() {
    reset();
    RPFlashParamStorage p;
    RPFlashCalibrationStorage c;
    bool anySucceeded = false;
    {
        RPFlashWriter reservation;
        TEST_ASSERT_TRUE(bool(reservation));
        std::thread other([&] {
            ParamStorageBlob pv{};
            CalibrationBlob cv{};
            anySucceeded = p.save(params(2)) || c.save(cal(2)) || p.load(pv) || c.load(cv);
        });
        other.join();
        TEST_ASSERT_FALSE(anySucceeded);
        TEST_ASSERT_EQUAL_STRING("FLASH_RESOURCES", c.lastError());
        TEST_ASSERT_EQUAL_UINT32(0, erases);
        TEST_ASSERT_EQUAL_UINT32(0, lockouts);
    }
    TEST_ASSERT_TRUE(p.save(params(3)));
    TEST_ASSERT_TRUE(c.save(cal(3)));
    TEST_ASSERT_TRUE(p.save(params(3)));
    TEST_ASSERT_TRUE(c.save(cal(3)));
    TEST_ASSERT_EQUAL_UINT32(2, erases);
    TEST_ASSERT_EQUAL_UINT32(2, programs);
    TEST_ASSERT_EQUAL_UINT32(2, lockouts);
}
void test_invalid_records_cannot_displace_previous_calibration_or_parameters() {
    reset();
    RPFlashParamStorage p;
    RPFlashCalibrationStorage c;
    TEST_ASSERT_TRUE(p.save(params(10)));
    TEST_ASSERT_TRUE(c.save(cal(10)));
    TEST_ASSERT_FALSE(p.save(params(NAN)));
    TEST_ASSERT_FALSE(p.save(params(INFINITY)));
    TEST_ASSERT_FALSE(c.save(cal(NAN)));
    TEST_ASSERT_FALSE(c.save(cal(-INFINITY)));
    TEST_ASSERT_EQUAL_UINT32(2, programs);
    // Corrupt boolean with otherwise correct raw checksum. Never evaluate
    // a noncanonical bool from a damaged or incompletely programmed page.
    auto corrupt = CalibrationStorage::withGeneration(cal(11), 2);
    auto encoded = encodeCalibration(corrupt);
    encoded.data[offsetof(CalibrationBlob, imu) + offsetof(ImuCalibration, valid)] = 3;
    const uint32_t sum = recordChecksum(encoded.data, sizeof(encoded));
    std::memcpy(encoded.data + offsetof(CalibrationBlob, checksum), &sum, sizeof(sum));
    seed(2, encoded);
    CalibrationBlob cv{};
    ParamStorageBlob pv{};
    TEST_ASSERT_TRUE(c.load(cv));
    TEST_ASSERT_TRUE(p.load(pv));
    TEST_ASSERT_EQUAL_FLOAT(10, cv.imu.gyroBiasX);
    TEST_ASSERT_EQUAL_FLOAT(10, pv.values[0]);
}
void test_legacy_params_survive_interrupted_migration_and_corruption() {
    reset();
    RPFlashParamStorage p;
    LegacyParamStorageBlob legacy{};
    legacy.magic = PARAM_STORAGE_MAGIC;
    legacy.version = PARAM_STORAGE_VERSION;
    legacy.count = 1;
    legacy.values[0] = 9;
    legacy.checksum = legacyParamChecksum(legacy);
    seed(6, legacy);
    ParamStorageBlob out{};
    TEST_ASSERT_TRUE(p.load(out));
    TEST_ASSERT_EQUAL_FLOAT(9, out.values[0]);
    writeLimit = sizeof(ParamStorageBlob) / 2;
    TEST_ASSERT_FALSE(p.save(params(10)));
    TEST_ASSERT_TRUE(p.load(out));
    TEST_ASSERT_EQUAL_FLOAT(9, out.values[0]);
    writeLimit = FLASH_PAGE_SIZE;
    TEST_ASSERT_TRUE(p.save(params(10)));
    TEST_ASSERT_TRUE(p.save(params(11)));
    TEST_ASSERT_TRUE(p.load(out));
    TEST_ASSERT_EQUAL_FLOAT(11, out.values[0]);
    JournalTest::data[4 * FLASH_SECTOR_SIZE + offsetof(ParamStorageBlob, checksum)] ^= 0x40;
    TEST_ASSERT_TRUE(p.load(out));
    TEST_ASSERT_EQUAL_FLOAT(10, out.values[0]);
    TEST_ASSERT_EQUAL_MEMORY(&legacy, JournalTest::data + 6 * FLASH_SECTOR_SIZE, sizeof(legacy));
}
void test_legacy_journal_migrates_once_with_normalized_padding() {
    reset();
    RPFlashCalibrationStorage c;
    auto raw = encodeCalibration(CalibrationStorage::withGeneration(cal(11), UINT32_MAX));
    raw.data[offsetof(CalibrationBlob, imu) + offsetof(ImuCalibration, valid) + 1] = 0xbc;
    const uint32_t sum = recordChecksum(raw.data, sizeof(raw));
    std::memcpy(raw.data + offsetof(CalibrationBlob, checksum), &sum, sizeof(sum));
    seed(6, raw);
    CalibrationBlob cv{};
    TEST_ASSERT_TRUE(c.load(cv));
    TEST_ASSERT_TRUE(CalibrationStorage::isValid(cv));
    TEST_ASSERT_EQUAL_FLOAT(11, cv.imu.gyroBiasX);
    TEST_ASSERT_TRUE(c.save(cal(12)));
    TEST_ASSERT_TRUE(c.load(cv));
    TEST_ASSERT_EQUAL_FLOAT(12, cv.imu.gyroBiasX);
    TEST_ASSERT_EQUAL_UINT32(1, cv.generation);
    TEST_ASSERT_EQUAL_MEMORY(raw.data, JournalTest::data + 6 * FLASH_SECTOR_SIZE, sizeof(raw));
}
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_alternating_pages_survive_every_truncated_parameter_record);
    RUN_TEST(test_alternating_pages_survive_every_truncated_calibration_record);
    RUN_TEST(test_newest_flash_slot_survives_generation_wrap_and_next_erase_failure);
    RUN_TEST(test_concurrent_journal_users_fail_fast_and_unlock_on_scope_exit);
    RUN_TEST(test_invalid_records_cannot_displace_previous_calibration_or_parameters);
    RUN_TEST(test_legacy_params_survive_interrupted_migration_and_corruption);
    RUN_TEST(test_legacy_journal_migrates_once_with_normalized_padding);
    return UNITY_END();
}
