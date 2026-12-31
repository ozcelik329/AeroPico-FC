#ifndef CALIBRATION_STORAGE_H
#define CALIBRATION_STORAGE_H

#include <Arduino.h>
#include <atomic>
#include "../types.h"

static constexpr uint32_t CALIBRATION_STORAGE_MAGIC = 0x41504341; // APCA
static constexpr uint16_t CALIBRATION_STORAGE_VERSION = 1;
static constexpr uint8_t CALIBRATION_STORAGE_SLOT_COUNT = 2;

struct CalibrationBlob {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint32_t generation;
    ImuCalibration imu;
    MagCalibration mag;
    uint32_t checksum;
};

class ICalibrationStorage {
  public:
    virtual ~ICalibrationStorage() {}
    virtual bool load(CalibrationBlob& blob) = 0;
    virtual bool save(const CalibrationBlob& blob) = 0;
    virtual const char* lastError() const { return "NONE"; }
};

class CalibrationStorage {
  public:
    static CalibrationBlob makeBlob(const ImuCalibration& imu, const MagCalibration& mag);
    static CalibrationBlob withGeneration(CalibrationBlob blob, uint32_t generation);
    static bool isValid(const CalibrationBlob& blob);
    static uint32_t checksum(const CalibrationBlob& blob);
};

class MemoryCalibrationStorage : public ICalibrationStorage {
  public:
    bool load(CalibrationBlob& blob) override;
    bool save(const CalibrationBlob& blob) override;
    void clear();

  private:
    CalibrationBlob _blob = {};
    bool _hasBlob = false;
};

class RPFlashCalibrationStorage : public ICalibrationStorage {
  public:
    bool load(CalibrationBlob& blob) override;
    bool save(const CalibrationBlob& blob) override;
    const char* lastError() const override;

  private:
    enum class Error : uint8_t {
        None = 0,
        InvalidBlob,
        FlashTimeout,
        FlashNotPermitted,
        FlashResources,
        FlashError,
        VerifyFailed
    };

    std::atomic<Error> _lastError{Error::None};
};

#endif
