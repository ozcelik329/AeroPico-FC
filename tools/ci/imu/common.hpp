#include <cmath>
#include <cstdio>
#include <cstring>
#include "drivers/sensors/gyro/Mpu6050Backend.cpp"
#include "drivers/sensors/gyro/GyroAccelDriver.cpp"
#include "drivers/sensors/SensorCalibration.cpp"
#include "core/sensors/SensorFusion.cpp"
#include "estimators/BaroAltitudeEstimator.cpp"
#include "estimators/ComplementaryEstimator.cpp"
#include "estimators/BaroVerticalKalman.cpp"
#include "core/sensors/SensorPipeline.cpp"
#include "core/control/PID.cpp"
#include "core/control/FixedWingMixer.cpp"
#include "core/control/ControlLoopExecutor.cpp"
struct TestImu : IImuDriver {
    GyroAccelDriver driver;
    SensorBuffer b{};
    SensorCalibrationResult cal{};
    MpuRawCalibrationSample raw{};
    uint32_t stamp=0;
    bool isImuAvailable() const override { return true; }
    bool isDmaOk() const override {return true;}
    void init() override {driver.resetFilters();}
    void update() override {
        uint8_t buf[14]{};
        const int16_t vals[]{raw.ax,raw.ay,raw.az,raw.temp,raw.gx,raw.gy,raw.gz};
        for(int i=0;i<7;i++){ buf[2*i]=vals[i]>>8;buf[2*i+1]=vals[i]&0xff; }
        driver.parseRawSample(buf,cal.imu,b,stamp);
    }
    SensorBuffer getLatest() override {return b;}
    bool runBootCalibration() override {
        SensorCalibration c;
        c.reset();
        for(int i=0;i<256;i++) c.observeMpuRaw(raw);
        cal = c.finish(128);
        return cal.valid;
    }
};
struct TestPWM : IHALPWM {
    HALPwmOutputs out{};
    void init() override{}
    bool isReady()const override{return true;}
    void write(const HALPwmOutputs& x)override{out=x;}
};
