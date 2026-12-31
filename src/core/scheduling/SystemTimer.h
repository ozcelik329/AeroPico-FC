#ifndef SYSTEM_TIMER_H
#define SYSTEM_TIMER_H
#include <Arduino.h>
#include "def.h"
#include "../../types.h"
#include "../control/FixedWingMixer.h"

class SystemTimer {
public:
    static constexpr uint32_t LOOP_TIME_US = FLIGHT_LOOP_PERIOD_US;

    enum LoopPhase {
        PHASE_CONSUME = 0,
        PHASE_PID,
        PHASE_MIXER,
        PHASE_TOTAL,
        PHASE_COUNT
    };

    static constexpr uint32_t PHASE_CONSUME_BUDGET_US = 150;
    static constexpr uint32_t PHASE_PID_BUDGET_US     = 650;
    static constexpr uint32_t PHASE_MIXER_BUDGET_US   = 300;
    static constexpr uint32_t PHASE_TOTAL_BUDGET_US   = 1500;

    static void init();           // FlightControlTask facade
    static void core1_entry();    // FlightControlTask::run() icin geriye uyumlu giris

    static void initTimingMeasurements();
    static void beginTiming(LoopPhase phase);
    static void endTiming(LoopPhase phase);
    static bool checkTimingBudgets();
    static TimingBudgetStatus getTimingBudgetStatus();
    static void requestTimingWindowReset();
    static bool outputsReady();
    static bool servoTestActive();
    static void cancelServoTest();
    static bool requestServoTest(uint8_t surface, uint16_t pulseUs, uint16_t durationMs);
    static void applyPidGains(float angleP, float angleI, float angleD,
                              float rateP, float rateI, float rateD);
    static void applyMixerSettings(const MixerSettings& settings);

    static volatile bool is_running;

    // Core 1 her dongu turunda bu degeri gunceller. Hardware watchdog
    // yalnizca ucus dongusu durursa veya heartbeat stale olursa beslenmez;
    // timing budget ihlalleri health/preflight tarafinda raporlanir.
    static volatile uint32_t core1HeartbeatUs;
    static uint32_t getCore1HeartbeatUs();
};
// Geriye uyumluluk için alias
using SystemManager = SystemTimer;

#endif
