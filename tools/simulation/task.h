#pragma once
#include <Arduino.h>
#include <FreeRTOS.h>
inline TaskHandle_t xTaskCreateStaticAffinitySet(void(*entry)(void*),const char*name,unsigned,void*,unsigned priority,StackType_t*,TaskHandle_t handle,unsigned affinity){
 *handle={entry,name,affinity,priority}; return handle;
}
inline void taskDISABLE_INTERRUPTS(){abort();}
inline void vTaskPreemptionDisable(void*){}
inline void vTaskPreemptionEnable(void*){}
inline unsigned uxTaskGetStackHighWaterMark(TaskHandle_t){return 512;}
inline TickType_t xTaskGetTickCount(){return millis();}
inline void vTaskDelay(TickType_t ms){simWait((simUs/1000+ms)*1000);}
inline void vTaskDelayUntil(TickType_t* last,TickType_t period){
 *last+=period;
 const int32_t diff=int32_t(*last-millis());
 if(diff>0)vTaskDelay(diff);
}
