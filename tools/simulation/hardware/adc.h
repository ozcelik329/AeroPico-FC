#pragma once
#include <cstdint>
inline uint16_t adcValue=1354; // ~12 V at the configured 11:1 divider
inline uint64_t adcReads=0;
inline void adc_init(){}
inline void adc_gpio_init(int){}
inline void adc_select_input(int){}
inline uint16_t adc_read(){++adcReads;return adcValue;}
