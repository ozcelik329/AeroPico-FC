#pragma once

#include "../HAL_PWM.h"
#include "board/PinValidation.h"

class RP2350PWM : public IHALPWM {
  public:
    // Called once before starting the flight task. An invalid stored map
    // must never silently move the throttle output to a different GPIO.
    static void configurePins(const ServoPinConfig& pins, bool valid);
    // Invalidate queued and in-flight frames without publishing from a second core.
    static void invalidate();
    void beginFrame();
    void init() override;
    void write(const HALPwmOutputs& outputs) override;
    bool isReady() const override;

  private:
    uint32_t _frameGeneration = 0;
};
