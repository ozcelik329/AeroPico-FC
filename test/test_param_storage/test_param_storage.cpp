#include <unity.h>

#include "storage/ParamStorage.h"

#include "../../src/storage/ParamStorage.cpp"

static ParamStorageBlob makeBlob() {
    float values[3] = {1.0f, 2.0f, 3.0f};
    return ParamStorage::makeBlob(values, 3);
}

void test_param_storage_rejects_bad_magic() {
    ParamStorageBlob blob = makeBlob();
    blob.magic ^= 0x55u;
    blob.checksum = ParamStorage::checksum(blob);

    TEST_ASSERT_FALSE(ParamStorage::isValid(blob, 3));
}

void test_param_storage_rejects_version_mismatch() {
    ParamStorageBlob blob = makeBlob();
    blob.version++;
    blob.checksum = ParamStorage::checksum(blob);

    TEST_ASSERT_FALSE(ParamStorage::isValid(blob, 3));
}

void test_param_storage_rejects_count_mismatch() {
    ParamStorageBlob blob = makeBlob();

    TEST_ASSERT_FALSE(ParamStorage::isValid(blob, 4));
}

void test_param_storage_accepts_valid_envelope_with_different_count() {
    ParamStorageBlob blob = makeBlob();

    TEST_ASSERT_TRUE(ParamStorage::hasValidEnvelope(blob));
    TEST_ASSERT_FALSE(ParamStorage::isValid(blob, 4));
}

void test_param_storage_rejects_checksum_mismatch() {
    ParamStorageBlob blob = makeBlob();
    blob.values[1] = 99.0f;

    TEST_ASSERT_FALSE(ParamStorage::isValid(blob, 3));
}

void test_memory_param_storage_round_trip() {
    MemoryParamStorage storage;
    ParamStorageBlob saved = makeBlob();
    ParamStorageBlob loaded = {};

    TEST_ASSERT_TRUE(storage.save(saved));
    TEST_ASSERT_TRUE(storage.load(loaded));
    TEST_ASSERT_TRUE(ParamStorage::isValid(loaded, 3));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.0f, loaded.values[1]);
}

void test_param_storage_generation_recomputes_checksum() {
    ParamStorageBlob blob = makeBlob();
    ParamStorageBlob gen = ParamStorage::withGeneration(blob, 7);

    TEST_ASSERT_TRUE(ParamStorage::hasValidEnvelope(gen));
    TEST_ASSERT_EQUAL_UINT32(7, gen.generation);
    TEST_ASSERT_NOT_EQUAL(blob.checksum, gen.checksum);
}

void test_oversized_or_missing_source_never_saves_partial_parameters() {
    MemoryParamStorage storage;
    const auto first = makeBlob();
    TEST_ASSERT_TRUE(storage.save(first));
    const float value = 9.0f;
    TEST_ASSERT_FALSE(storage.save(ParamStorage::makeBlob(nullptr, 1)));
    TEST_ASSERT_FALSE(storage.save(ParamStorage::makeBlob(&value, 0)));
    TEST_ASSERT_FALSE(storage.save(ParamStorage::makeBlob(&value, PARAM_STORAGE_MAX_VALUES + 1)));
    ParamStorageBlob result{};
    TEST_ASSERT_TRUE(storage.load(result));
    TEST_ASSERT_EQUAL_MEMORY(&first, &result, sizeof(result));
}
int main() {
    UNITY_BEGIN();
    RUN_TEST(test_oversized_or_missing_source_never_saves_partial_parameters);
    RUN_TEST(test_param_storage_rejects_bad_magic);
    RUN_TEST(test_param_storage_rejects_version_mismatch);
    RUN_TEST(test_param_storage_rejects_count_mismatch);
    RUN_TEST(test_param_storage_accepts_valid_envelope_with_different_count);
    RUN_TEST(test_param_storage_rejects_checksum_mismatch);
    RUN_TEST(test_memory_param_storage_round_trip);
    RUN_TEST(test_param_storage_generation_recomputes_checksum);
    return UNITY_END();
}
