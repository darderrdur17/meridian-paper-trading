#include <algorithm>
#include <chrono>
#include <cstdint>
#include <set>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/LatencyRecorder.hpp>
#include <lowlatency/LatencySampling.hpp>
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

TEST(LatencySamplingTest, ContainsGlobalMaximumAndPublishesItsCount) {
    std::vector<std::uint64_t> samples(10000);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = 100 + (i % 37);
    }
    // Deliberately off the stride grid, so it is only present via the tail.
    const std::size_t peak_index = 7351;
    samples[peak_index] = 987654;

    const auto sampled = stride_plus_top_samples(samples);
    EXPECT_EQ(sampled.values.size(), sampled.indices.size());
    EXPECT_NE(std::find(sampled.indices.begin(), sampled.indices.end(), peak_index),
              sampled.indices.end());
    EXPECT_EQ(*std::max_element(sampled.values.begin(), sampled.values.end()),
              samples[peak_index]);
    const std::set<std::size_t> unique(sampled.indices.begin(), sampled.indices.end());
    EXPECT_EQ(unique.size(), sampled.indices.size());
    const LatencySamplingConfig cfg;
    EXPECT_LE(sampled.values.size(), cfg.body_target + cfg.tail_count);
}

TEST(LatencySamplingTest, ShortAndEmptyStreamsAreExact) {
    const LatencySamplingConfig cfg;
    const std::vector<std::uint64_t> short_stream{5, 9, 1, 7};
    const auto short_set = stride_plus_top_samples(short_stream, cfg);
    EXPECT_EQ(short_set.values, short_stream);

    const std::vector<std::uint64_t> empty;
    const auto empty_set = stride_plus_top_samples(empty, cfg);
    EXPECT_TRUE(empty_set.values.empty());
}

}  // namespace
}  // namespace lowlatency
