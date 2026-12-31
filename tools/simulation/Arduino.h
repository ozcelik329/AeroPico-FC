#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cassert>
using std::min; using std::max;
using byte=uint8_t;
using uint=unsigned;
#define PI 3.14159265358979323846f
#define DEG_TO_RAD 0.017453292519943295769f
#define __not_in_flash_func(x) x
#define __dmb() do {} while (0)
template<class T> inline T constrain(T val,T lo,T hi){return std::max(lo,std::min(val,hi));}
inline uint64_t simUs=0;
inline uint32_t millis(){return uint32_t(simUs/1000);}
inline uint32_t micros(){return uint32_t(simUs);}
void simWait(uint64_t absoluteUs);
inline void delay(unsigned long n){simWait(simUs+n*1000);}
inline void delayMicroseconds(unsigned long n){simWait(simUs+n);}
constexpr int LOW=0,HIGH=1,OUTPUT=1;
inline int buzzEdges=0;
inline void pinMode(int,int){}
inline void digitalWrite(int pin,int){if(pin==22)buzzEdges++;}
struct SimPico {
  unsigned getFreeHeap()const{return 300000;}
  void idleOtherCore(){}
  void resumeOtherCore(){}
};
inline SimPico rp2040;
#if __has_include("serial_model.h")
#include "serial_model.h"
#endif
#if __has_include("sbus_model.h")
#include "sbus_model.h"
#endif
