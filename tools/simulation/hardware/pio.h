#pragma once
#include <Arduino.h>
#include "irq.h"
using PIO=unsigned;
constexpr PIO pio1=1;
struct pio_program{const uint16_t* instructions; unsigned length; int origin,pio_version;};
struct pio_sm_config{};
inline pio_sm_config pio_get_default_sm_config(){return {};}
inline void sm_config_set_wrap(pio_sm_config*,unsigned,unsigned){}
inline void sm_config_set_sideset(pio_sm_config*,int,bool,bool){}
inline void sm_config_set_sideset_pins(pio_sm_config*,int){}
inline void sm_config_set_out_pins(pio_sm_config*,int,int){}
inline void sm_config_set_out_shift(pio_sm_config*,bool,bool,int){}
inline void sm_config_set_clkdiv(pio_sm_config*,float){}
inline void pio_gpio_init(PIO,int){}
inline void pio_sm_set_consecutive_pindirs(PIO,unsigned,int,int,bool){}
inline void pio_sm_init(PIO,unsigned,unsigned,pio_sm_config*){}
inline void pio_sm_set_enabled(PIO,unsigned,bool){}
inline uint pio_add_program(PIO,const pio_program*){return 0;}
inline uint pio_claim_unused_sm(PIO,bool){return 0;}
inline uint pio_get_tx_fifo_not_full_interrupt_source(uint){return 0;}
inline void pio_set_irq0_source_enabled(PIO,uint,bool state){wire::txReady=state;}
inline bool pio_sm_is_rx_fifo_empty(PIO,uint){return true;}
inline uint32_t pio_sm_get(PIO,uint){return 0;}
namespace wire {
inline int budget=0;
inline uint64_t total=0;
inline void(*sink)(uint8_t)=nullptr;
inline void tick(){
 // 87 PIO cycles per byte per pio_uart.pio (8 + 8 + 8*8 + 7).
 // One quantum per ms, no capacity carried over from a fully idle transmitter.
 budget+=57600*8;
 if(enabled&&txReady&&irq)irq();
 if(!txReady)budget=0;
}
}
inline bool pio_sm_is_tx_fifo_full(PIO,uint){return wire::budget<87000;}
inline void pio_sm_put(PIO,uint,uint32_t byte){
 wire::budget-=87000; ++wire::total;
 if(wire::sink)wire::sink(uint8_t(byte));
}
