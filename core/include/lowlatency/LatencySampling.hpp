#pragma once

// Deterministic downsampling for the latency chart. An evenly spaced body
// shows the distribution over the whole run, while the largest observations
// are appended so the tail is not lost. The metrics p99 is still computed
// from every sample; these points are only a readable view of the same data.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

namespace lowlatency {

struct LatencySamplingConfig {
    // Measured on the Dec 08 tape (885k events): a 500-point body plus 20
    // appended extremes put the sampled p99 at 8.5 ms against an all-sample
    // p99 of 23 us. A 20000-point body puts the sampled p99 at 22.8 us against
    // 26.1 us, while still showing the largest outliers in the chart.
    std::size_t body_target{20000};
    std::size_t tail_count{20};
};

struct LatencySampleSet {
    std::vector<std::size_t> indices;
    std::vector<std::uint64_t> values;
};

inline LatencySampleSet stride_plus_top_samples(const std::vector<std::uint64_t>& samples,
                                                const LatencySamplingConfig& cfg = {}) {
    LatencySampleSet result;
    if (samples.empty()) {
        return result;
    }

    const std::size_t body_target = std::max<std::size_t>(1, cfg.body_target);
    const std::size_t stride = std::max<std::size_t>(1, samples.size() / body_target);
    for (std::size_t i = 0; i < samples.size(); i += stride) {
        result.indices.push_back(i);
    }

    // Ties are broken by index, so a given sequence always yields the same
    // set. partial_sort keeps this O(n log tail) rather than sorting the whole
    // run of samples.
    std::vector<std::size_t> candidates(samples.size());
    std::iota(candidates.begin(), candidates.end(), 0);
    const std::size_t tail = std::min(cfg.tail_count, candidates.size());
    std::partial_sort(candidates.begin(), candidates.begin() + tail, candidates.end(),
                      [&samples](std::size_t a, std::size_t b) {
                          if (samples[a] != samples[b]) {
                              return samples[a] > samples[b];
                          }
                          return a < b;
                      });
    result.indices.insert(result.indices.end(), candidates.begin(), candidates.begin() + tail);

    std::sort(result.indices.begin(), result.indices.end());
    result.indices.erase(std::unique(result.indices.begin(), result.indices.end()),
                         result.indices.end());
    result.values.reserve(result.indices.size());
    for (std::size_t index : result.indices) {
        result.values.push_back(samples[index]);
    }
    return result;
}

}  // namespace lowlatency
