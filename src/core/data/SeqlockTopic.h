#ifndef SEQLOCK_TOPIC_H
#define SEQLOCK_TOPIC_H

#include <stdint.h>
#include <string.h>
#include <type_traits>

// One producer, any number of readers. A reader interrupted halfway through
// a copy must not race a non-atomic object assignment on the other core.
template <typename T>
class SeqlockTopic {
    static_assert(std::is_trivially_copyable<T>::value,
                  "SeqlockTopic requires trivially copyable data");

  public:
    void publish(const T& value) {
        uint32_t words[WORD_COUNT] = {};
        memcpy(words, &value, sizeof(value));
        const uint32_t before = __atomic_load_n(&_sequence, __ATOMIC_RELAXED);
        __atomic_store_n(&_sequence, before + 1u, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        for (size_t i = 0; i < WORD_COUNT; ++i) {
            __atomic_store_n(&_words[i], words[i], __ATOMIC_RELAXED);
        }
        __atomic_store_n(&_sequence, before + 2u, __ATOMIC_RELEASE);
        __atomic_store_n(&_published, true, __ATOMIC_RELEASE);
    }

    bool read(T& value, uint32_t* sequenceOut = nullptr) const {
        if (!__atomic_load_n(&_published, __ATOMIC_ACQUIRE)) return false;

        uint32_t words[WORD_COUNT];
        for (uint8_t attempt = 0; attempt < MAX_READ_ATTEMPTS; ++attempt) {
            const uint32_t before = __atomic_load_n(&_sequence, __ATOMIC_ACQUIRE);
            if (before & 1u) continue;
            for (size_t i = 0; i < WORD_COUNT; ++i) {
                words[i] = __atomic_load_n(&_words[i], __ATOMIC_RELAXED);
            }
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (before == __atomic_load_n(&_sequence, __ATOMIC_RELAXED)) {
                memcpy(&value, words, sizeof(value));
                if (sequenceOut) *sequenceOut = before;
                return true;
            }
        }
        return false;
    }

    uint32_t sequence() const {
        return __atomic_load_n(&_sequence, __ATOMIC_ACQUIRE);
    }

  private:
    static constexpr uint8_t MAX_READ_ATTEMPTS = 8;
    static constexpr size_t WORD_COUNT = (sizeof(T) + sizeof(uint32_t) - 1) / sizeof(uint32_t);
    uint32_t _sequence = 0;
    bool _published = false;
    uint32_t _words[WORD_COUNT] = {};
};
#endif
