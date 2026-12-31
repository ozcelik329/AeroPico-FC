#include "ServiceCommandMailbox.h"

#include <string.h>
#include "../telemetry/AeroPicoMavlinkCommands.h"

bool ServiceCommandMailbox::submit(const ServiceCommandRequest& request) {
    uint8_t expected = __atomic_load_n(&_state, __ATOMIC_ACQUIRE);
    // Only a second MAG command may finish an active MAG session.
    if (expected != Idle && !(expected == CollectingMag && request.action == AEROPICO_CMD_CAL_MAG))
        return false;
    if (!__atomic_compare_exchange_n(&_state, &expected, Posting,
                                     false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return false;
    }
    _pending = request;
    __atomic_store_n(&_state, Queued, __ATOMIC_RELEASE);
    return true;
}

bool ServiceCommandMailbox::claim(ServiceCommandRequest& request) {
    uint8_t expected = Queued;
    if (!__atomic_compare_exchange_n(&_state, &expected, Executing,
                                     false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return false;
    }
    request = _pending;
    _pending = {};
    return true;
}

void ServiceCommandMailbox::complete(uint16_t action, uint8_t result, const char* reason, bool inProgress) {
    ServiceCommandCompletion completion = {};
    completion.action = action;
    completion.result = result;
    if (reason) {
        strncpy(completion.reason, reason, sizeof(completion.reason) - 1);
    }
    _completion.publish(completion);
    const uint8_t next = !inProgress ? Idle :
        (action == AEROPICO_CMD_CAL_MAG ? CollectingMag : CollectingImu);
    __atomic_store_n(&_state, next, __ATOMIC_RELEASE);
}

bool ServiceCommandMailbox::takeCompletion(ServiceCommandCompletion& completion) {
    // If the consumer was suspended, deliver the latest status, not an old
    // "started" message after a final result has already been produced.
    return _completion.sequence() != _lastRead && _completion.read(completion, &_lastRead);
}
