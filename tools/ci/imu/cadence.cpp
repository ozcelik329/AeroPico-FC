#include "common.hpp"
int main(){
 for(int jitter=0;jitter<=2;jitter++){
    TestImu imu; imu.raw={0,0,4096,0,0,0,-3920}; imu.runBootCalibration();
    setMockMicros(0); SensorPipeline p; p.init(&imu);
    for(int i=1;i<=4000;i++){
       imu.stamp=i*5000U;
       int phase=i%100;
       // 2Hz ±90°/s yaw motion, a periodic extra sensor/vehicle-state delay peaking at 2ms.
       imu.raw.gz=(int16_t)lround(65.5*90*sin(2*PI*phase/100.0));
       int extra=jitter==1 ? (int)lround(1000*(1-cos(2*PI*phase/100.0))) : jitter==2 ? (phase>25 && phase<75?2000:0) : 0;
       setMockMicros(imu.stamp+extra);
       auto s=p.update();
       if(i%2000==0) printf("delay pattern %d t=%ds yaw %.4f\n",jitter,i/200,s.yawDeg);
    }
 }
}
