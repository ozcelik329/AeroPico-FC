#include "SensorDiagnostics.h"
#include "../drivers/Sensors.h"
#include "../telemetry/MavlinkHandler.h"

static const char* sensorHealthToken(SensorHealth health) {
    switch (health) {
        case SensorHealth::Ok: return "OK";
        case SensorHealth::WarmingUp: return "WARMUP";
        case SensorHealth::Stale: return "STALE";
        case SensorHealth::Timeout: return "TIMEOUT";
        case SensorHealth::Invalid:
        default: return "INVALID";
    }
}

static const char* sensorFaultToken(SensorFaultCode fault) {
    switch (fault) {
        case SensorFaultCode::None: return "NONE";
        case SensorFaultCode::I2cWhoamiWriteFailed: return "WHOAMI_WR";
        case SensorFaultCode::I2cWhoamiReadFailed: return "WHOAMI_RD";
        case SensorFaultCode::WhoamiMismatch: return "WHOAMI_BAD";
        case SensorFaultCode::I2cRawWriteFailed: return "RAW_WR";
        case SensorFaultCode::I2cRawReadFailed: return "RAW_RD";
        case SensorFaultCode::DmaChannelClaimFailed: return "DMA_CLAIM";
        case SensorFaultCode::DmaTransferTimeout: return "DMA_TIMEOUT";
        case SensorFaultCode::AuxI2cWriteFailed: return "AUX_WR";
        case SensorFaultCode::AuxDmaTransferTimeout: return "AUX_DMA_TIMEOUT";
        case SensorFaultCode::AuxPollingFallbackFailed: return "AUX_POLL_FAIL";
        case SensorFaultCode::MagReadFailed: return "MAG_READ";
        case SensorFaultCode::BaroReadFailed: return "BARO_READ";
        default: return "UNKNOWN";
    }
}

void SensorDiagnostics::sendScan(SensorManager& sensorManager) {
    // These immutable boot probes are separate from live SENSOR_HEALTH.
    char line[50] = {};
    size_t used = snprintf(line, sizeof(line), "I2C_ACK");
    const uint8_t ackCount = sensorManager.getI2cAckScanCount();
    if (ackCount == 0) {
        mavlink.sendStatusText("I2C_ACK none", MAV_SEVERITY_WARNING);
    } else {
        for (uint8_t i = 0; i < ackCount && used < sizeof(line); ++i) {
            used += snprintf(line + used, sizeof(line) - used, " 0x%02X", sensorManager.getI2cAckScanAddress(i));
        }
        mavlink.sendStatusText(line, MAV_SEVERITY_INFO);
    }

    used = snprintf(line, sizeof(line), "I2C_REG");
    const uint8_t regCount = sensorManager.getI2cRegisterScanCount();
    if (regCount == 0) {
        mavlink.sendStatusText("I2C_REG none", MAV_SEVERITY_WARNING);
    } else {
        for (uint8_t i = 0; i < regCount && used < sizeof(line); ++i) {
            used += snprintf(line + used, sizeof(line) - used, " 0x%02X", sensorManager.getI2cRegisterScanAddress(i));
        }
        mavlink.sendStatusText(line, MAV_SEVERITY_INFO);
    }

    uint8_t mpuId = 0;
    uint8_t baroId = 0;
    const bool mpuRegOk = sensorManager.getI2cRegisterProbeValue(0x68, 0x75, mpuId);
    const bool baroRegOk = sensorManager.getI2cRegisterProbeValue(0x77, 0xD0, baroId);
    char imu[5] = "--", baro[5] = "--";
    if (mpuRegOk) snprintf(imu, sizeof(imu), "0x%02X", mpuId);
    if (baroRegOk) snprintf(baro, sizeof(baro), "0x%02X", baroId);
    const auto severity = (mpuRegOk || baroRegOk) ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING;
    snprintf(line, sizeof(line), "I2C_ID MPU=%s BARO=%s", imu, baro);
    mavlink.sendStatusText(line, severity);
    snprintf(line, sizeof(line), "I2C_REGVAL 68:75=%s 77:D0=%s",
             mpuRegOk ? imu + 2 : imu, baroRegOk ? baro + 2 : baro);
    mavlink.sendStatusText(line, severity);
}

void SensorDiagnostics::sendHealth(SensorManager& sensorManager) {
    const SensorCapabilityStatus caps = sensorManager.capabilities();
    const SensorBuffer latest = sensorManager.getLatest();
    const char* imuState = "MISS";
    if (sensorManager.imuConfigured()) {
        imuState = (latest.valid && latest.health == SensorHealth::Ok) ? "OK" : sensorHealthToken(latest.health);
    }
    // Auxiliary conversions are slower than IMU frames. Use their own last-good
    // timestamps, not the presence of a new measurement in this one frame.
    const char* baroState = !sensorManager.baroEnabled() ? "OFF" : caps.baroAvailable ? "OK" : "MISS";
    const char* magState = !sensorManager.magEnabled() ? "OFF" : caps.magAvailable ? "OK" : "MISS";
    const bool healthy = latest.valid && (!sensorManager.baroEnabled() || caps.baroAvailable) &&
                         (!sensorManager.magEnabled() || caps.magAvailable);

    char line[50] = {};
    snprintf(line, sizeof(line), "SENSOR_CHECK IMU_%s BARO_%s MAG_%s", imuState, baroState, magState);
    mavlink.sendStatusText(line, healthy ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
    snprintf(line, sizeof(line), "SENSOR_HEALTH IMU=%s BARO=%s MAG=%s", imuState, baroState, magState);
    mavlink.sendStatusText(line, healthy ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
    const auto fault = sensorManager.getFaultCode();
    snprintf(line, sizeof(line), "SENSOR_FAULT %s", sensorFaultToken(fault));
    mavlink.sendStatusText(line, fault == SensorFaultCode::None ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
}
