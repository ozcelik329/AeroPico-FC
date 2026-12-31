#include "SensorFusion.h"
#include <cmath>
#include <math.h>
#include <Arduino.h>

SensorFusion::SensorFusion() : q0(1.0f), q1(0.0f), q2(0.0f), q3(0.0f), roll(0.0f), pitch(0.0f), yaw(0.0f), beta(0.1f), lastUpdate(0) {}

void SensorFusion::init(float beta) {
    this->beta = beta;
    _currentBeta = beta;
    _accelErrorLpf = 0.0f;
    q0 = 1.0f;
    q1 = q2 = q3 = 0.0f;
    roll = pitch = yaw = 0.0f;
    _firstSample = true;
    lastUpdate = micros();
}

void SensorFusion::initializeTilt(float gx, float gy, float gz,
                                  float ax, float ay, float az, float accelNorm) {
    // Start a stationary, already calibrated board at its actual tilt. Never
    // snap the attitude during motion. Dropout recovery is gated separately.
    _firstSample = false;
    constexpr float maxRate = 3.0f * DEG_TO_RAD;
    if (fabsf(accelNorm - 1.0f) > 0.05f || gx*gx + gy*gy + gz*gz > maxRate*maxRate) return;
    const float halfRoll = 0.5f * atan2f(ay, az);
    const float halfPitch = 0.5f * atan2f(-ax, sqrtf(ay*ay + az*az));
    const float cr = cosf(halfRoll), sr = sinf(halfRoll);
    const float cp = cosf(halfPitch), sp = sinf(halfPitch);
    // Gravity constrains roll and pitch only. Leave initial yaw at zero.
    q0 = cr * cp;
    q1 = sr * cp;
    q2 = cr * sp;
    q3 = -sr * sp;
}

void SensorFusion::recoverTilt(float ax, float ay, float az, uint32_t sampleUs) {
    // The pipeline requires a confirmed outage and multiple quiet, fresh
    // frames. Gravity restores tilt but cannot supply an absolute heading.
    const float halfYaw = yaw * (0.5f * DEG_TO_RAD);
    initializeTilt(0, 0, 0, ax, ay, az, sqrtf(ax*ax + ay*ay + az*az));
    const float cy = cosf(halfYaw), sy = sinf(halfYaw);
    const float w = q0, x = q1, y = q2, z = q3;
    q0 = cy*w - sy*z;
    q1 = cy*x - sy*y;
    q2 = cy*y + sy*x;
    q3 = cy*z + sy*w;
    _accelErrorLpf = 0;
    lastUpdate = sampleUs;
    computeAngles();
}

float SensorFusion::samplePeriod(uint32_t sampleUs) {
    // Auxiliary I2C reads can delay processing after the MPU was sampled.
    // Use the capture clock for both fusion paths, including across rollover.
    const uint32_t elapsedUs = sampleUs - lastUpdate;
    lastUpdate = sampleUs;
    // A sample after boot calibration or an outage represents one normal tick.
    return elapsedUs > 50000U ? 0.005f : elapsedUs * 1.0e-6f;
}

float SensorFusion::adaptiveBeta(float accelNorm) {
    const float accelError = fabsf(accelNorm - 1.0f);
    _accelErrorLpf += 0.125f * (accelError - _accelErrorLpf);
    const float vibrationPenalty = constrain(_accelErrorLpf * 3.0f, 0.0f, 0.75f);
    _currentBeta = constrain(beta * (1.0f - vibrationPenalty), beta * 0.25f, beta * 1.25f);
    return _currentBeta;
}

void __not_in_flash_func(SensorFusion::update)(float gx, float gy, float gz,
                                                float ax, float ay, float az,
                                                float mx, float my, float mz,
                                                uint32_t sampleUs) {
    float magNorm = sqrtf(mx * mx + my * my + mz * mz);
    if (!std::isfinite(magNorm) || magNorm < 1e-6f) {
        updateIMU(gx, gy, gz, ax, ay, az, sampleUs);
        return;
    }

    if (!std::isfinite(gx) || !std::isfinite(gy) || !std::isfinite(gz)) return;
    const float dt = samplePeriod(sampleUs);
    if (dt == 0.0f) return;

    float norm = sqrtf(ax * ax + ay * ay + az * az);
    if (!std::isfinite(norm) || norm < 1e-6f) return;
    if (_firstSample) initializeTilt(gx, gy, gz, ax, ay, az, norm);
    float q0q0 = q0 * q0;
    float q1q1 = q1 * q1;
    float q2q2 = q2 * q2;
    float q3q3 = q3 * q3;

    const float betaEff = adaptiveBeta(norm);
    ax /= norm; ay /= norm; az /= norm;

    norm = magNorm;
    mx /= norm; my /= norm; mz /= norm;

    float _2q0mx = 2.0f * q0 * mx;
    float _2q0my = 2.0f * q0 * my;
    float _2q0mz = 2.0f * q0 * mz;
    float _2q1mx = 2.0f * q1 * mx;
    float _2q0   = 2.0f * q0;
    float _2q1   = 2.0f * q1;
    float _2q2   = 2.0f * q2;
    float _2q3   = 2.0f * q3;
    float q0q1   = q0 * q1;
    float q0q2   = q0 * q2;
    float q0q3   = q0 * q3;
    float q1q2   = q1 * q2;
    float q1q3   = q1 * q3;
    float q2q3   = q2 * q3;

    float hx = mx * q0q0 - _2q0my * q3 + _2q0mz * q2 + mx * q1q1 + _2q1 * my * q2 + _2q1 * mz * q3 - mx * q2q2 - mx * q3q3;
    float hy = _2q0mx * q3 + my * q0q0 - _2q0mz * q1 + _2q1mx * q2 - my * q1q1 + my * q2q2 + _2q2 * mz * q3 - my * q3q3;
    float _2bx = 2.0f * sqrtf(hx * hx + hy * hy);
    float _2bz = 2.0f * (-_2q0mx * q2 + _2q0my * q1 + mz * q0q0 + _2q1mx * q3 - mz * q1q1 + _2q2 * my * q3 - mz * q2q2 + mz * q3q3);
    float _4bx = 2.0f * _2bx;
    float _4bz = 2.0f * _2bz;

    float f1 = 2.0f * (q1q3 - q0q2) - ax;
    float f2 = 2.0f * (q0q1 + q2q3) - ay;
    float f3 = 2.0f * (0.5f - q1q1 - q2q2) - az;
    float f4 = _2bx * (0.5f - q2q2 - q3q3) + _2bz * (q1q3 - q0q2) - mx;
    float f5 = _2bx * (q1q2 - q0q3) + _2bz * (q0q1 + q2q3) - my;
    float f6 = _2bx * (q0q2 + q1q3) + _2bz * (0.5f - q1q1 - q2q2) - mz;

    // Gradient J^T f, in quaternion order [w, x, y, z]. The reference
    // magnetic field is held fixed while differentiating these residuals.
    float s0 = -_2q2*f1 + _2q1*f2 - _2bz*q2*f4
               + (-_2bx*q3 + _2bz*q1)*f5 + _2bx*q2*f6;
    float s1 = _2q3*f1 + _2q0*f2 - 4.0f*q1*f3 + _2bz*q3*f4
               + (_2bx*q2 + _2bz*q0)*f5 + (_2bx*q3 - _4bz*q1)*f6;
    float s2 = -_2q0*f1 + _2q3*f2 - 4.0f*q2*f3 - (_4bx*q2 + _2bz*q0)*f4
               + (_2bx*q1 + _2bz*q3)*f5 + (_2bx*q0 - _4bz*q2)*f6;
    float s3 = _2q1*f1 + _2q2*f2 + (-_4bx*q3 + _2bz*q1)*f4
               + (-_2bx*q0 + _2bz*q2)*f5 + _2bx*q1*f6;

    norm = sqrtf(s0*s0 + s1*s1 + s2*s2 + s3*s3);
    if (norm > 1e-6f) {
        s0 /= norm; s1 /= norm; s2 /= norm; s3 /= norm;
    } else {
        // Exactly aligned accel/mag still requires gyro integration.
        s0 = s1 = s2 = s3 = 0.0f;
    }

    float qDot1 = 0.5f * (-q1 * gx - q2 * gy - q3 * gz) - betaEff * s0;
    float qDot2 = 0.5f * ( q0 * gx + q2 * gz - q3 * gy) - betaEff * s1;
    float qDot3 = 0.5f * ( q0 * gy - q1 * gz + q3 * gx) - betaEff * s2;
    float qDot4 = 0.5f * ( q0 * gz + q1 * gy - q2 * gx) - betaEff * s3;

    q0 += qDot1 * dt; q1 += qDot2 * dt;
    q2 += qDot3 * dt; q3 += qDot4 * dt;

    norm = sqrtf(q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3);
    q0 /= norm; q1 /= norm; q2 /= norm; q3 /= norm;

    computeAngles();
}

void __not_in_flash_func(SensorFusion::updateIMU)(float gx, float gy, float gz,
                                                   float ax, float ay, float az,
                                                   uint32_t sampleUs) {
    if (!std::isfinite(gx) || !std::isfinite(gy) || !std::isfinite(gz)) return;
    const float dt = samplePeriod(sampleUs);
    if (dt == 0.0f) return;

    float norm = sqrtf(ax * ax + ay * ay + az * az);
    if (!std::isfinite(norm) || norm < 1e-6f) return;
    if (_firstSample) initializeTilt(gx, gy, gz, ax, ay, az, norm);
    const float betaEff = adaptiveBeta(norm);
    ax /= norm; ay /= norm; az /= norm;

    // Mahony-stili ivme tabanlı düzeltme (6-DOF yolu)
    float vx = 2.0f * (q1 * q3 - q0 * q2);
    float vy = 2.0f * (q0 * q1 + q2 * q3);
    float vz = q0 * q0 - q1 * q1 - q2 * q2 + q3 * q3;
    float ex = (ay * vz - az * vy);
    float ey = (az * vx - ax * vz);
    float ez = (ax * vy - ay * vx);
    gx += betaEff * ex;
    gy += betaEff * ey;
    gz += betaEff * ez;

    float qDot1 = 0.5f * (-q1 * gx - q2 * gy - q3 * gz);
    float qDot2 = 0.5f * ( q0 * gx + q2 * gz - q3 * gy);
    float qDot3 = 0.5f * ( q0 * gy - q1 * gz + q3 * gx);
    float qDot4 = 0.5f * ( q0 * gz + q1 * gy - q2 * gx);

    q0 += qDot1 * dt; q1 += qDot2 * dt;
    q2 += qDot3 * dt; q3 += qDot4 * dt;

    norm = sqrtf(q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3);
    q0 /= norm; q1 /= norm; q2 /= norm; q3 /= norm;

    computeAngles();
}

float SensorFusion::getRoll()  const { return roll; }
float SensorFusion::getPitch() const { return pitch; }
float SensorFusion::getYaw()   const { return yaw; }

float SensorFusion::getVerticalAccelerationMps2(float ax, float ay, float az) const {
    const float worldZ =
        2.0f * (q1 * q3 - q0 * q2) * ax +
        2.0f * (q0 * q1 + q2 * q3) * ay +
        (q0 * q0 - q1 * q1 - q2 * q2 + q3 * q3) * az;
    return (worldZ - 1.0f) * 9.80665f;
}

#ifdef UNIT_TEST
void SensorFusion::setQuaternionForTest(float w, float x, float y, float z) {
    _firstSample = false;
    q0 = w;
    q1 = x;
    q2 = y;
    q3 = z;
    computeAngles();
}
#endif

void __not_in_flash_func(SensorFusion::computeAngles)() {
    roll  = atan2f(2.0f * (q0 * q1 + q2 * q3), 1.0f - 2.0f * (q1 * q1 + q2 * q2)) * 180.0f / PI;
    pitch = asinf(constrain(2.0f * (q0 * q2 - q3 * q1), -1.0f, 1.0f)) * 180.0f / PI;
    yaw   = atan2f(2.0f * (q0 * q3 + q1 * q2), 1.0f - 2.0f * (q2 * q2 + q3 * q3)) * 180.0f / PI;
}
