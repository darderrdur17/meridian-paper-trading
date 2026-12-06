#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/SpscRingBuffer.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TEST(RingBufferTest, PushPopPreservesOrder) {
    SpscRingBuffer<std::uint64_t, 8> ring;
    EXPECT_TRUE(ring.empty());
    for (std::uint64_t i = 0; i < 8; ++i) {
        EXPECT_TRUE(ring.try_push(i));
    }
    EXPECT_TRUE(ring.full());
    EXPECT_FALSE(ring.try_push(99));
    for (std::uint64_t i = 0; i < 8; ++i) {
        std::uint64_t out = 0;
        ASSERT_TRUE(ring.try_pop(out));
        EXPECT_EQ(out, i);
    }
    EXPECT_TRUE(ring.empty());
    std::uint64_t out = 0;
    EXPECT_FALSE(ring.try_pop(out));
}

TEST(RingBufferTest, MoveOnlyAndWraparound) {
    SpscRingBuffer<std::uint64_t, 4> ring;
    std::uint64_t out = 0;
    for (std::uint64_t round = 0; round < 10; ++round) {
        ASSERT_TRUE(ring.try_push(round));
        ASSERT_TRUE(ring.try_pop(out));
        EXPECT_EQ(out, round);
    }
    EXPECT_EQ(ring.size(), 0U);
}

TEST(RingBufferTest, ProducerConsumerThreaded) {
    constexpr std::size_t kTotal = 10000;
    SpscRingBuffer<std::size_t, 64> ring;
    std::atomic<bool> done{false};
    std::vector<std::size_t> received;
    received.reserve(kTotal);
    std::thread producer([&]() {
        for (std::size_t i = 0; i < kTotal; ++i) {
            while (!ring.try_push(i)) {
                std::this_thread::yield();
            }
        }
        done.store(true, std::memory_order_release);
    });
    std::size_t out = 0;
    while (true) {
        if (ring.try_pop(out)) {
            received.push_back(out);
        } else if (done.load(std::memory_order_acquire) && ring.empty()) {
            break;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    ASSERT_EQ(received.size(), kTotal);
    for (std::size_t i = 0; i < kTotal; ++i) {
        EXPECT_EQ(received[i], i);
    }
}

TEST(RingBufferTest, TradeEventTransfer) {
    SpscRingBuffer<TradeEvent, 16> ring;
    TradeEvent in;
    in.trade_id = 7;
    in.price = 42000.5;
    in.qty = 0.125;
    in.is_buyer_maker = true;
    ASSERT_TRUE(ring.try_push(in));
    TradeEvent out;
    ASSERT_TRUE(ring.try_pop(out));
    EXPECT_EQ(out.trade_id, 7U);
    EXPECT_DOUBLE_EQ(out.price, 42000.5);
    EXPECT_TRUE(out.is_buyer_maker);
}

}  // namespace
}  // namespace lowlatency
