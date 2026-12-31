#pragma once

#include <stdint.h>

// The global reservation covers read/choose/erase/program/verify, including
// retries. Never spin on another task which may itself need to run to finish.
class RPFlashWriter {
  public:
    using Mutation = void (*)(void*);

    RPFlashWriter();
    ~RPFlashWriter();
    RPFlashWriter(const RPFlashWriter&) = delete;
    RPFlashWriter& operator=(const RPFlashWriter&) = delete;
    explicit operator bool() const { return _owns; }
    bool execute(Mutation mutation, void* context) const;

    // Two alternating sectors differ by at most a few generations. Reserve
    // zero and compare unsigned distances across the UINT32_MAX -> 1 wrap.
    static constexpr bool newer(uint32_t candidate, uint32_t current) {
        return candidate != current && candidate - current < 0x80000000u;
    }

  private:
    bool _owns;
    static uint8_t _busy;
};
