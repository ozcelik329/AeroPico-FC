#include <unity.h>
#include <thread>
#include <atomic>
#include <deque>

#include "core/state/ThreadSafeRingBuffer.h"

struct Sample {
    int value;
};

void test_ringbuffer_push_pop_single_consumer() {
    ThreadSafeRingBuffer<Sample, 4> buf;
    Sample in{42};
    TEST_ASSERT_TRUE(buf.push(in));

    Sample out{0};
    TEST_ASSERT_TRUE(buf.pop(out));
    TEST_ASSERT_EQUAL_INT(42, out.value);
    TEST_ASSERT_TRUE(buf.isEmpty());
}

void test_ringbuffer_peek_does_not_consume() {
    ThreadSafeRingBuffer<Sample, 4> buf;
    Sample in{7};
    TEST_ASSERT_TRUE(buf.push(in));

    Sample peeked{0};
    TEST_ASSERT_TRUE(buf.peek(peeked));
    TEST_ASSERT_EQUAL_INT(7, peeked.value);

    Sample out{0};
    TEST_ASSERT_TRUE(buf.pop(out));
    TEST_ASSERT_EQUAL_INT(7, out.value);
    TEST_ASSERT_TRUE(buf.isEmpty());
}

void test_ringbuffer_peek_returns_next_fifo_item() {
    ThreadSafeRingBuffer<Sample, 4> buf;
    TEST_ASSERT_TRUE(buf.push({1}));
    TEST_ASSERT_TRUE(buf.push({2}));
    TEST_ASSERT_TRUE(buf.push({3}));

    Sample peeked{0};
    TEST_ASSERT_TRUE(buf.peek(peeked));
    TEST_ASSERT_EQUAL_INT(1, peeked.value);

    Sample out{0};
    TEST_ASSERT_TRUE(buf.pop(out));
    TEST_ASSERT_EQUAL_INT(1, out.value);

    TEST_ASSERT_TRUE(buf.peek(peeked));
    TEST_ASSERT_EQUAL_INT(2, peeked.value);
}

void test_ringbuffer_full_rejects_push() {
    ThreadSafeRingBuffer<Sample, 4> buf;
    TEST_ASSERT_EQUAL_UINT8(3, buf.capacity());
    TEST_ASSERT_TRUE(buf.push({1}));
    TEST_ASSERT_TRUE(buf.push({2}));
    TEST_ASSERT_TRUE(buf.push({3}));
    TEST_ASSERT_EQUAL_UINT8(3, buf.pending());
    TEST_ASSERT_FALSE(buf.push({4}));
}

void test_ringbuffer_wraps_power_of_two_capacity() {
    ThreadSafeRingBuffer<Sample, 8> buf;
    for (int i = 0; i < 7; ++i) {
        TEST_ASSERT_TRUE(buf.push({i}));
    }
    TEST_ASSERT_FALSE(buf.push({99}));

    Sample out;
    for (int i = 0; i < 4; ++i) {
        TEST_ASSERT_TRUE(buf.pop(out));
        TEST_ASSERT_EQUAL_INT(i, out.value);
    }
    for (int i = 7; i < 11; ++i) {
        TEST_ASSERT_TRUE(buf.push({i}));
    }
    for (int expected : {4, 5, 6, 7, 8, 9, 10}) {
        TEST_ASSERT_TRUE(buf.pop(out));
        TEST_ASSERT_EQUAL_INT(expected, out.value);
    }
    TEST_ASSERT_TRUE(buf.isEmpty());
}

template<uint8_t N>
static void compareWithDeque() {
    ThreadSafeRingBuffer<int, N> q;
    std::deque<int> expected;
    int value = 0;
    for (int i = 0; i < 4000; ++i) {
        if (i % 613 == 0) {
            expected.clear();
            q.reset();
        }
        if (i % 5 < 3) {
            const bool space = expected.size() < q.capacity();
            TEST_ASSERT_EQUAL_INT(space, q.push(i));
            if (space) expected.push_back(i);
        } else {
            TEST_ASSERT_EQUAL_INT(!expected.empty(), q.pop(value));
            if (!expected.empty()) {
                TEST_ASSERT_EQUAL_INT(expected.front(), value);
                expected.pop_front();
            }
        }
        TEST_ASSERT_EQUAL_UINT(expected.size(), q.pending());
        TEST_ASSERT_EQUAL_INT(expected.empty(), q.isEmpty());
        TEST_ASSERT_EQUAL_INT(expected.size() == q.capacity(), q.isFull());
        TEST_ASSERT_EQUAL_INT(!expected.empty(), q.peek(value));
        if (!expected.empty()) TEST_ASSERT_EQUAL_INT(expected.front(), value);
    }
}
void test_fifo_minimum_and_non_power_of_two_boundaries() {
    compareWithDeque<2>();
    compareWithDeque<7>();
    compareWithDeque<255>();
}
void test_fifo_preserves_order_between_two_host_threads() {
    ThreadSafeRingBuffer<int, 17> queue;
    constexpr int count = 50000;
    std::atomic<bool> complete{false};
    std::thread producer([&] {
        for (int n = 0; n < count; ++n) {
            while (!queue.push(n)) std::this_thread::yield();
        }
        complete.store(true);
    });
    int next = 0, value = -1;
    bool ordered = true;
    while (!complete.load() || !queue.isEmpty()) {
        if (queue.pop(value)) {
            if (value != next++) ordered = false;
        } else std::this_thread::yield();
    }
    producer.join();
    TEST_ASSERT_TRUE(ordered);
    TEST_ASSERT_EQUAL_INT(count, next);
    TEST_ASSERT_TRUE(queue.isEmpty());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_fifo_minimum_and_non_power_of_two_boundaries);
    RUN_TEST(test_fifo_preserves_order_between_two_host_threads);
    RUN_TEST(test_ringbuffer_push_pop_single_consumer);
    RUN_TEST(test_ringbuffer_peek_does_not_consume);
    RUN_TEST(test_ringbuffer_peek_returns_next_fifo_item);
    RUN_TEST(test_ringbuffer_full_rejects_push);
    RUN_TEST(test_ringbuffer_wraps_power_of_two_capacity);
    return UNITY_END();
}
