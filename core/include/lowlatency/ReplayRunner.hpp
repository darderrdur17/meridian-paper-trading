#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

struct ReplayConfig {
    std::string input_path;
    std::uint64_t seed = 42;
    std::size_t max_events = 0;
    std::size_t book_levels = 10;
    std::size_t ring_capacity = 65536;
    std::size_t snapshot_count = 1000;
    std::string metrics_output;
    std::string snapshots_output;
    std::string log_level = "info";
    int sample_seconds = 0;
    std::string strategy = "none";
    MarketMakingConfig mm_config;
    std::string l2_depth_path;
    // Price increment of the instrument being replayed. Defaults to the
    // BTCUSDT grid; set it before a run on a wide-tick instrument.
    double tick_size = 0.01;
};

struct ReplayResult {
    RunMetrics metrics;
    std::vector<BookSnapshot> snapshots;
    std::vector<std::uint64_t> latency_samples_ns;
    std::vector<StrategySnapshot> strategy_snapshots;
    std::vector<std::uint64_t> latency_histogram;
    std::uint64_t latency_sample_stride = 1;
    StrategyMetrics strategy_metrics;
    int exit_code = 0;
};

class ReplayRunner {
public:
    explicit ReplayRunner(ReplayConfig cfg) : cfg_(std::move(cfg)) {}

    template <StrategyHook StrategyT = NullStrategy>
    ReplayResult run(StrategyT strategy = StrategyT{});

private:
    template <StrategyHook StrategyT>
    ReplayResult run_once(StrategyT& strategy);

    template <std::size_t Capacity, StrategyHook StrategyT>
    ReplayResult run_with_capacity(StrategyT& strategy);

    ReplayConfig cfg_;
};

}  // namespace lowlatency
