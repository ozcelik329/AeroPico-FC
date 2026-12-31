#pragma once
#include <cassert>
#include <cstdint>
#include "gpio.h"
// Track SET pin routing, ISR preload, latest packed TX word and simultaneous
// launch. This is a command-level model. The separate opcode test checks time.
using PIO = unsigned;
constexpr PIO pio0=0, pio1=1;
struct pio_program {const uint16_t* instructions; unsigned length; int origin, pio_version;};
struct pio_sm_config {unsigned pin, target, wrap; float divider; bool right;};
inline pio_sm_config pio_get_default_sm_config(){return {};}
inline void sm_config_set_wrap(pio_sm_config* c,unsigned a,unsigned b){c->target=a;c->wrap=b;}
inline void sm_config_set_set_pins(pio_sm_config* c,unsigned pin,int n){assert(n==1); c->pin=pin;}
inline void sm_config_set_out_shift(pio_sm_config* c,bool right,bool,int){c->right=right;}
inline void sm_config_set_clkdiv(pio_sm_config* c,float d){c->divider=d;}
namespace simServo {
struct Sm {
    bool claimed=false, enabled=false, full=false;
    unsigned initCount=0;
    pio_sm_config config{};
    uint32_t word=0, osr=0, isr=0;
};
inline Sm machines[4];
inline bool haveProgram=false, noSpace=false;
inline int failInit=-1;
inline unsigned synced=0;
inline uint16_t pulse(unsigned pin){
    for(auto& sm:machines) if(sm.enabled && sm.config.pin==pin) {
        const uint32_t word=sm.full?sm.word:sm.osr;
        const unsigned width=(word & 65535u)+2u;
        assert((word>>16)+3u+width==20000);
        return width;
    }
    return 0;
}
inline void put(unsigned i,uint32_t value){
    auto& s=machines[i];
    assert(s.claimed && !s.full);
    s.full=true;s.word=value;
}
}
constexpr unsigned pio_isr=6,pio_osr=7,pio_pins=0;
inline unsigned pio_encode_set(unsigned d,unsigned v){return 0xe000u|(d<<5)|v;}
inline unsigned pio_encode_pull(bool,bool){return 0x8080;}
inline unsigned pio_encode_mov(unsigned d,unsigned s){return 0xa000u|(d<<5)|s;}
inline void pio_sm_exec(PIO p,unsigned sm,unsigned op){
    assert(p==pio0);
    auto& s=simServo::machines[sm];
    if(op==0x8080){assert(s.full);s.osr=s.word;s.full=false;}
    else if(op==0xa0c7){s.isr=s.osr;}
    else assert(op==0xe000);
}
inline void pio_gpio_init(PIO p,int pin){gpio_set_function(pin,p==pio0 ? 6 : 7);}
inline int pio_sm_set_consecutive_pindirs(PIO,unsigned,int,int,bool){return 0;}
inline int pio_sm_init(PIO p,unsigned sm,unsigned,const pio_sm_config* cfg){
    if(p==pio1)return 0;
    auto& s=simServo::machines[sm];
    assert(s.claimed); ++s.initCount;
    s.config=*cfg;s.full=false;
    return int(sm)==simServo::failInit?-1:0;
}
inline void pio_sm_set_enabled(PIO p,unsigned sm,bool v){if(p==pio0)simServo::machines[sm].enabled=v;}
inline void pio_enable_sm_mask_in_sync(PIO p,unsigned mask){
    assert(p==pio0);simServo::synced=mask;
    for(unsigned i=0;i<4;++i)if(mask&(1u<<i))simServo::machines[i].enabled=true;
}
inline int pio_add_program(PIO p,const pio_program* program){
    if(p==pio1)return 0;
    if(simServo::haveProgram || simServo::noSpace)return -1;
    simServo::haveProgram=true;
    return 32-program->length;
}
inline void pio_remove_program(PIO p,const pio_program*,unsigned){
    assert(p==pio0 && simServo::haveProgram);simServo::haveProgram=false;
}
inline int pio_claim_unused_sm(PIO p,bool){
    if(p==pio1)return 0;
    for(unsigned i=0;i<4;i++)if(!simServo::machines[i].claimed){
        simServo::machines[i].claimed=true;return int(i);
    }
    return -1;
}
inline void pio_sm_unclaim(PIO p,unsigned sm){
    assert(p==pio0 && simServo::machines[sm].claimed);
    simServo::machines[sm].claimed=false;
}
inline bool pio_sm_is_tx_fifo_empty(PIO p,unsigned sm){
    assert(p==pio0);return !simServo::machines[sm].full;
}
inline void pio_sm_clear_fifos(PIO p,unsigned sm){
    assert(p==pio0);simServo::machines[sm].full=false;
}
