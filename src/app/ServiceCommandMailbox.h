#ifndef SERVICE_COMMAND_MAILBOX_H
#define SERVICE_COMMAND_MAILBOX_H

#include <Arduino.h>
#include "../core/data/SeqlockTopic.h"

struct ServiceCommandRequest {
    uint16_t action;
    float p2;
    float p3;
    float p4;
};

struct ServiceCommandCompletion {
    uint16_t action;
    uint8_t result;
    char reason[72];
};

class ServiceCommandMailbox {
  public:
    bool submit(const ServiceCommandRequest& request);
    bool claim(ServiceCommandRequest& request);
    // Retain ownership between the command, sampling and flash commit.
    bool busy() const { return __atomic_load_n(&_state, __ATOMIC_ACQUIRE) != Idle; }
    void complete(uint16_t action, uint8_t result, const char* reason, bool inProgress = false);
    bool takeCompletion(ServiceCommandCompletion& completion);

  private:
    ServiceCommandRequest _pending = {};
    enum State : uint8_t { Idle, Posting, Queued, Executing, CollectingImu, CollectingMag };
    uint8_t _state = Idle;
    SeqlockTopic<ServiceCommandCompletion> _completion;
    uint32_t _lastRead = 0;
};

#endif
