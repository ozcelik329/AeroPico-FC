#pragma once
#include <cassert>
struct mutex_t{bool busy=false;};
inline void mutex_init(mutex_t*){}
inline void mutex_enter_blocking(mutex_t*m){assert(!m->busy);m->busy=true;}
inline void mutex_exit(mutex_t*m){assert(m->busy);m->busy=false;}
