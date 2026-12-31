#include "ServiceCommandProcessor.h"

#include <common/mavlink.h>
#include "../telemetry/AeroPicoMavlinkCommands.h"

void ServiceCommandProcessor::init(const ServiceCommandProcessorContext& context) {
    _context = context;
}

void ServiceCommandProcessor::complete(uint16_t action, uint8_t result, const char* reason) {
    if (_context.mailbox) {
        _context.mailbox->complete(action, result, reason, result == MAV_RESULT_IN_PROGRESS);
    }
}

void ServiceCommandProcessor::pollAsyncCompletions() {
    if (!_context.sensors || !_context.calibrationStorage) {
        return;
    }
    if (_magActive && !_context.sensors->hasMag()) {
        _magActive = false;
        complete(AEROPICO_CMD_CAL_MAG, MAV_RESULT_FAILED, "MAG_CAL_FAILED sensor lost");
        return;
    }
    ImuCalibration imu = {};
    bool success = false;
    if (!_context.sensors->takeImuCalibrationResult(imu, success)) {
        return;
    }
    if (!success) {
        complete(AEROPICO_CMD_CAL_IMU, MAV_RESULT_FAILED, "IMU calibration failed");
        return;
    }
    if (rejectIfArmed(AEROPICO_CMD_CAL_IMU, "IMU calibration save blocked while armed")) return;
    CalibrationBlob blob = CalibrationStorage::makeBlob(imu, _context.sensors->getMagCalibration());
    if (!_context.calibrationStorage->save(blob)) {
        char reason[64];
        snprintf(reason, sizeof(reason), "IMU calibration save failed: %s",
                 _context.calibrationStorage->lastError());
        complete(AEROPICO_CMD_CAL_IMU, MAV_RESULT_FAILED, reason);
        return;
    }
    complete(AEROPICO_CMD_CAL_IMU, MAV_RESULT_ACCEPTED, "IMU calibration saved");
}

bool ServiceCommandProcessor::rejectIfArmed(uint16_t action, const char* reason) {
    if (!_context.isArmed || _context.isArmed()) {
        complete(action, MAV_RESULT_TEMPORARILY_REJECTED, reason);
        return true;
    }
    return false;
}

void ServiceCommandProcessor::processRequest(const ServiceCommandRequest& request) {
    if (!_context.sensors || !_context.calibrationStorage) {
        complete(request.action, MAV_RESULT_FAILED, "Sensor service unavailable");
        return;
    }

    switch (request.action) {
        case AEROPICO_CMD_CAL_IMU:
            if (rejectIfArmed(request.action, "IMU calibration rejected while armed")) {
                break;
            }
            if (!_context.sensors->beginImuCalibration()) {
                complete(request.action, MAV_RESULT_TEMPORARILY_REJECTED,
                         _context.sensors->isImuCalibrationActive()
                             ? "IMU calibration already running"
                             : "IMU calibration cannot start");
            } else {
                complete(request.action, MAV_RESULT_IN_PROGRESS, "IMU calibration started");
            }
            break;

        case AEROPICO_CMD_CAL_MAG:
            if (rejectIfArmed(request.action, "Mag calibration rejected while armed")) {
                break;
            }
            if (!_context.sensors->hasMag()) {
                _magActive = false;
                complete(request.action, MAV_RESULT_DENIED, "Mag calibration failed: mag missing");
                break;
            }
            if (!_magActive) {
                _context.sensors->beginMagCalibration();
                _magActive = true;
                complete(request.action, MAV_RESULT_IN_PROGRESS,
                         "MAG_CAL_STARTED rotate aircraft, press again to save");
                break;
            }
            {
                MagCalibration mag = _context.sensors->finishMagCalibration();
                _magActive = false;
                if (!mag.valid) {
                    complete(request.action, MAV_RESULT_FAILED,
                             "MAG_CAL_FAILED insufficient samples");
                    break;
                }
                CalibrationBlob blob = CalibrationStorage::makeBlob(_context.sensors->getImuCalibration(), mag);
                if (rejectIfArmed(request.action, "Mag calibration save blocked while armed")) break;
                const bool saved = _context.calibrationStorage->save(blob);
                const char* saveResult = saved ? "MAG_CAL_SAVED" : _context.calibrationStorage->lastError();
                complete(request.action,
                         saved ? MAV_RESULT_ACCEPTED : MAV_RESULT_FAILED,
                         saveResult);
            }
            break;

        default:
            complete(request.action, MAV_RESULT_UNSUPPORTED, "Unsupported queued service command");
            break;
    }
}

void ServiceCommandProcessor::process() {
    if (!_context.mailbox) return;
    ServiceCommandRequest request = {};
    if (_context.mailbox->claim(request)) processRequest(request);
    else pollAsyncCompletions();
}
