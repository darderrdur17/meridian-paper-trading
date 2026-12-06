#include <lowlatency/LatencyRecorder.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lowlatency {

void LatencyRecorder::reserve(std::size_t n) { samples_.reserve(n); }

void LatencyRecorder::record(std::uint64_t latency_ns) noexcept {
    samples_.push_back(latency_ns);
}

LatencyStats LatencyRecorder::stats() const {
    LatencyStats result;
    const std::size_t n = samples_.size();
    if (n == 0) {
        return result;
    }
    std::vector<std::uint64_t> sorted = samples_;
    std::sort(sorted.begin(), sorted.end());
    const auto percentile = [&](double p) {
        const double raw = std::ceil(p * static_cast<double>(n) / 100.0) - 1.0;
        const std::size_t index = std::min(
            n - 1,
            static_cast<std::size_t>(std::max(0.0, raw)));
        return sorted[index];
    };
    result.count = static_cast<std::uint64_t>(n);
    result.min_ns = sorted.front();
    result.median_ns = percentile(50.0);
    result.p95_ns = percentile(95.0);
    result.p99_ns = percentile(99.0);
    result.max_ns = sorted.back();
    return result;
}

void LatencyRecorder::clear() noexcept { samples_.clear(); }

}  // namespace lowlatency
