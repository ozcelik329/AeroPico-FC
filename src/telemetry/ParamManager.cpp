#include "ParamManager.h"
#include <cmath>
#include "../core/safety/ModuleSetupRuntime.h"
#include "MavlinkHandler.h"
#include "MavlinkTransport.h"
#include "../utils/UsbCdcTx.h"

#ifdef MAVLINK_PARAMS_ENABLED

ParamManager paramManager;

namespace {
bool validValue(uint8_t index, float value, const Param& p) {
    if (!std::isfinite(value)) return false;
    // Do not round or clamp IDs to a different physical pin or channel.
    const bool discrete = (index >= PARAM_IDX_PIN_AIL && index <= PARAM_IDX_DEF_MODE) ||
        (index >= PARAM_IDX_RC_ROLL_CH && index <= PARAM_IDX_RC_YAW_CH) ||
        index == PARAM_IDX_RC_MODE_CH;
    return !discrete || (value >= p.minVal && value <= p.maxVal && std::trunc(value) == value);
}

void sendParamStatus(bool ok, const char* text) {
    mavlink_message_t msg = {};
    char line[50] = {};
    snprintf(line, sizeof(line), "%s", text);
    mavlink_msg_statustext_pack(MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
                               ok ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING, line, 0, 0);
    mavlinkTransport.writeMessage(msg);
}
}

void ParamManager::init() {
    loadPersistent();
    UsbCdcTx::enqueueLine("[PARAMS] Parametre yoneticisi baslatildi.");
    UsbCdcTx::enqueueFormat("[PARAMS] %d parametre yuklu.\n", PARAM_COUNT);
}

void ParamManager::setPidGainsApplyHandler(PidGainsApplyHandler handler) {
    _pidGainsApplyHandler = handler;
}

void ParamManager::setMixerSettingsApplyHandler(MixerSettingsApplyHandler handler) {
    _mixerSettingsApplyHandler = handler;
}

void ParamManager::setFailsafeTimeoutApplyHandler(FailsafeTimeoutApplyHandler handler) {
    _failsafeTimeoutApplyHandler = handler;
}

void ParamManager::setRcMappingApplyHandler(RcMappingApplyHandler handler) {
    _rcMappingApplyHandler = handler;
}

void ParamManager::setMavlinkRatesApplyHandler(MavlinkRatesApplyHandler handler) {
    _mavlinkRatesApplyHandler = handler;
}

void ParamManager::setBlackboxRateApplyHandler(BlackboxRateApplyHandler handler) {
    _blackboxRateApplyHandler = handler;
}

void ParamManager::setPreflightQualityApplyHandler(PreflightQualityApplyHandler handler) {
    _preflightQualityApplyHandler = handler;
}

void ParamManager::setBatteryProfileApplyHandler(BatteryProfileApplyHandler handler) {
    _batteryProfileApplyHandler = handler;
}

void ParamManager::setModuleSetupApplyHandler(ModuleSetupApplyHandler handler) {
    _moduleSetupApplyHandler = handler;
}

void ParamManager::setArmStateProvider(ArmStateProvider provider) {
    _armStateProvider = provider;
}

void ParamManager::setStorage(IParamStorage* storage) {
    _storage = storage;
}

bool ParamManager::_isPidParam(uint8_t index) const {
    return index <= PARAM_IDX_RATE_D;
}

bool ParamManager::_isMixerParam(uint8_t index) const {
    return index >= PARAM_IDX_MIX_ROLL && index <= PARAM_IDX_SERVO_MAX;
}

bool ParamManager::_isRcMappingParam(uint8_t index) const {
    return (index >= PARAM_IDX_RC_ROLL_CH && index <= PARAM_IDX_RC_YAW_CH) ||
           index == PARAM_IDX_RC_MODE_CH;
}

bool ParamManager::_isMavlinkRateParam(uint8_t index) const {
    return index >= PARAM_IDX_MAV_ATT_HZ && index <= PARAM_IDX_MAV_SYS_HZ;
}

bool ParamManager::_isBatteryParam(uint8_t index) const {
    return index >= PARAM_IDX_BATT_CELLS && index <= PARAM_IDX_BATT_BRN_V;
}

bool ParamManager::_isModuleSetupParam(uint8_t index) const {
    return (index >= PARAM_IDX_PIN_AIL && index <= PARAM_IDX_TYPE_BATT) ||
           index == PARAM_IDX_DEF_MODE;
}

int ParamManager::_findParamIndex(const char* name) const {
    for (uint8_t i = 0; i < PARAM_COUNT; i++) {
        if (strncmp(_params[i].name, name, 16) == 0) {
            return i;
        }
    }
    return -1;
}

void ParamManager::_applyParam(uint8_t index) {
    if (_isPidParam(index) && _pidGainsApplyHandler) {
        _pidGainsApplyHandler(
            getAngleP(), getAngleI(), getAngleD(),
            getRateP(), getRateI(), getRateD()
        );
    }
    if (_isMixerParam(index) && _mixerSettingsApplyHandler) {
        _mixerSettingsApplyHandler(getMixerSettings());
    }
    if (index == PARAM_IDX_FS_TIMEOUT && _failsafeTimeoutApplyHandler) {
        _failsafeTimeoutApplyHandler(getFailsafeTimeoutMs());
    }
    if (_isRcMappingParam(index) && _rcMappingApplyHandler) {
        _rcMappingApplyHandler(
            getRcRollChannel(),
            getRcPitchChannel(),
            getRcThrottleChannel(),
            getRcYawChannel(),
            getRcModeChannel()
        );
    }
    if (_isMavlinkRateParam(index) && _mavlinkRatesApplyHandler) {
        _mavlinkRatesApplyHandler(
            getMavlinkAttitudeHz(),
            getMavlinkRcHz(),
            getMavlinkSysStatusHz()
        );
    }
    if (index == PARAM_IDX_BB_LOG_HZ && _blackboxRateApplyHandler) {
        _blackboxRateApplyHandler(getBlackboxLogHz());
    }
    if (index == PARAM_IDX_PREF_Q_MIN && _preflightQualityApplyHandler) {
        _preflightQualityApplyHandler(getPreflightMinQuality());
    }
    if (_isBatteryParam(index) && _batteryProfileApplyHandler) {
        _batteryProfileApplyHandler(
            getBatteryCellCount(),
            getBatteryNominalVoltage(),
            getBatteryCapacityMah(),
            getBatteryCRating(),
            getBatteryLowVoltage(),
            getBatteryBrownoutVoltage(),
            getBatteryMaxVoltage()
        );
    }
    if (_isModuleSetupParam(index) && _moduleSetupApplyHandler) {
        _moduleSetupApplyHandler();
    }
}

bool ParamManager::loadPersistent() {
    if (!_storage) return false;

    ParamStorageBlob blob = {};
    if (!_storage->load(blob) || !ParamStorage::hasValidEnvelope(blob)) {
        return false;
    }
    if (blob.count == 0 || blob.count > PARAM_PERSISTED_COUNT) {
        _bootValuesValid = false;
        _lastError = "Invalid stored parameter count";
        return false;
    }
    // Validate the whole record before applying a single callback.
    for (uint8_t i = 0; i < blob.count; ++i) {
        if (!validValue(i, blob.values[i], _params[i])) {
            _bootValuesValid = false;
            _lastError = "Invalid stored parameter value";
            return false;
        }
    }

    for (uint8_t i = 0; i < blob.count; i++) {
        _params[i].value = constrain(blob.values[i], _params[i].minVal, _params[i].maxVal);
        _applyParam(i);
    }
    _dirty = blob.count != PARAM_PERSISTED_COUNT;
    _params[PARAM_IDX_SAVE].value = 0.0f;
    UsbCdcTx::enqueueLine("[PARAMS] Kalici parametreler yuklendi.");
    return true;
}

bool ParamManager::rcMappingValid() const {
    const uint8_t channels[] = {getRcRollChannel(), getRcPitchChannel(),
        getRcThrottleChannel(), getRcYawChannel(), getRcModeChannel()};
    uint16_t occupied = 0;
    for (uint8_t channel : channels) {
        if (occupied & (1u << channel)) {
            return false;
        }
        occupied |= 1u << channel;
    }
    return true;
}

bool ParamManager::savePersistent() {
    _lastError = "";
    if (!_storage) {
        _lastError = "Parameter storage unavailable";
        return false;
    }
    if (_serviceBusy && _serviceBusy()) {
        _lastError = "Parameter write blocked during boot or service";
        return false;
    }
    if (_armStateProvider && _armStateProvider()) {
        _lastError = "Parameter save rejected while armed";
        return false;
    }

    const ServoPinConfig pins = {getPinAileron(), getPinElevator(), getPinRudder(), getPinThrottle()};
    const uint8_t sda = getPinI2cSda(), scl = getPinI2cScl(), buzzer = getPinBuzzer();
    if (!BoardPins::gpsRouteValid(isGpsEnabled(), pins, sda, scl, buzzer) ||
        !ModuleSetupRuntime::validateI2cPinSetup(sda, scl) ||
        !ModuleSetupRuntime::validateBuzzerPinSetup(buzzer) ||
        buzzer == sda || buzzer == scl ||
        !ModuleSetupRuntime::validateServoPinSetup(pins, sda, scl, buzzer)) {
        _lastError = "Pin map invalid or conflicting";
        return false;
    }
    if (!rcMappingValid() || !outputsConfigured()) {
        _lastError = !rcMappingValid() ? "Duplicate RC channel" : "Invalid servo limits";
        return false;
    }

    float values[PARAM_PERSISTED_COUNT];
    for (uint8_t i = 0; i < PARAM_PERSISTED_COUNT; i++) {
        values[i] = _params[i].value;
    }

    ParamStorageBlob blob = ParamStorage::makeBlob(values, PARAM_PERSISTED_COUNT);
    if (!_storage->save(blob)) {
        _lastError = "Parameter flash write failed";
        return false;
    }

    ParamStorageBlob confirmed{};
    if (!_storage->load(confirmed) || !ParamStorage::isValid(confirmed, PARAM_PERSISTED_COUNT) ||
        memcmp(confirmed.values, values, sizeof(values)) != 0) {
        _lastError = "Parameter flash readback failed";
        return false;
    }
    _dirty = false;
    _params[PARAM_IDX_SAVE].value = 0.0f;
    UsbCdcTx::enqueueLine("[PARAMS] Parametreler flash'a kaydedildi.");
    return true;
}

bool ParamManager::setParamByName(const char* name, float value) {
    int index = name ? _findParamIndex(name) : -1;
    if (index < 0 || !validValue((uint8_t)index, value, _params[index])) {
        _lastError = "Invalid parameter or value";
        return false;
    }

    if (index == PARAM_IDX_SAVE) {
        _params[PARAM_IDX_SAVE].value = 0.0f;
        if (value == 0.0f) return true;
        if (value == 1.0f) return savePersistent();
        _lastError = "Invalid parameter save command";
        return false;
    }

    if (_serviceBusy && _serviceBusy()) {
        _lastError = "Parameter write blocked during boot or service";
        return false;
    }
    if (_armStateProvider && _armStateProvider()) {
        _lastError = "Parameter change rejected while armed";
        return false;
    }

    _lastError = "";
    _params[index].value = constrain(value, _params[index].minVal, _params[index].maxVal);
    _dirty = index < PARAM_PERSISTED_COUNT;
    _applyParam((uint8_t)index);
    return true;
}

MixerSettings ParamManager::getMixerSettings() const {
    MixerSettings settings;
    settings.rollGain = _params[PARAM_IDX_MIX_ROLL].value;
    settings.pitchGain = _params[PARAM_IDX_MIX_PITCH].value;
    settings.yawGain = _params[PARAM_IDX_MIX_YAW].value;
    settings.aileronTrim = (int)_params[PARAM_IDX_TRIM_AIL].value;
    settings.elevatorTrim = (int)_params[PARAM_IDX_TRIM_ELE].value;
    settings.rudderTrim = (int)_params[PARAM_IDX_TRIM_RUD].value;
    settings.throttleTrim = (int)_params[PARAM_IDX_TRIM_THR].value;
    settings.reverseAileron = _params[PARAM_IDX_REV_AIL].value >= 0.5f;
    settings.reverseElevator = _params[PARAM_IDX_REV_ELE].value >= 0.5f;
    settings.reverseRudder = _params[PARAM_IDX_REV_RUD].value >= 0.5f;
    settings.servoMin = (int)_params[PARAM_IDX_SERVO_MIN].value;
    settings.servoMax = (int)_params[PARAM_IDX_SERVO_MAX].value;
    return settings;
}

void ParamManager::handleMessage(const mavlink_message_t& msg) {
    switch (msg.msgid) {
        case MAVLINK_MSG_ID_PARAM_REQUEST_LIST:
            _handleParamRequestList(msg);
            break;
        case MAVLINK_MSG_ID_PARAM_SET:
            _handleParamSet(msg);
            break;
        default:
            break;
    }
}

void ParamManager::sendAll() {
    _sendIndex = 0;
    _nextSendMs = 0;
    _sendSession = UsbCdcTx::session();
    _sendActive = true;
}

void ParamManager::processSendQueue(uint32_t nowMs) {
    if (!_sendActive || (_sendIndex > 0 && (int32_t)(nowMs - _nextSendMs) < 0)) {
        return;
    }

    // Never skip an index on backpressure. A disconnected USB session
    // must request a fresh list rather than inherit a previous transfer.
#if MAVLINK_USB_ENABLED && !MAVLINK_TELEMETRY_RX_ENABLED
    if (!UsbCdcTx::connected() || _sendSession != UsbCdcTx::session()) {
        _sendActive = false;
        return;
    }
    // Bulk replies wait for writable CDC space. Queueing them through a
    // short stall can push the next live ARM heartbeat behind stale traffic.
    if (UsbCdcTx::congested() || !UsbCdcTx::writableNow()) return;
#endif
    if (!sendParam(_sendIndex)) return;
    ++_sendIndex;
    if (_sendIndex >= PARAM_COUNT) {
        _sendActive = false;
        return;
    }
    constexpr uint32_t PARAM_SEND_INTERVAL_MS = 20;
    _nextSendMs = nowMs + PARAM_SEND_INTERVAL_MS;
}

bool ParamManager::sendParam(uint8_t index) {
    if (index >= PARAM_COUNT) return false;

    mavlink_message_t msg;

    mavlink_msg_param_value_pack(
        MAV_SYSTEM_ID, MAV_COMPONENT_ID, &msg,
        _params[index].name,
        _params[index].value,
        MAV_PARAM_TYPE_REAL32,
        PARAM_COUNT,
        index
    );

    return mavlinkTransport.writeMessage(msg);
}

void ParamManager::_handleParamRequestList(const mavlink_message_t& msg) {
    mavlink_param_request_list_t request;
    mavlink_msg_param_request_list_decode(&msg, &request);
    if (request.target_system != 0 && request.target_system != MAV_SYSTEM_ID) return;
    if (request.target_component != 0 && request.target_component != MAV_COMPONENT_ID) return;
    // A busy host retrying the same list must not starve the tail indices.
    if (_sendActive && _sendSession == UsbCdcTx::session()) return;
    sendAll();
}

void ParamManager::_handleParamSet(const mavlink_message_t& msg) {
    mavlink_param_set_t set;
    mavlink_msg_param_set_decode(&msg, &set);
    if (set.target_system != 0 && set.target_system != MAV_SYSTEM_ID) return;
    if (set.target_component != 0 && set.target_component != MAV_COMPONENT_ID) return;

    if (set.param_type != MAV_PARAM_TYPE_REAL32) {
        sendParamStatus(false, "Invalid parameter type (REAL32 required)");
        return;
    }
    int index = _findParamIndex(set.param_id);
    if (index >= 0) {
        if (!setParamByName(_params[index].name, set.param_value)) {
            sendParamStatus(false, _lastError);
            // A PARAM_SAVE=0 echo on failure is indistinguishable from success.
            if (index != PARAM_IDX_SAVE) sendParam(index);
            return;
        }
        if (index == PARAM_IDX_SAVE && set.param_value >= 0.5f) {
            sendParamStatus(true, "PARAM_SAVE_OK");
        }
        // Avoid printf-float in the embedded C library. Parameters are finite
        // and bounded to +/-30000, so the four-decimal magnitude fits in 32 bits.
        const float value = _params[index].value;
        const unsigned long scaled = std::lround(std::fabs(value) * 10000.0f);
        UsbCdcTx::enqueueFormat("[PARAMS] %s = %s%lu.%04lu\n", _params[index].name,
                                value < 0 ? "-" : "", scaled / 10000UL, scaled % 10000UL);
        sendParam(index);
        return;
    }

    sendParamStatus(false, "Invalid parameter name");
}

#endif  // MAVLINK_PARAMS_ENABLED
