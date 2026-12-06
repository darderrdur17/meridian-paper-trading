#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

class LatencyRecorder {
public:
    LatencyRecorder() = default;
    void reserve(std::size_t n);
    void record(std::uint64_t latency_ns) noexcept;
    LatencyStats stats() const;
    std::size_t count() const noexcept { return samples_.size(); }
    const std::vector<std::uint64_t>& samples() const noexcept { return samples_; }
    void clear() noexcept;

private:
    std::vector<std::uint64_t> samples_;
};

}  // namespace lowlatency
