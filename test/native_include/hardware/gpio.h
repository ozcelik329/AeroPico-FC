#pragma once
constexpr int GPIO_FUNC_PWM = 4;
static int mockFunction[30] = {};
inline void gpio_set_function(unsigned pin, int fn) { mockFunction[pin] = fn; }
