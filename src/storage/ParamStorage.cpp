#include "ParamStorage.h"
#include "RPFlashWriter.h"

#include <string.h>
#include <cmath>

#if !defined(UNIT_TEST)
#include "hardware/flash.h"
#include "pico/platform.h"

namespace {
struct ParamFlashWriteContext {
    uint32_t offset;
    const uint8_t* page;
};

struct LegacyParamStorageBlob {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
    float values[PARAM_STORAGE_MAX_VALUES];
    uint32_t checksum;
};

uint32_t legacyParamChecksum(const LegacyParamStorageBlob& blob) {
    LegacyParamStorageBlob copy = blob;
    copy.checksum = 0;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&copy);
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < sizeof(LegacyParamStorageBlob); ++i) {
        sum ^= bytes[i];
        sum *= 16777619u;
    }
    return sum;
}

bool legacyParamValid(const LegacyParamStorageBlob& blob) {
    return blob.magic == PARAM_STORAGE_MAGIC &&
           blob.version == PARAM_STORAGE_VERSION &&
           blob.count <= PARAM_STORAGE_MAX_VALUES &&
           blob.checksum == legacyParamChecksum(blob);
}

void __not_in_flash_func(programParamFlash)(void* opaque) {
    auto* context = static_cast<ParamFlashWriteContext*>(opaque);
    flash_range_erase(context->offset, FLASH_SECTOR_SIZE);
    flash_range_program(context->offset, context->page, FLASH_PAGE_SIZE);
}

bool paramSlotMatches(uint32_t offset, const ParamStorageBlob& expected) {
    ParamStorageBlob candidate;
    memcpy(&candidate, reinterpret_cast<const void*>(XIP_BASE + offset), sizeof(candidate));
    return ParamStorage::hasValidEnvelope(candidate) &&
           candidate.generation == expected.generation &&
           memcmp(&candidate, &expected, sizeof(ParamStorageBlob)) == 0;
}
}
#endif

static_assert(sizeof(ParamStorageBlob) <= 256, "ParamStorageBlob must fit in one flash page");

ParamStorageBlob ParamStorage::makeBlob(const float* values, size_t count) {
    ParamStorageBlob blob = {};
    if (!values || !count || count > PARAM_STORAGE_MAX_VALUES) return blob;
    blob.magic = PARAM_STORAGE_MAGIC;
    blob.version = PARAM_STORAGE_VERSION;
    blob.count = (uint16_t)count;
    blob.generation = 1;

    for (size_t i = 0; i < blob.count; i++) {
        blob.values[i] = values[i];
    }

    blob.checksum = checksum(blob);
    return blob;
}

ParamStorageBlob ParamStorage::withGeneration(ParamStorageBlob blob, uint32_t generation) {
    blob.generation = generation == 0 ? 1 : generation;
    blob.checksum = checksum(blob);
    return blob;
}

uint32_t ParamStorage::checksum(const ParamStorageBlob& blob) {
    ParamStorageBlob copy = blob;
    copy.checksum = 0;

    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&copy);
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < sizeof(ParamStorageBlob); i++) {
        sum ^= bytes[i];
        sum *= 16777619u;
    }
    return sum;
}

bool ParamStorage::hasValidEnvelope(const ParamStorageBlob& blob) {
    if (blob.magic != PARAM_STORAGE_MAGIC) return false;
    if (blob.version != PARAM_STORAGE_VERSION) return false;
    if (blob.count > PARAM_STORAGE_MAX_VALUES) return false;
    if (blob.checksum != checksum(blob)) return false;
    return true;
}

bool ParamStorage::isValid(const ParamStorageBlob& blob, size_t expectedCount) {
    if (!hasValidEnvelope(blob)) return false;
    if (blob.count != expectedCount) return false;
    return true;
}

bool MemoryParamStorage::load(ParamStorageBlob& blob) {
    if (!_hasBlob) return false;
    blob = _blob;
    return true;
}

bool MemoryParamStorage::save(const ParamStorageBlob& blob) {
    if (!ParamStorage::hasValidEnvelope(blob)) return false;
    _blob = blob;
    _hasBlob = true;
    return true;
}

void MemoryParamStorage::clear() {
    _blob = {};
    _hasBlob = false;
}

#if !defined(UNIT_TEST)
namespace {
static_assert(PARAM_STORAGE_SLOT_COUNT == 2, "Alternate slots require two sectors");
bool readParams(ParamStorageBlob& blob, uint8_t& active) {
    constexpr uint32_t FLASH_BASE_OFFSET = PICO_FLASH_SIZE_BYTES - (4 * FLASH_SECTOR_SIZE);
    bool found = false;
    ParamStorageBlob best = {};
    for (uint8_t slot = 0; slot < PARAM_STORAGE_SLOT_COUNT; ++slot) {
        const uint32_t offset = FLASH_BASE_OFFSET + ((uint32_t)slot * FLASH_SECTOR_SIZE);
        ParamStorageBlob candidate;
        memcpy(&candidate, reinterpret_cast<const void*>(XIP_BASE + offset), sizeof(candidate));
        if (ParamStorage::hasValidEnvelope(candidate) &&
            (!found || RPFlashWriter::newer(candidate.generation, best.generation))) {
            active = slot;
            best = candidate;
            found = true;
        }
    }
    if (!found) {
        constexpr uint32_t LEGACY_OFFSET = PICO_FLASH_SIZE_BYTES - (2 * FLASH_SECTOR_SIZE);
        LegacyParamStorageBlob legacyBlob;
        memcpy(&legacyBlob, reinterpret_cast<const void*>(XIP_BASE + LEGACY_OFFSET), sizeof(legacyBlob));
        if (!legacyParamValid(legacyBlob)) {
            return false;
        }
        blob = ParamStorage::makeBlob(legacyBlob.values, legacyBlob.count);
        return ParamStorage::hasValidEnvelope(blob);
    }
    blob = best;
    return true;
}
}
#endif

bool RPFlashParamStorage::load(ParamStorageBlob& blob) {
#if defined(UNIT_TEST)
    (void)blob;
    return false;
#else
    RPFlashWriter transaction;
    uint8_t active = 0;
    return transaction && readParams(blob, active);
#endif
}

bool RPFlashParamStorage::save(const ParamStorageBlob& blob) {
    if (!ParamStorage::hasValidEnvelope(blob) || !blob.count) return false;
    for (size_t i = 0; i < blob.count; ++i) {
        if (!std::isfinite(blob.values[i])) return false;
    }

#if defined(UNIT_TEST)
    (void)blob;
    return false;
#else
    constexpr uint32_t FLASH_BASE_OFFSET = PICO_FLASH_SIZE_BYTES - (4 * FLASH_SECTOR_SIZE);
    constexpr size_t PAGE_SIZE = FLASH_PAGE_SIZE;
    alignas(FLASH_PAGE_SIZE) uint8_t page[PAGE_SIZE];

    RPFlashWriter transaction;
    if (!transaction) return false;
    uint8_t active = 0;
    ParamStorageBlob existing = {};
    const bool hasExisting = readParams(existing, active);
    if (hasExisting && existing.count == blob.count &&
        memcmp(existing.values, blob.values, sizeof(float) * blob.count) == 0) {
        return true;
    }
    const uint32_t nextGeneration = hasExisting ? existing.generation + 1U : 1U;
    const uint8_t slot = active ^ 1u;
    const ParamStorageBlob journalBlob = ParamStorage::withGeneration(blob, nextGeneration);

    memset(page, 0xFF, sizeof(page));
    memcpy(page, &journalBlob, sizeof(ParamStorageBlob));

    ParamFlashWriteContext context = {
        FLASH_BASE_OFFSET + ((uint32_t)slot * FLASH_SECTOR_SIZE),
        page
    };
    constexpr uint8_t FLASH_WRITE_ATTEMPTS = 3;
    for (uint8_t attempt = 0; attempt < FLASH_WRITE_ATTEMPTS; ++attempt) {
        if (transaction.execute(programParamFlash, &context) &&
            paramSlotMatches(context.offset, journalBlob)) {
            return true;
        }
        delay(5);
    }
    return false;
#endif
}
