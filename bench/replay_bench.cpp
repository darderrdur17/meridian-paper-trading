#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>

#include <benchmark/benchmark.h>

#include <lowlatency/ReplayRunner.hpp>
#include <lowlatency/types.hpp>

namespace {

constexpr const char* kSamplePath = "data/btcusdt_2024-01-01_sample.csv";

void replay_full(benchmark::State& state) {
    lowlatency::ReplayConfig cfg;
    cfg.input_path = kSamplePath;
    cfg.seed = 42;
    cfg.max_events = 100000;
    cfg.book_levels = 10;
    cfg.snapshot_count = 1;
    lowlatency::ReplayRunner runner(cfg);

    for (auto iteration : state) {
        (void)iteration;
        const auto result = runner.run();
        if (result.exit_code != 0) {
            state.SkipWithError("replay failed: check sample CSV path");
            return;
        }
        state.counters["median_ns_per_event"] = benchmark::Counter(
            static_cast<double>(result.metrics.latency.median_ns),
            benchmark::Counter::kAvgIterations);
        state.counters["p99_ns_per_event"] = benchmark::Counter(
            static_cast<double>(result.metrics.latency.p99_ns),
            benchmark::Counter::kAvgIterations);
        state.counters["events_processed"] = benchmark::Counter(
            static_cast<double>(result.metrics.events_processed),
            benchmark::Counter::kAvgIterations);
    }
}

BENCHMARK(replay_full)->Iterations(1)->Unit(benchmark::kMillisecond);

}  // namespace

BENCHMARK_MAIN();
