#pragma once
#include <cassert>
struct critical_section_t {bool init=false, held=false;};
inline void critical_section_init(critical_section_t* c){c->init=true;}
inline void critical_section_enter_blocking(critical_section_t* c){assert(c->init && !c->held); c->held=true;}
inline void critical_section_exit(critical_section_t* c){assert(c->held); c->held=false;}
inline void critical_section_deinit(critical_section_t* c){assert(!c->held); c->init=false;}
