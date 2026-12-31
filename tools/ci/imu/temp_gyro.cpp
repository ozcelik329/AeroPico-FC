#include "common.hpp"
int main(){
    for(int16_t t:{-3920,0,4579}){
        TestImu imu;
        imu.raw={0,0,4096,0,0,0,t};
        SensorPipeline p;
        setMockMicros(0);
        p.init(&imu);
        if(!imu.runBootCalibration()) return 2;
        for(int i=1;i<=12000;i++){
            imu.stamp=5000U*i;
            setMockMicros(imu.stamp);
            auto s=p.update();
            if(i==12000) printf("temp=%.3f coeff=%.6f corrected gyro=%.3f/%.3f/%.3f valid=%d att=%.4f/%.4f/%.4f after 60s\n",imu.b.tempC,imu.cal.imu.gyroTempCoeff,s.gyroX,s.gyroY,s.gyroZ,s.valid,s.rollDeg,s.pitchDeg,s.yawDeg);
        }
    }
}
