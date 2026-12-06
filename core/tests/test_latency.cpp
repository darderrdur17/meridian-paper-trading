#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/LatencyRecorder.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TEST(LatencyTest, EmptyStatsAreZero) {
    LatencyRecorder recorder;
    const auto stats = recorder.stats();
    EXPECT_EQ(stats.count, 0U);
    EXPECT_EQ(stats.min_ns, 0U);
    EXPECT_EQ(stats.median_ns, 0U);
    EXPECT_EQ(stats.p99_ns, 0U);
}

TEST(LatencyTest, NearestRankPercentiles) {
    LatencyRecorder recorder;
    for (std::uint64_t i = 1; i <= 100; ++i) {
        recorder.record(i);
    }
    const auto stats = recorder.stats();
    EXPECT_EQ(stats.count, 100U);
    EXPECT_EQ(stats.min_ns, 1U);
    EXPECT_EQ(stats.median_ns, 50U);
    EXPECT_EQ(stats.p95_ns, 95U);
    EXPECT_EQ(stats.p99_ns, 99U);
    EXPECT_EQ(stats.max_ns, 100U);
}

TEST(LatencyTest, MeasurementIntervalTracksWork) {
    const auto measure = []() {
        const auto t0 = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const auto t1 = std::chrono::steady_clock::now();
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    };
    const std::uint64_t slow = measure();
    const std::uint64_t faster = measure();
    EXPECT_GT(slow, 0U);
    EXPECT_GT(faster, 0U);
    LatencyRecorder recorder;
    recorder.record(slow);
    recorder.record(faster);
    EXPECT_GE(recorder.stats().max_ns, 1000000U);
}

TEST(LatencyTest, ClearAndReserve) {
    LatencyRecorder recorder;
    recorder.reserve(100);
    recorder.record(10);
    recorder.record(20);
    EXPECT_EQ(recorder.count(), 2U);
    recorder.clear();
    EXPECT_EQ(recorder.count(), 0U);
}

}  // namespace
}  // namespace lowlatency
