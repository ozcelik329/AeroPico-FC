#pragma once
#include <ucontext.h>
#include "task.h"
// Cooperative event model. Each production task runs unmodified until a
// delay, an I2C transaction or a regular tick sleep. No real parallelism.
struct Fiber {
    ucontext_t ctx{};
    uint64_t wake=0, runs=0;
    TaskHandle_t handle=nullptr;
    alignas(64) char stack[262144];
};
inline Fiber flight, telem, sensors;
inline ucontext_t dispatcher;
inline Fiber* active=nullptr;
inline void enterTask() {
    active->handle->entry(nullptr);
    abort();
}
inline void start(Fiber& f,TaskHandle_t h) {
    f.handle=h;
    f.wake=simUs;
    getcontext(&f.ctx);
    f.ctx.uc_link=&dispatcher;
    f.ctx.uc_stack.ss_sp=f.stack;
    f.ctx.uc_stack.ss_size=sizeof f.stack;
    makecontext(&f.ctx,enterTask,0);
}
void simWait(uint64_t until) {
    if (!active) {simUs=until;return;}
    assert(until>simUs);
    active->wake=until;
    swapcontext(&active->ctx,&dispatcher);
}
inline void dispatch(Fiber &f) {
    if(f.wake>simUs) return;
    active=&f; ++f.runs;
    swapcontext(&dispatcher,&f.ctx);
    active=nullptr;
}
inline void busDelay(size_t n,uint32_t timeout,bool error) {
    // 9 clocks per address/data byte at 100 kHz. Two extra clocks
    // for transaction boundaries. Failure waits until the SDK timeout.
    uint64_t delayUs=error?timeout:((1+n)*9+2)*10;
    simWait(simUs+delayUs);
}
