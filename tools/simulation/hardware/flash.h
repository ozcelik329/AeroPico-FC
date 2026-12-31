#pragma once
#include <Arduino.h>
constexpr uint32_t FLASH_SECTOR_SIZE=4096, FLASH_PAGE_SIZE=256,PICO_FLASH_SIZE_BYTES=4*1024*1024;
alignas(FLASH_SECTOR_SIZE) inline uint8_t simFlash[PICO_FLASH_SIZE_BYTES];
#define XIP_BASE (reinterpret_cast<uintptr_t>(simFlash))
inline unsigned flashPrograms=0;
inline void flash_range_erase(uint32_t offset,size_t len){
 assert(offset+len<=sizeof(simFlash));std::memset(simFlash+offset,255,len);
}
inline void flash_range_program(uint32_t offset,const uint8_t* src,size_t len){
 assert(offset+len<=sizeof(simFlash));std::memcpy(simFlash+offset,src,len);++flashPrograms;
}
