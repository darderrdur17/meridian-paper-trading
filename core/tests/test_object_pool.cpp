#include <cstdint>
#include <string>

#include <gtest/gtest.h>

#include <lowlatency/ObjectPool.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TEST(ObjectPoolTest, ReusesReleasedAddress) {
    ObjectPool<TradeEvent, 4> pool;
    EXPECT_EQ(pool.available(), 4U);
    TradeEvent* first = nullptr;
    {
        auto handle = pool.acquire();
        ASSERT_TRUE(static_cast<bool>(handle));
        first = &(*handle);
        EXPECT_EQ(pool.available(), 3U);
    }
    EXPECT_EQ(pool.available(), 4U);
    {
        auto handle = pool.acquire();
        ASSERT_TRUE(static_cast<bool>(handle));
        EXPECT_EQ(&(*handle), first);
    }
}

TEST(ObjectPoolTest, ConstructorArgumentsAndDestructor) {
    ObjectPool<std::string, 8> pool;
    {
        auto handle = pool.acquire(5, 'x');
        ASSERT_TRUE(static_cast<bool>(handle));
        EXPECT_EQ(*handle, "xxxxx");
    }
    EXPECT_EQ(pool.available(), 8U);
}

TEST(ObjectPoolTest, ExhaustionReturnsEmptyHandle) {
    ObjectPool<std::uint64_t, 2> pool;
    auto first = pool.acquire(1);
    auto second = pool.acquire(2);
    auto third = pool.acquire(3);
    EXPECT_TRUE(static_cast<bool>(first));
    EXPECT_TRUE(static_cast<bool>(second));
    EXPECT_FALSE(static_cast<bool>(third));
    EXPECT_EQ(pool.available(), 0U);
    first.reset();
    EXPECT_EQ(pool.available(), 1U);
}

TEST(ObjectPoolTest, MoveHandleTransfersOwnership) {
    ObjectPool<std::uint64_t, 2> pool;
    {
        auto handle = pool.acquire(42);
        auto moved = std::move(handle);
        EXPECT_FALSE(static_cast<bool>(handle));
        EXPECT_TRUE(static_cast<bool>(moved));
        EXPECT_EQ(*moved, 42U);
    }
    EXPECT_EQ(pool.available(), 2U);
}

}  // namespace
}  // namespace lowlatency
