#include "CalibrationStorage.h"
#include "RPFlashWriter.h"
#include <cmath>
#include <cstddef>
#include <cstring>

namespace {
// The version-1 flash layout has three implicit padding bytes following
// each valid flag. C++ member copies are not required to preserve them.
static_assert(sizeof(CalibrationBlob) == 64 && sizeof(ImuCalibration) == 32 &&
              sizeof(MagCalibration) == 16 && sizeof(bool) == 1,
              "Review the calibration record layout before changing its ABI");
static_assert(offsetof(CalibrationBlob, checksum) == 60, "Unexpected checksum offset");

struct CalibrationBytes {
    uint8_t data[sizeof(CalibrationBlob)];
};

CalibrationBytes encodeCalibration(const CalibrationBlob& blob) {
    CalibrationBytes bytes = {};
    constexpr size_t imu = offsetof(CalibrationBlob, imu);
    constexpr size_t mag = offsetof(CalibrationBlob, mag);
    std::memcpy(bytes.data, &blob, imu);
    std::memcpy(bytes.data + imu, &blob.imu, offsetof(ImuCalibration, valid) + 1);
    std::memcpy(bytes.data + mag, &blob.mag, offsetof(MagCalibration, valid) + 1);
    std::memcpy(bytes.data + offsetof(CalibrationBlob, checksum), &blob.checksum, sizeof(blob.checksum));
    return bytes;
}

// Keep the original version-1 FNV checksum, including four trailing zeros.
uint32_t recordChecksum(const uint8_t* bytes, size_t size) {
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < size; ++i) {
        if (i < size - sizeof(uint32_t)) sum ^= bytes[i];
        sum *= 16777619u;
    }
    return sum;
}
}


#if !defined(UNIT_TEST)
#include "hardware/flash.h"
#include "pico/platform.h"

namespace {
// Calibration uses sectors -6 and -5. Parameter storage owns -4 and -3,
// while the Arduino core reserves the final sector for EEPROM emulation.
constexpr uint32_t CALIBRATION_FLASH_BASE_OFFSET =
    PICO_FLASH_SIZE_BYTES - (6 * FLASH_SECTOR_SIZE);
constexpr uint32_t PREVIOUS_CALIBRATION_FLASH_BASE_OFFSET =
    PICO_FLASH_SIZE_BYTES - (CALIBRATION_STORAGE_SLOT_COUNT * FLASH_SECTOR_SIZE);

struct CalibrationFlashWriteContext {
    uint32_t offset;
    const uint8_t* page;
};

struct LegacyCalibrationBlob {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    ImuCalibration imu;
    MagCalibration mag;
    uint32_t checksum;
};

static_assert(sizeof(LegacyCalibrationBlob) == 60 &&
              offsetof(LegacyCalibrationBlob, checksum) == 56, "Unexpected legacy layout");

// Validate the exact stored bytes first, including any legacy nonzero padding.
// Do not construct bool objects until both on-flash representations are valid.
template <typename Record>
bool readCalibrationRecord(uint32_t offset, Record& result) {
    uint8_t raw[sizeof(Record)];
    std::memcpy(raw, reinterpret_cast<const void*>(XIP_BASE + offset), sizeof(raw));
    constexpr size_t imuValid = offsetof(Record, imu) + offsetof(ImuCalibration, valid);
    constexpr size_t magValid = offsetof(Record, mag) + offsetof(MagCalibration, valid);
    if (raw[imuValid] > 1 || raw[magValid] > 1) return false;
    uint32_t storedChecksum;
    std::memcpy(&storedChecksum, raw + offsetof(Record, checksum), sizeof(storedChecksum));
    if (storedChecksum != recordChecksum(raw, sizeof(raw))) return false;
    std::memcpy(&result, raw, sizeof(raw));
    return result.magic == CALIBRATION_STORAGE_MAGIC &&
           result.version == CALIBRATION_STORAGE_VERSION && result.size == sizeof(Record);
}

bool readCalibrationSlot(uint32_t offset, CalibrationBlob& blob) {
    if (!readCalibrationRecord(offset, blob)) return false;
    // A valid old record can have arbitrary padding. After checking
    // its original checksum, use the canonical checksum for RAM copies.
    blob.checksum = CalibrationStorage::checksum(blob);
    return CalibrationStorage::isValid(blob);
}

static_assert(CALIBRATION_STORAGE_SLOT_COUNT == 2, "Alternate slots require two sectors");
bool loadCalibrationJournal(uint32_t baseOffset, CalibrationBlob& best, uint8_t& active) {
    bool found = false;
    for (uint8_t slot = 0; slot < CALIBRATION_STORAGE_SLOT_COUNT; ++slot) {
        const uint32_t offset = baseOffset + ((uint32_t)slot * FLASH_SECTOR_SIZE);
        CalibrationBlob candidate = {};
        if (readCalibrationSlot(offset, candidate) &&
            (!found || RPFlashWriter::newer(candidate.generation, best.generation))) {
            active = slot;
            best = candidate;
            found = true;
        }
    }
    return found;
}

bool calibrationSlotMatches(uint32_t offset, const uint8_t* expected) {
    const auto* stored = reinterpret_cast<const uint8_t*>(XIP_BASE + offset);
    CalibrationBlob candidate = {};
    return std::memcmp(stored, expected, sizeof(CalibrationBlob)) == 0 &&
           readCalibrationSlot(offset, candidate);
}

void __not_in_flash_func(programCalibrationFlash)(void* opaque) {
    auto* context = static_cast<CalibrationFlashWriteContext*>(opaque);
    flash_range_erase(context->offset, FLASH_SECTOR_SIZE);
    flash_range_program(context->offset, context->page, FLASH_PAGE_SIZE);
}
}
#endif

static_assert(sizeof(CalibrationBlob) <= 256, "CalibrationBlob must fit in one flash page");

CalibrationBlob CalibrationStorage::makeBlob(const ImuCalibration& imu, const MagCalibration& mag) {
    CalibrationBlob blob = {};
    blob.magic = CALIBRATION_STORAGE_MAGIC;
    blob.version = CALIBRATION_STORAGE_VERSION;
    blob.size = sizeof(CalibrationBlob);
    blob.generation = 1;
    blob.imu = imu;
    blob.mag = mag;
    blob.checksum = checksum(blob);
    return blob;
}

CalibrationBlob CalibrationStorage::withGeneration(CalibrationBlob blob, uint32_t generation) {
    blob.generation = generation == 0 ? 1 : generation;
    blob.checksum = checksum(blob);
    return blob;
}

uint32_t CalibrationStorage::checksum(const CalibrationBlob& blob) {
    const auto bytes = encodeCalibration(blob);
    return recordChecksum(bytes.data, sizeof(bytes.data));
}

bool CalibrationStorage::isValid(const CalibrationBlob& blob) {
    if (blob.magic != CALIBRATION_STORAGE_MAGIC) return false;
    if (blob.version != CALIBRATION_STORAGE_VERSION) return false;
    if (blob.size != sizeof(CalibrationBlob)) return false;
    if (blob.checksum != checksum(blob)) return false;
    if (!blob.imu.valid && !blob.mag.valid) return false;
    if (blob.imu.valid && (!std::isfinite(blob.imu.gyroBiasX) || !std::isfinite(blob.imu.gyroBiasY) ||
        !std::isfinite(blob.imu.gyroBiasZ) || !std::isfinite(blob.imu.accelBiasX) ||
        !std::isfinite(blob.imu.accelBiasY) || !std::isfinite(blob.imu.accelBiasZ) ||
        !std::isfinite(blob.imu.gyroTempCoeff))) return false;
    if (blob.mag.valid && (!std::isfinite(blob.mag.hardIronX) ||
        !std::isfinite(blob.mag.hardIronY) || !std::isfinite(blob.mag.hardIronZ))) return false;
    return true;
}

bool MemoryCalibrationStorage::load(CalibrationBlob& blob) {
    if (!_hasBlob || !CalibrationStorage::isValid(_blob)) return false;
    blob = _blob;
    return true;
}

bool MemoryCalibrationStorage::save(const CalibrationBlob& blob) {
    if (!CalibrationStorage::isValid(blob)) return false;
    _blob = blob;
    _hasBlob = true;
    return true;
}

void MemoryCalibrationStorage::clear() {
    _blob = {};
    _hasBlob = false;
}

#if !defined(UNIT_TEST)
namespace {
bool readCalibration(CalibrationBlob& blob, uint8_t& active) {
    if (loadCalibrationJournal(CALIBRATION_FLASH_BASE_OFFSET, blob, active)) return true;
    // Old journal sectors are read-only migration sources. Do not let a
    // stale record override a valid new journal across a generation wrap.
    uint8_t legacySlot = 0;
    if (loadCalibrationJournal(PREVIOUS_CALIBRATION_FLASH_BASE_OFFSET, blob, legacySlot)) return true;
    constexpr uint32_t LEGACY_OFFSET = PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE;
    LegacyCalibrationBlob legacyBlob = {};
    if (!readCalibrationRecord(LEGACY_OFFSET, legacyBlob)) return false;
    blob = CalibrationStorage::makeBlob(legacyBlob.imu, legacyBlob.mag);
    return CalibrationStorage::isValid(blob);
}
}
#endif

bool RPFlashCalibrationStorage::load(CalibrationBlob& blob) {
#if defined(UNIT_TEST)
    (void)blob;
    return false;
#else
    RPFlashWriter transaction;
    uint8_t active = 0;
    return transaction && readCalibration(blob, active);
#endif
}

bool RPFlashCalibrationStorage::save(const CalibrationBlob& blob) {
    _lastError = Error::None;
    if (!CalibrationStorage::isValid(blob)) {
        _lastError = Error::InvalidBlob;
        return false;
    }

#if defined(UNIT_TEST)
    (void)blob;
    return false;
#else
    constexpr size_t PAGE_SIZE = FLASH_PAGE_SIZE;
    alignas(FLASH_PAGE_SIZE) uint8_t page[PAGE_SIZE];

    RPFlashWriter transaction;
    if (!transaction) {
        _lastError = Error::FlashResources;
        return false;
    }
    uint8_t active = 0;
    CalibrationBlob existing = {};
    const bool hasExisting = readCalibration(existing, active);
    if (hasExisting) {
        const auto prior = encodeCalibration(existing);
        const auto proposed = encodeCalibration(blob);
        constexpr size_t first = offsetof(CalibrationBlob, imu);
        constexpr size_t count = offsetof(CalibrationBlob, checksum) - first;
        if (std::memcmp(prior.data + first, proposed.data + first, count) == 0) return true;
    }
    const uint32_t nextGeneration = hasExisting ? existing.generation + 1U : 1U;
    const uint8_t slot = active ^ 1u;
    const CalibrationBlob journalBlob = CalibrationStorage::withGeneration(blob, nextGeneration);

    memset(page, 0xFF, sizeof(page));
    const auto bytes = encodeCalibration(journalBlob);
    std::memcpy(page, bytes.data, sizeof(bytes.data));

    CalibrationFlashWriteContext context = {
        CALIBRATION_FLASH_BASE_OFFSET + ((uint32_t)slot * FLASH_SECTOR_SIZE),
        page
    };
    constexpr uint8_t FLASH_WRITE_ATTEMPTS = 3;
    for (uint8_t attempt = 0; attempt < FLASH_WRITE_ATTEMPTS; ++attempt) {
        const bool executed = transaction.execute(programCalibrationFlash, &context);
        if (executed && calibrationSlotMatches(context.offset, page)) {
            _lastError = Error::None;
            return true;
        }
        _lastError = executed ? Error::VerifyFailed : Error::FlashNotPermitted;
        delay(5);
    }
    return false;
#endif
}

const char* RPFlashCalibrationStorage::lastError() const {
    switch (_lastError) {
        case Error::None: return "NONE";
        case Error::InvalidBlob: return "INVALID_BLOB";
        case Error::FlashTimeout: return "FLASH_TIMEOUT";
        case Error::FlashNotPermitted: return "FLASH_NOT_PERMITTED";
        case Error::FlashResources: return "FLASH_RESOURCES";
        case Error::VerifyFailed: return "VERIFY_FAILED";
        case Error::FlashError:
        default: return "FLASH_ERROR";
    }
}
