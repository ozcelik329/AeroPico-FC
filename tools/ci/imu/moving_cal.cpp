#include "common.hpp"
int main(){
  for(int caseNo=0;caseNo<3;caseNo++){
    SensorCalibration cal; cal.reset();
    for(int i=0; i<256; i++){
       const float dps=(caseNo==0 ? 0.f : caseNo==1 ? (i<128 ? 0.f : 16.f) : 8.f*cosf(2*PI*i/256.f));
       const int16_t raw=(int16_t)roundf(65.5f*dps);
       cal.observeMpuRaw({0,0,4096,0,0,raw,-3920});
    }
    auto r=cal.finish(128);
    TestImu imu; imu.raw={0,0,4096,0,0,0,-3920}; imu.cal=r;
    setMockMicros(0); SensorPipeline p; p.init(&imu);
    for(int i=1; i<=2000; i++){
      setMockMicros(imu.stamp=i*5000U); auto s=p.update();
      if(i==2000)printf("case %d; valid=%d n=%u z-bias %.3f dps; after 10s rest gz %.4f dps yaw %.3f\n",caseNo,r.valid,r.validSamples,r.imu.gyroBiasZ,s.gyroZ,s.yawDeg);
    }
  }
}
