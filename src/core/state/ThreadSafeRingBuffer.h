#pragma once
#include <Arduino.h>
#ifdef UNIT_TEST
#include <mutex>
#else
#include <pico/mutex.h>
#endif

// Task-level FIFO. A single reserved slot distinguishes full from empty.
// Keep identical storage, wrap and ordering semantics on Pico and host.
template<typename T, uint8_t SIZE>
class ThreadSafeRingBuffer {
    static_assert(SIZE > 1, "ThreadSafeRingBuffer needs at least two slots");

#ifdef UNIT_TEST
    using Mutex = std::mutex;
    using Guard = std::lock_guard<Mutex>;
#else
    struct Mutex {
        mutex_t value;
        Mutex() { mutex_init(&value); }
    };
    struct Guard {
        explicit Guard(Mutex& mutex) : value(&mutex.value) { mutex_enter_blocking(value); }
        ~Guard() { mutex_exit(value); }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
        mutex_t* value;
    };
#endif

  public:
    ThreadSafeRingBuffer() = default;
    ThreadSafeRingBuffer(const ThreadSafeRingBuffer&) = delete;
    ThreadSafeRingBuffer& operator=(const ThreadSafeRingBuffer&) = delete;

    bool push(const T& item) {
        Guard guard(_mutex);
        const uint8_t next = nextIndex(_head);
        if (next == _tail) return false;
        _buf[_head] = item;
        _head = next;
        return true;
    }

    bool pop(T& item) {
        Guard guard(_mutex);
        if (_head == _tail) return false;
        item = _buf[_tail];
        _tail = nextIndex(_tail);
        return true;
    }

    // Only an observation. A consumer that pairs peek() and pop() must own
    // the drain path, since other consumers can remove items between calls.
    bool peek(T& item) const {
        Guard guard(_mutex);
        if (_head == _tail) return false;
        item = _buf[_tail];
        return true;
    }

    bool isEmpty() const { Guard guard(_mutex); return _head == _tail; }
    bool isFull() const { Guard guard(_mutex); return nextIndex(_head) == _tail; }
    void reset() {
        Guard guard(_mutex);
        _head = _tail = 0;
    }
    uint8_t pending() const {
        Guard guard(_mutex);
        return static_cast<uint8_t>((_head + SIZE - _tail) % SIZE);
    }
    static constexpr uint8_t capacity() { return SIZE - 1; }

  private:
    static constexpr uint8_t nextIndex(uint8_t index) {
        return index + 1u == SIZE ? 0 : static_cast<uint8_t>(index + 1u);
    }

    uint8_t _head = 0;
    uint8_t _tail = 0;
    T _buf[SIZE] = {};
    mutable Mutex _mutex;
};
