#ifndef SENSOR_FUSION_H
#define SENSOR_FUSION_H

#include <Arduino.h>
#include "pico/platform.h"

class SensorFusion {
  public:
    SensorFusion();
    void init(float beta = 0.1f);

    void update(float gx, float gy, float gz,
                float ax, float ay, float az,
                float mx, float my, float mz,
                uint32_t sampleUs = micros());

    void updateIMU(float gx, float gy, float gz,
                   float ax, float ay, float az,
                   uint32_t sampleUs = micros());

    void recoverTilt(float ax, float ay, float az, uint32_t sampleUs);
    float getRoll() const;
    float getPitch() const;
    float getYaw() const;
    float getCurrentBeta() const { return _currentBeta; }
    float getVerticalAccelerationMps2(float ax, float ay, float az) const;

#ifdef UNIT_TEST
    void setQuaternionForTest(float w, float x, float y, float z);
#endif

  private:
    float q0, q1, q2, q3;
    float roll, pitch, yaw;
    float beta;
    float _currentBeta = 0.1f;
    float _accelErrorLpf = 0.0f;
    uint32_t lastUpdate;
    bool _firstSample = true;

    void initializeTilt(float gx, float gy, float gz,
                        float ax, float ay, float az, float accelNorm);
    float samplePeriod(uint32_t sampleUs);
    void computeAngles();
    float adaptiveBeta(float accelNorm);
};

#endif
