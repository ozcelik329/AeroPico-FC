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
    bool mpuRegOk = sensorManager.getI2cRegisterProbeValue(0x68, 0x75, mpuId);
    const bool baroRegOk = sensorManager.getI2cRegisterProbeValue(0x77, 0xD0, baroId);
    if (!mpuRegOk && sensorManager.isImuAvailable() && sensorManager.getLastWhoAmI() != 0) {
        mpuId = sensorManager.getLastWhoAmI();
        mpuRegOk = true;
    }
    snprintf(line,
             sizeof(line),
             "I2C_ID MPU=%s%02X BARO=%s%02X",
             mpuRegOk ? "0x" : "--",
             mpuRegOk ? mpuId : 0,
             baroRegOk ? "0x" : "--",
             baroRegOk ? baroId : 0);
    mavlink.sendStatusText(line, (mpuRegOk || baroRegOk) ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);

    snprintf(line,
             sizeof(line),
             "I2C_REGVAL 68:75=%s%02X 77:D0=%s%02X",
             mpuRegOk ? "" : "--",
             mpuRegOk ? mpuId : 0,
             baroRegOk ? "" : "--",
             baroRegOk ? baroId : 0);
    mavlink.sendStatusText(line, (mpuRegOk || baroRegOk) ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
}

void SensorDiagnostics::sendHealth(SensorManager& sensorManager) {
    const SensorCapabilityStatus caps = sensorManager.capabilities();
    const SensorBuffer latest = sensorManager.getLatest();
    const char* imuState = "MISS";
    if (caps.imuAvailable) {
        imuState = (latest.valid && latest.health == SensorHealth::Ok) ? "OK" : sensorHealthToken(latest.health);
    }
    const char* baroState = caps.baroAvailable ? (latest.baroValid ? "OK" : "ID") : "MISS";
    const char* magState = caps.magAvailable ? "OK" : "MISS";

    char line[50] = {};
    snprintf(line, sizeof(line), "SENSOR_CHECK IMU_%s BARO_%s MAG_%s", imuState, baroState, magState);
    mavlink.sendStatusText(line, latest.valid ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
    snprintf(line, sizeof(line), "SENSOR_HEALTH IMU=%s BARO=%s MAG=%s", imuState, baroState, magState);
    mavlink.sendStatusText(line, latest.valid ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
    snprintf(line, sizeof(line), "SENSOR_FAULT %s", sensorFaultToken(sensorManager.getFaultCode()));
    mavlink.sendStatusText(line, sensorManager.getFaultCode() == SensorFaultCode::None ? MAV_SEVERITY_INFO : MAV_SEVERITY_WARNING);
}
