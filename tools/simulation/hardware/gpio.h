#pragma once
constexpr int GPIO_FUNC_PWM=4,GPIO_FUNC_I2C=3,GPIO_IN=0,GPIO_OUT=1;
inline int mockFunction[30]{};
inline int mockPins[30]{};
inline void gpio_set_function(unsigned pin,int fn){mockFunction[pin]=fn;}
inline void gpio_set_dir(unsigned,int){}
inline void gpio_init(unsigned){}
inline void gpio_pull_up(unsigned pin){mockPins[pin]=1;}
inline void gpio_pull_down(unsigned pin){mockPins[pin]=0;}
inline void gpio_put(unsigned pin,int hi){mockPins[pin]=hi;}
inline int gpio_get(unsigned pin){return mockPins[pin];}
