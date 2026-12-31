#pragma once
#include "clocks.h"
#include "../../../tools/simulation/hardware/servo_model.h"
inline void pio_sm_put(PIO p,unsigned sm,uint32_t value){
    assert(p==pio0);
    simServo::put(sm,value);
}
