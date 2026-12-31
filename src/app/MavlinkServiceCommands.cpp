#include "MavlinkServiceCommands.h"

#include <cmath>
#include <common/mavlink.h>
#include "../telemetry/AeroPicoMavlinkCommands.h"

void MavlinkServiceCommands::init(const MavlinkServiceContext& context) {
    _context = context;
}

bool MavlinkServiceCommands::safeForService() const {
    return _context.isArmed && !_context.isArmed();
}

void MavlinkServiceCommands::copyReason(char* reason, size_t reasonLen, const char* text) const {
    if (!reason || reasonLen == 0) {
        return;
    }
    reason[0] = '\0';
    if (text) {
        strncpy(reason, text, reasonLen - 1);
        reason[reasonLen - 1] = '\0';
    }
}

uint8_t MavlinkServiceCommands::enqueue(uint16_t action,
                                        float p2,
                                        float p3,
                                        float p4,
                                        char* reason,
                                        size_t reasonLen) {
    if (!_context.mailbox) {
        copyReason(reason, reasonLen, "Service mailbox unavailable");
        return MAV_RESULT_FAILED;
    }
    if (!_context.mailbox->submit({action, p2, p3, p4})) {
        copyReason(reason, reasonLen, "Service command busy");
        return MAV_RESULT_TEMPORARILY_REJECTED;
    }
    copyReason(reason, reasonLen, "Service command queued");
    return MAV_RESULT_ACCEPTED;
}

uint8_t MavlinkServiceCommands::handle(uint16_t action,
                                       float p2,
                                       float p3,
                                       float p4,
                                       char* reason,
                                       size_t reasonLen) {
    if (!_context.sensors) {
        copyReason(reason, reasonLen, "Service unavailable");
        return MAV_RESULT_FAILED;
    }

    if ((action == AEROPICO_CMD_CAL_IMU || action == AEROPICO_CMD_CAL_MAG) &&
        _context.servoTestActive && _context.servoTestActive()) {
        copyReason(reason, reasonLen, "Servo test in progress");
        return MAV_RESULT_TEMPORARILY_REJECTED;
    }
    if (action == AEROPICO_CMD_SERVO_TEST && (!_context.mailbox || _context.mailbox->busy())) {
        copyReason(reason, reasonLen, "Calibration in progress");
        return MAV_RESULT_TEMPORARILY_REJECTED;
    }
    switch (action) {
        case AEROPICO_CMD_CAL_IMU: {
            if (!safeForService()) {
                copyReason(reason, reasonLen, "IMU calibration rejected while armed");
                return MAV_RESULT_TEMPORARILY_REJECTED;
            }
            if (!_context.sensors->isImuAvailable()) {
                copyReason(reason, reasonLen, "IMU calibration failed: IMU missing");
                return MAV_RESULT_DENIED;
            }
            return enqueue(action, p2, p3, p4, reason, reasonLen);
        }

        case AEROPICO_CMD_CAL_MAG: {
            if (!safeForService()) {
                copyReason(reason, reasonLen, "Mag calibration rejected while armed");
                return MAV_RESULT_TEMPORARILY_REJECTED;
            }
            if (!_context.sensors->hasMag()) {
                copyReason(reason, reasonLen, "Mag calibration failed: mag missing");
                return MAV_RESULT_DENIED;
            }
            return enqueue(action, p2, p3, p4, reason, reasonLen);
        }

        case AEROPICO_CMD_CAL_RC: {
            if (!_context.receiver) {
                copyReason(reason, reasonLen, "RC_MAP_FAIL receiver unavailable");
                return MAV_RESULT_FAILED;
            }
            if (!_context.receiver->isValid() || _context.receiver->isFailsafe() ||
                (uint32_t)(millis() - _context.receiver->lastValidMs()) >= FAILSAFE_TIMEOUT_MS) {
                copyReason(reason, reasonLen, "RC_MAP_FAIL invalid or failsafe");
                return MAV_RESULT_DENIED;
            }

            uint8_t roll = RC_ROLL_CHANNEL;
            uint8_t pitch = RC_PITCH_CHANNEL;
            uint8_t throttle = RC_THROTTLE_CHANNEL;
            uint8_t yaw = RC_YAW_CHANNEL;
            uint8_t mode = RC_MODE_CHANNEL;
            if (_context.provideRcMapping) {
                _context.provideRcMapping(roll, pitch, throttle, yaw, mode);
            }

            const uint16_t rollUs = _context.receiver->getChannel(roll);
            const uint16_t pitchUs = _context.receiver->getChannel(pitch);
            const uint16_t throttleUs = _context.receiver->getChannel(throttle);
            const uint16_t yawUs = _context.receiver->getChannel(yaw);
            const uint16_t modeUs = _context.receiver->getChannel(mode);
            snprintf(reason,
                     reasonLen,
                     "RC_MAP_OK R=%u P=%u T=%u Y=%u M=%u",
                     rollUs, pitchUs, throttleUs, yawUs, modeUs);
            return MAV_RESULT_ACCEPTED;
        }

        case AEROPICO_CMD_SERVO_TEST: {
            if (!safeForService()) {
                copyReason(reason, reasonLen, "Servo test rejected while armed");
                return MAV_RESULT_TEMPORARILY_REJECTED;
            }
            if (!std::isfinite(p2) || !std::isfinite(p3) || !std::isfinite(p4) ||
                p2 < 0 || p2 > (float)AEROPICO_SERVO_TEST_RUDDER || p2 != truncf(p2) ||
                p3 < PWM_MIN || p3 > PWM_MAX || p3 != truncf(p3) ||
                p4 < 100 || p4 > 1500 || p4 != truncf(p4)) {
                copyReason(reason, reasonLen, "Invalid servo test or throttle channel");
                return MAV_RESULT_DENIED;
            }
            const uint8_t surface = (uint8_t)p2;
            const uint16_t pulse = (uint16_t)p3;
            const uint16_t duration = (uint16_t)p4;
            // Acknowledge only when the flight task's timed slot accepts
            // the request. The sensor mailbox is independent of PWM.
            if (!_context.requestServoTest || !_context.requestServoTest(surface, pulse, duration)) {
                copyReason(reason, reasonLen, "Servo test busy or outputs not ready");
                return MAV_RESULT_TEMPORARILY_REJECTED;
            }
            copyReason(reason, reasonLen, "SERVO_TEST_STARTED");
            return MAV_RESULT_ACCEPTED;
        }

        case AEROPICO_CMD_RC_MONITOR: {
            const bool valid = _context.receiver && _context.receiver->isValid() &&
                !_context.receiver->isFailsafe() &&
                (uint32_t)(millis() - _context.receiver->lastValidMs()) < FAILSAFE_TIMEOUT_MS;
            copyReason(reason, reasonLen, valid ? "RC_MONITOR_OK" : "RC_MONITOR_FAIL");
            return valid ? MAV_RESULT_ACCEPTED : MAV_RESULT_TEMPORARILY_REJECTED;
        }

        case AEROPICO_CMD_SENSOR_CHECK: {
            // Report a snapshot. Only SensorTask may transact on the I2C bus.
            if (!_context.sensors->isImuAvailable()) {
                copyReason(reason, reasonLen, "SENSOR_FAIL IMU");
                return MAV_RESULT_DENIED;
            }
            if (!_context.sensors->getLatest().valid) {
                copyReason(reason, reasonLen, "SENSOR_FAIL IMU stale or invalid");
                return MAV_RESULT_TEMPORARILY_REJECTED;
            }
            copyReason(reason, reasonLen, "SENSOR_CHECK_SENT");
            return MAV_RESULT_ACCEPTED;
        }

        case AEROPICO_CMD_PREFLIGHT_CHECK: {
            if (!_context.evaluatePreflight) {
                copyReason(reason, reasonLen, "Preflight unavailable");
                return MAV_RESULT_FAILED;
            }
            PreflightResult result = _context.evaluatePreflight();
            if (_context.lastPreflightResult) {
                *_context.lastPreflightResult = result;
            }
            copyReason(reason, reasonLen, result.canArm ? "PREFLIGHT_OK" : result.firstFailureReason);
            return result.canArm ? MAV_RESULT_ACCEPTED : MAV_RESULT_TEMPORARILY_REJECTED;
        }

        default:
            copyReason(reason, reasonLen, "Unknown AeroPico service command");
            return MAV_RESULT_UNSUPPORTED;
    }
}
