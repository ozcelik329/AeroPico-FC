#pragma once
#include <Arduino.h>
inline uint32_t wdtMaxGap=0,wdtTimeout=0,wdtLast=0,wdtFeeds=0;
inline bool watchdog_caused_reboot(){return false;}
inline void watchdog_enable(uint32_t ms,bool){wdtTimeout=ms;wdtLast=millis();}
inline void watchdog_update(){
 wdtMaxGap=std::max(wdtMaxGap,millis()-wdtLast);
 wdtLast=millis(); ++wdtFeeds;
}
