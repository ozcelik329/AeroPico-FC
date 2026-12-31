#include "common.hpp"
int main(){
 for (int magDivisor:{0,5,1}) {
    setMockMicros(0);
    SensorFusion f; f.init(.08f);
    printf("Test 30 degree bank with valid calibration already loaded, mag rate = %d Hz\n",magDivisor ? 200/magDivisor : 0);
    for (int i=1; i<=12000;i++) {
      setMockMicros(i*5000U);
      if (magDivisor>0 && i%magDivisor==0) f.update(0,0,0,0,.5f,.8660254f,1,.325f,.5629165f);
      else f.updateIMU(0,0,0,0,.5f,.8660254f);
      if(i==1||i==200||i==1000||i==2000||i==4000||i==12000) printf("  t=%7.3f bank %.3f pitch %.3f yaw %.3f\n", i/200.,f.getRoll(),f.getPitch(),f.getYaw());
    }
 }
}
