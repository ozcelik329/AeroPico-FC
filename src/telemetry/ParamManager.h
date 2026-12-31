#ifndef PARAM_MANAGER_H
#define PARAM_MANAGER_H

// MAVLink parametre servisi MAVLINK_PARAMS_ENABLED ile derlemeye dahil edilir.
#ifdef MAVLINK_PARAMS_ENABLED

#include <Arduino.h>
#include <common/mavlink.h>
#include "../drivers/PioUart.h"
#include "board/Config.h"
#include "../types.h"
#include "../core/control/FixedWingMixer.h"
#include "../storage/ParamStorage.h"

// Desteklenen parametreler
#define PARAM_PERSISTED_COUNT 55
#define PARAM_COUNT 56

enum ParamIndex : uint8_t {
    PARAM_IDX_ANGLE_P = 0,
    PARAM_IDX_ANGLE_I,
    PARAM_IDX_ANGLE_D,
    PARAM_IDX_RATE_P,
    PARAM_IDX_RATE_I,
    PARAM_IDX_RATE_D,
    PARAM_IDX_MIX_ROLL,
    PARAM_IDX_MIX_PITCH,
    PARAM_IDX_MIX_YAW,
    PARAM_IDX_TRIM_AIL,
    PARAM_IDX_TRIM_ELE,
    PARAM_IDX_TRIM_RUD,
    PARAM_IDX_TRIM_THR,
    PARAM_IDX_REV_AIL,
    PARAM_IDX_REV_ELE,
    PARAM_IDX_REV_RUD,
    PARAM_IDX_SERVO_MIN,
    PARAM_IDX_SERVO_MAX,
    PARAM_IDX_FS_TIMEOUT,
    PARAM_IDX_RC_ROLL_CH,
    PARAM_IDX_RC_PITCH_CH,
    PARAM_IDX_RC_THR_CH,
    PARAM_IDX_RC_YAW_CH,
    PARAM_IDX_MAV_ATT_HZ,
    PARAM_IDX_MAV_RC_HZ,
    PARAM_IDX_MAV_SYS_HZ,
    PARAM_IDX_BB_LOG_HZ,
    PARAM_IDX_PREF_Q_MIN,
    PARAM_IDX_RC_MODE_CH,
    PARAM_IDX_BATT_CELLS,
    PARAM_IDX_BATT_NOM_V,
    PARAM_IDX_BATT_CAP_MAH,
    PARAM_IDX_BATT_C_RATE,
    PARAM_IDX_BATT_LOW_V,
    PARAM_IDX_BATT_BRN_V,
    PARAM_IDX_PIN_AIL,
    PARAM_IDX_PIN_ELE,
    PARAM_IDX_PIN_RUD,
    PARAM_IDX_PIN_THR,
    PARAM_IDX_PIN_BATT_ADC,
    PARAM_IDX_PIN_I2C_SDA,
    PARAM_IDX_PIN_I2C_SCL,
    PARAM_IDX_PIN_BUZZER,
    PARAM_IDX_EN_BARO,
    PARAM_IDX_EN_MAG,
    PARAM_IDX_EN_GPS,
    PARAM_IDX_EN_BATT,
    PARAM_IDX_EN_RC,
    PARAM_IDX_TYPE_IMU,
    PARAM_IDX_TYPE_BARO,
    PARAM_IDX_TYPE_MAG,
    PARAM_IDX_TYPE_GPS,
    PARAM_IDX_TYPE_RC,
    PARAM_IDX_TYPE_BATT,
    PARAM_IDX_DEF_MODE,
    PARAM_IDX_SAVE
};

static_assert(PARAM_IDX_SAVE == PARAM_PERSISTED_COUNT && PARAM_COUNT == PARAM_IDX_SAVE + 1,
              "The save command must come after all persistent parameters");

struct Param {
    char     name[17];   // MAVLink param_id max 16 karakter
    float    value;
    float    minVal;
    float    maxVal;
};

class ParamManager {
  public:
    using PidGainsApplyHandler = void (*)(float angleP, float angleI, float angleD,
                                          float rateP, float rateI, float rateD);
    using MixerSettingsApplyHandler = void (*)(const MixerSettings& settings);
    using FailsafeTimeoutApplyHandler = void (*)(uint32_t timeoutMs);
    using RcMappingApplyHandler = void (*)(uint8_t roll, uint8_t pitch, uint8_t throttle, uint8_t yaw, uint8_t mode);
    using MavlinkRatesApplyHandler = void (*)(uint8_t attitudeHz, uint8_t rcHz, uint8_t sysStatusHz);
    using BlackboxRateApplyHandler = void (*)(uint8_t logHz);
    using PreflightQualityApplyHandler = void (*)(uint8_t minQuality);
    using BatteryProfileApplyHandler = void (*)(uint8_t cells,
                                                float nominalVoltage,
                                                uint16_t capacityMah,
                                                uint8_t cRating,
                                                float lowVoltage,
                                                float brownoutVoltage,
                                                float maxVoltage);
    using ModuleSetupApplyHandler = void (*)();
    using ArmStateProvider = bool (*)();

    void init();
    void setPidGainsApplyHandler(PidGainsApplyHandler handler);
    void setMixerSettingsApplyHandler(MixerSettingsApplyHandler handler);
    void setFailsafeTimeoutApplyHandler(FailsafeTimeoutApplyHandler handler);
    void setRcMappingApplyHandler(RcMappingApplyHandler handler);
    void setMavlinkRatesApplyHandler(MavlinkRatesApplyHandler handler);
    void setBlackboxRateApplyHandler(BlackboxRateApplyHandler handler);
    void setPreflightQualityApplyHandler(PreflightQualityApplyHandler handler);
    void setBatteryProfileApplyHandler(BatteryProfileApplyHandler handler);
    void setModuleSetupApplyHandler(ModuleSetupApplyHandler handler);
    void setArmStateProvider(ArmStateProvider provider);
    void setServiceBusyProvider(bool (*provider)()) { _serviceBusy = provider; }
    void setStorage(IParamStorage* storage);
    bool loadPersistent();
    bool savePersistent();
    bool setParamByName(const char* name, float value);
    bool rcMappingValid() const;
    bool outputsConfigured() const {
        return _params[PARAM_IDX_SERVO_MIN].value < PWM_NEUTRAL &&
               _params[PARAM_IDX_SERVO_MAX].value > PWM_NEUTRAL;
    }
    bool bootValuesValid() const { return _bootValuesValid; }
    bool isDirty() const { return _dirty; }
    const char* getLastError() const { return _lastError; }

    // Gelen MAVLink mesajını işle
    void handleMessage(const mavlink_message_t& msg);

    // Tüm parametreleri GCS'e gönder
    void sendAll();
    void processSendQueue(uint32_t nowMs);
    bool isSendActive() const { return _sendActive; }
    uint8_t pendingSendCount() const {
        return _sendActive ? (uint8_t)(PARAM_COUNT - _sendIndex) : 0;
    }

    // Tek parametre gönder
    bool sendParam(uint8_t index);

    // Değerleri config'e yaz
    float getAngleP() const { return _params[PARAM_IDX_ANGLE_P].value; }
    float getAngleI() const { return _params[PARAM_IDX_ANGLE_I].value; }
    float getAngleD() const { return _params[PARAM_IDX_ANGLE_D].value; }
    float getRateP()  const { return _params[PARAM_IDX_RATE_P].value; }
    float getRateI()  const { return _params[PARAM_IDX_RATE_I].value; }
    float getRateD()  const { return _params[PARAM_IDX_RATE_D].value; }
    MixerSettings getMixerSettings() const;
    uint32_t getFailsafeTimeoutMs() const { return (uint32_t)_params[PARAM_IDX_FS_TIMEOUT].value; }
    uint8_t getRcRollChannel() const { return (uint8_t)_params[PARAM_IDX_RC_ROLL_CH].value; }
    uint8_t getRcPitchChannel() const { return (uint8_t)_params[PARAM_IDX_RC_PITCH_CH].value; }
    uint8_t getRcThrottleChannel() const { return (uint8_t)_params[PARAM_IDX_RC_THR_CH].value; }
    uint8_t getRcYawChannel() const { return (uint8_t)_params[PARAM_IDX_RC_YAW_CH].value; }
    uint8_t getRcModeChannel() const { return (uint8_t)_params[PARAM_IDX_RC_MODE_CH].value; }
    uint8_t getMavlinkAttitudeHz() const { return (uint8_t)_params[PARAM_IDX_MAV_ATT_HZ].value; }
    uint8_t getMavlinkRcHz() const { return (uint8_t)_params[PARAM_IDX_MAV_RC_HZ].value; }
    uint8_t getMavlinkSysStatusHz() const { return (uint8_t)_params[PARAM_IDX_MAV_SYS_HZ].value; }
    uint8_t getBlackboxLogHz() const { return (uint8_t)_params[PARAM_IDX_BB_LOG_HZ].value; }
    uint8_t getPreflightMinQuality() const { return (uint8_t)_params[PARAM_IDX_PREF_Q_MIN].value; }
    uint8_t getBatteryCellCount() const { return (uint8_t)_params[PARAM_IDX_BATT_CELLS].value; }
    float getBatteryNominalVoltage() const { return _params[PARAM_IDX_BATT_NOM_V].value; }
    uint16_t getBatteryCapacityMah() const { return (uint16_t)_params[PARAM_IDX_BATT_CAP_MAH].value; }
    uint8_t getBatteryCRating() const { return (uint8_t)_params[PARAM_IDX_BATT_C_RATE].value; }
    float getBatteryLowVoltage() const { return _params[PARAM_IDX_BATT_LOW_V].value; }
    float getBatteryBrownoutVoltage() const { return _params[PARAM_IDX_BATT_BRN_V].value; }
    float getBatteryMaxVoltage() const { return getBatteryCellCount() * 4.27f; }
    uint8_t getPinAileron() const { return (uint8_t)_params[PARAM_IDX_PIN_AIL].value; }
    uint8_t getPinElevator() const { return (uint8_t)_params[PARAM_IDX_PIN_ELE].value; }
    uint8_t getPinRudder() const { return (uint8_t)_params[PARAM_IDX_PIN_RUD].value; }
    uint8_t getPinThrottle() const { return (uint8_t)_params[PARAM_IDX_PIN_THR].value; }
    uint8_t getPinBatteryAdc() const { return (uint8_t)_params[PARAM_IDX_PIN_BATT_ADC].value; }
    uint8_t getPinI2cSda() const { return (uint8_t)_params[PARAM_IDX_PIN_I2C_SDA].value; }
    uint8_t getPinI2cScl() const { return (uint8_t)_params[PARAM_IDX_PIN_I2C_SCL].value; }
    uint8_t getPinBuzzer() const { return (uint8_t)_params[PARAM_IDX_PIN_BUZZER].value; }
    bool isBaroEnabled() const { return _params[PARAM_IDX_EN_BARO].value >= 0.5f; }
    bool isMagEnabled() const { return _params[PARAM_IDX_EN_MAG].value >= 0.5f; }
    bool isGpsEnabled() const { return _params[PARAM_IDX_EN_GPS].value >= 0.5f; }
    bool isBatteryEnabled() const { return _params[PARAM_IDX_EN_BATT].value >= 0.5f; }
    bool isRcEnabled() const { return _params[PARAM_IDX_EN_RC].value >= 0.5f; }
    uint8_t getImuType() const { return (uint8_t)_params[PARAM_IDX_TYPE_IMU].value; }
    uint8_t getBaroType() const { return (uint8_t)_params[PARAM_IDX_TYPE_BARO].value; }
    uint8_t getMagType() const { return (uint8_t)_params[PARAM_IDX_TYPE_MAG].value; }
    uint8_t getGpsType() const { return (uint8_t)_params[PARAM_IDX_TYPE_GPS].value; }
    uint8_t getRcType() const { return (uint8_t)_params[PARAM_IDX_TYPE_RC].value; }
    uint8_t getBatteryType() const { return (uint8_t)_params[PARAM_IDX_TYPE_BATT].value; }
    ControlMode getDefaultControlMode() const {
        return _params[PARAM_IDX_DEF_MODE].value >= 0.5f
            ? ControlMode::Stabilize
            : ControlMode::Manual;
    }

  private:
    Param _params[PARAM_COUNT] = {
        {"ANGLE_P", ANGLE_P_GAIN, 0.0f, 10.0f},
        {"ANGLE_I", ANGLE_I_GAIN, 0.0f,  1.0f},
        {"ANGLE_D", ANGLE_D_GAIN, 0.0f,  1.0f},
        {"RATE_P",  RATE_P_GAIN,  0.0f, 10.0f},
        {"RATE_I",  RATE_I_GAIN,  0.0f,  1.0f},
        {"RATE_D",  RATE_D_GAIN,  0.0f,  1.0f},
        {"MIX_ROLL", 1.0f, 0.0f, 2.0f},
        {"MIX_PITCH", 1.0f, 0.0f, 2.0f},
        {"MIX_YAW", 0.8f, 0.0f, 2.0f},
        {"TRIM_AIL", 0.0f, -300.0f, 300.0f},
        {"TRIM_ELE", 0.0f, -300.0f, 300.0f},
        {"TRIM_RUD", 0.0f, -300.0f, 300.0f},
        {"TRIM_THR", 0.0f, -300.0f, 300.0f},
        {"REV_AIL", 0.0f, 0.0f, 1.0f},
        {"REV_ELE", 0.0f, 0.0f, 1.0f},
        {"REV_RUD", 0.0f, 0.0f, 1.0f},
        {"SERVO_MIN", PWM_MIN, PWM_MIN, PWM_NEUTRAL},
        {"SERVO_MAX", PWM_MAX, PWM_NEUTRAL, PWM_MAX},
        {"FS_TIMEOUT", FAILSAFE_TIMEOUT_MS, 50.0f, 5000.0f},
        {"RC_ROLL_CH", RC_ROLL_CHANNEL, 0.0f, 7.0f},
        {"RC_PITCH_CH", RC_PITCH_CHANNEL, 0.0f, 7.0f},
        {"RC_THR_CH", RC_THROTTLE_CHANNEL, 0.0f, 7.0f},
        {"RC_YAW_CH", RC_YAW_CHANNEL, 0.0f, 7.0f},
        {"MAV_ATT_HZ", 10.0f, 1.0f, 50.0f},
        {"MAV_RC_HZ", 5.0f, 1.0f, 25.0f},
        {"MAV_SYS_HZ", 2.0f, 1.0f, 10.0f},
        {"BB_LOG_HZ", 5.0f, 1.0f, 50.0f},
        {"PREF_Q_MIN", 60.0f, 1.0f, 100.0f},
        {"RC_MODE_CH", RC_MODE_CHANNEL, 0.0f, 7.0f},
        {"BATT_CELLS", BATTERY_CELL_COUNT, 1.0f, 6.0f},
        {"BATT_NOM_V", BATTERY_NOMINAL_VOLTAGE, 3.0f, 26.0f},
        {"BATT_CAP_MAH", BATTERY_CAPACITY_MAH, 100.0f, 30000.0f},
        {"BATT_C_RATE", BATTERY_C_RATING, 1.0f, 200.0f},
        {"BATT_LOW_V", BATTERY_MIN_VOLTAGE, 3.0f, 26.0f},
        {"BATT_BRN_V", BATTERY_BROWNOUT_VOLTAGE, 3.0f, 26.0f},
        {"PIN_AIL", PIN_AILERON, 0.0f, 28.0f},
        {"PIN_ELE", PIN_ELEVATOR, 0.0f, 28.0f},
        {"PIN_RUD", PIN_RUDDER, 0.0f, 28.0f},
        {"PIN_THR", PIN_THROTTLE, 0.0f, 28.0f},
        {"PIN_BATT_ADC", PIN_BATTERY_ADC, 26.0f, 28.0f},
        {"PIN_I2C_SDA", PIN_SDA, 0.0f, 28.0f},
        {"PIN_I2C_SCL", PIN_SCL, 0.0f, 28.0f},
        {"PIN_BUZZER", PIN_BUZZER, 0.0f, 28.0f},
        {"EN_BARO", 1.0f, 0.0f, 1.0f},
        {"EN_MAG", 1.0f, 0.0f, 1.0f},
        {"EN_GPS", GPS_MODULE_ENABLED ? 1.0f : 0.0f, 0.0f, 1.0f},
        {"EN_BATT", 0.0f, 0.0f, 1.0f},
        {"EN_RC", 1.0f, 0.0f, 1.0f},
        {"TYPE_IMU", 1.0f, 0.0f, 1.0f},
        {"TYPE_BARO", 1.0f, 0.0f, 1.0f},
        {"TYPE_MAG", 0.0f, 0.0f, 2.0f},
        {"TYPE_GPS", 1.0f, 0.0f, 1.0f},
        {"TYPE_RC", 1.0f, 0.0f, 1.0f},
        {"TYPE_BATT", 0.0f, 0.0f, 1.0f},
        {"DEF_MODE", DEFAULT_CONTROL_MODE, 0.0f, 1.0f},
        {"PARAM_SAVE", 0.0f, 0.0f, 1.0f},
    };
    PidGainsApplyHandler _pidGainsApplyHandler = nullptr;
    MixerSettingsApplyHandler _mixerSettingsApplyHandler = nullptr;
    FailsafeTimeoutApplyHandler _failsafeTimeoutApplyHandler = nullptr;
    RcMappingApplyHandler _rcMappingApplyHandler = nullptr;
    MavlinkRatesApplyHandler _mavlinkRatesApplyHandler = nullptr;
    BlackboxRateApplyHandler _blackboxRateApplyHandler = nullptr;
    PreflightQualityApplyHandler _preflightQualityApplyHandler = nullptr;
    BatteryProfileApplyHandler _batteryProfileApplyHandler = nullptr;
    ModuleSetupApplyHandler _moduleSetupApplyHandler = nullptr;
    ArmStateProvider _armStateProvider = nullptr;
    bool (*_serviceBusy)() = nullptr;
    IParamStorage* _storage = nullptr;
    bool _bootValuesValid = true;
    bool _dirty = false;
    const char* _lastError = "";
    uint8_t _sendIndex = 0;
    uint32_t _nextSendMs = 0;
    bool _sendActive = false;
    uint32_t _sendSession = 0;

    bool _isPidParam(uint8_t index) const;
    bool _isMixerParam(uint8_t index) const;
    bool _isRcMappingParam(uint8_t index) const;
    bool _isMavlinkRateParam(uint8_t index) const;
    bool _isBatteryParam(uint8_t index) const;
    bool _isModuleSetupParam(uint8_t index) const;
    void _applyParam(uint8_t index);
    void _handleParamRequestList(const mavlink_message_t& msg);
    void _handleParamSet(const mavlink_message_t& msg);
    int _findParamIndex(const char* name) const;
};

extern ParamManager paramManager;

#endif  // MAVLINK_PARAMS_ENABLED
#endif  // PARAM_MANAGER_H
