#pragma once
namespace wire {
inline void (*irq)()=nullptr;
inline bool enabled=false,txReady=false;
}
constexpr int PIO1_IRQ_0=0;
inline void irq_set_exclusive_handler(int,void(*irq)()){wire::irq=irq;}
inline void irq_set_enabled(int,bool enabled){wire::enabled=enabled;}
