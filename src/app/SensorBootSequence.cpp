#include "SensorBootSequence.h"
#include "board/Config.h"
#include "../drivers/Sensors.h"
#include "../storage/CalibrationStorage.h"
#include "../utils/BootLogger.h"

bool SensorBootSequence::run(SensorManager& sensors, RPFlashCalibrationStorage& calibrationStorage) {
    if (sensors.imuConfigured()) {
        char whoamiText[16];
        snprintf(whoamiText, sizeof(whoamiText), "WHOAMI=0x%02X", sensors.getLastWhoAmI());
        BootLogger::okWithValue("MPU6050", whoamiText);

        CalibrationBlob calibrationBlob = {};
        if (calibrationStorage.load(calibrationBlob)) {
            sensors.setImuCalibration(calibrationBlob.imu);
            sensors.setMagCalibration(calibrationBlob.mag);
        }
        if (sensors.getImuCalibration().valid) {
            BootLogger::ok("Calibration Load");
        } else if (sensors.runBootCalibration()) {
            BootLogger::ok("Gyro/Accel Bias Cal");
            CalibrationBlob savedCalibration = CalibrationStorage::makeBlob(sensors.getImuCalibration(),
                                                                            sensors.getMagCalibration());
            if (calibrationStorage.save(savedCalibration)) {
                BootLogger::ok("Calibration Save");
            } else {
                BootLogger::warn("Calibration Save", "Flash kaydi basarisiz");
            }
        } else {
            BootLogger::warn("Gyro/Accel Bias Cal", "Yetersiz ornek veya basarisiz");
        }
    } else {
        BootLogger::fail("MPU6050", "WHOAMI dogrulanamadi veya bagli degil");
        BootLogger::warn("Sensor Fault", sensors.getFaultText());
    }

    // Do not label a chip healthy solely because the identity or calibration
    // was readable. Bound the wait and let the regular task recover later.
    for (unsigned i = 0; i < 32 && sensors.imuConfigured(); ++i) {
        sensors.update();
        if (sensors.isImuAvailable() && (!sensors.baroEnabled() || sensors.hasBaro()) &&
            (!sensors.magEnabled() || sensors.hasMag())) break;
        delay(5);
    }
#ifdef USE_GY87
    if (!sensors.baroEnabled()) BootLogger::info("BARO OFF");
    else if (sensors.hasBaro()) BootLogger::ok("BMP085/180");
    else BootLogger::warn("BMP085/180", "Gecerli olcum bekleniyor");

    if (!sensors.magEnabled()) BootLogger::info("MAG OFF");
    else if (sensors.hasMag()) BootLogger::ok("MAG");
    else BootLogger::warn("MAG", "Gecerli olcum bekleniyor");
#endif
    return sensors.isImuAvailable();
}
