#include "WatchdogGate.h"

WatchdogDecision WatchdogGate::evaluate(uint32_t nowUs,
                                        uint32_t flightLoopHeartbeatUs,
                                        bool flightLoopRunning,
                                        bool timingBudgetsOk,
                                        uint32_t staleThresholdUs) {
    WatchdogDecision decision;
    decision.shouldFeed = false;
    decision.reason = "";
    decision.heartbeatAgeUs = nowUs - flightLoopHeartbeatUs;

    if (!flightLoopRunning) {
        decision.reason = "flight loop not running";
        return decision;
    }

    // FlightControlTask publishes its first heartbeat before setting running.
    // A 32-bit timer can legitimately sample zero again after ~71.6 min.
    if (decision.heartbeatAgeUs >= staleThresholdUs) {
        decision.reason = "flight loop heartbeat stale";
        return decision;
    }

    decision.shouldFeed = true;
    decision.reason = timingBudgetsOk ? "flight loop healthy" : "flight loop timing warning";
    return decision;
}
