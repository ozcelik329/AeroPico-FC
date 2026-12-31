#ifndef ARM_DEFS_H
#define ARM_DEFS_H

#include <stdint.h>

#define ARM_THROTTLE_MAX    1050
#define ARM_RUDDER_MIN      1900
#define DISARM_RUDDER_MAX   1100
#define ARM_HOLD_MS         1000

// The preflight task runs at 20 Hz. Three missed evaluations close the
// gate even if a previously allowed snapshot is still in memory.
static constexpr uint32_t ARM_PREFLIGHT_MAX_AGE_MS = 150;

// The low seven bits are FailsafeReason. These additional bits describe
// command interlocks only and do not create a runtime failsafe.
enum ArmDeniedReason : uint16_t {
    ArmRcDisabled = 1u << 7,
    ArmStaleData = 1u << 8,
    ArmDisarmFirst = 1u << 9,
    ArmRcOverride = 1u << 10,
    ArmJumperRequired = 1u << 11,
    ArmPreflightFailed = 1u << 12,
    ArmOutputOrServiceBusy = 1u << 13,
    ArmThrottleHigh = 1u << 14,
    ArmPreflightStale = 1u << 15
};

#endif
