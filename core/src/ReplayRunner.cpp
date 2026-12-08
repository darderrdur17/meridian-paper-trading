#include <lowlatency/ReplayRunner.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include <lowlatency/CsvTradeSource.hpp>
#include <lowlatency/L2DepthSource.hpp>
#include <lowlatency/LatencyRecorder.hpp>
#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/MarketMakingStrategy.hpp>
#include <lowlatency/MatchingEngine.hpp>
#include <lowlatency/MomentumStrategy.hpp>
#include <lowlatency/MetricsJsonWriter.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/SpscRingBuffer.hpp>

namespace lowlatency {

namespace {

// Reads the first valid CSV row to seed the resting book. The row is replayed
// again from a fresh stream by the producer, so it is counted exactly once.
bool read_reference(const std::string& path, TradeEvent& first) {
    std::ifstream input(path);
    if (!input.is_open()) {
        return false;
    }
    CsvTradeSource source(path, 1);
    std::atomic<bool> stop{false};
    SpscRingBuffer<TradeEvent, 65536> ring;
    const auto result = source.produce(ring, stop);
    if (result.rows_emitted == 0) {
        return false;
    }
    return ring.try_pop(first);
}

std::size_t count_rows(const std::string& path) {
    std::ifstream input(path);
    std::string line;
    std::size_t rows = 0;
    while (std::getline(input, line)) {
        if (!line.empty()) {
            ++rows;
        }
    }
    return rows;
}

std::size_t normalize_capacity(std::size_t requested) {
    constexpr std::array<std::size_t, 6> supported = {
        4096, 8192, 16384, 32768, 65536, 131072
    };
    for (const std::size_t capacity : supported) {
        if (requested <= capacity) {
            return capacity;
        }
    }
    return supported.back();
}

std::vector<std::uint64_t> build_histogram(const std::vector<std::uint64_t>& samples) {
    std::vector<std::uint64_t> buckets(16, 0);
    for (const std::uint64_t value : samples) {
        std::size_t index = 0;
        std::uint64_t scaled = value;
        while (scaled > 1 && index + 1 < buckets.size()) {
            scaled >>= 1;
            ++index;
        }
        ++buckets[index];
    }
    return buckets;
}

}  // namespace

template <std::size_t Capacity, StrategyHook StrategyT>
ReplayResult ReplayRunner::run_with_capacity(StrategyT& strategy) {
    ReplayResult result;
    TradeEvent reference;
    if (!read_reference(cfg_.input_path, reference)) {
        result.exit_code = 1;
        return result;
    }

    OrderBook book(cfg_.book_levels);
    LiquidityConfig model_cfg;
    model_cfg.seed = cfg_.seed;
    model_cfg.levels_per_side = cfg_.book_levels;
    LiquidityModel model(model_cfg);
    std::optional<L2DepthSource> depth;
    if (!cfg_.l2_depth_path.empty()) {
        L2DepthSource loaded(cfg_.l2_depth_path);
        if (!loaded.load() || loaded.updates().empty()) {
            result.exit_code = 1;
            return result;
        }
        depth.emplace(std::move(loaded));
        depth->apply_up_to(book, reference.timestamp_ms);
    } else {
        model.initialize(book, to_ticks(reference.price), to_scaled_size(reference.qty));
    }

    CsvTradeSource source(cfg_.input_path, cfg_.max_events);
    std::atomic<bool> done{false};
    std::atomic<bool> stop{false};

    SpscRingBuffer<TradeEvent, Capacity> ring;
    CsvTradeSource::ParseResult parse_result;
    std::thread producer([&]() {
        parse_result = source.produce(ring, stop);
        done.store(true, std::memory_order_release);
    });

    LatencyRecorder recorder;
    const std::size_t expected = cfg_.max_events > 0 ? cfg_.max_events
                                                    : std::max<std::size_t>(1, count_rows(cfg_.input_path));
    recorder.reserve(expected);
    MatchingEngine<StrategyT> engine(book, model, strategy, !depth.has_value());

    const std::size_t stride = cfg_.snapshot_count == 0
        ? std::max<std::size_t>(1, (expected + 999) / 1000)
        : std::max<std::size_t>(1, (expected + cfg_.snapshot_count - 1) / cfg_.snapshot_count);
    result.latency_sample_stride = stride;
    result.snapshots.reserve(cfg_.snapshot_count + 1);
    result.strategy_snapshots.reserve(cfg_.snapshot_count + 1);
    result.latency_samples_ns.reserve(cfg_.snapshot_count + 1);

    const auto wall_start = std::chrono::steady_clock::now();
    std::uint64_t events_processed = 0;
    std::uint64_t last_trade_id = 0;
    double last_event_price = 0.0;
    std::int64_t last_timestamp_ms = 0;
    bool have_trade_id = false;
    bool have_timestamp = false;
    TradeEvent event;
    while (true) {
        if (ring.try_pop(event)) {
            last_event_price = event.price;
            if (have_trade_id) {
                if (event.trade_id == last_trade_id) {
                    ++result.metrics.validation.duplicate_trade_ids;
                } else if (event.trade_id < last_trade_id) {
                    ++result.metrics.validation.out_of_order_ids;
                }
                last_trade_id = std::max(last_trade_id, event.trade_id);
            } else {
                last_trade_id = event.trade_id;
                have_trade_id = true;
            }
            if (have_timestamp) {
                if (event.timestamp_ms < last_timestamp_ms) {
                    ++result.metrics.validation.out_of_order_timestamps;
                }
                last_timestamp_ms = std::max(last_timestamp_ms, event.timestamp_ms);
            } else {
                last_timestamp_ms = event.timestamp_ms;
                have_timestamp = true;
            }

            if (depth) {
                depth->apply_up_to(book, event.timestamp_ms);
            }
            const auto t0 = std::chrono::steady_clock::now();
            engine.apply(event);
            const auto t1 = std::chrono::steady_clock::now();
            const auto latency_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
            recorder.record(static_cast<std::uint64_t>(latency_ns));
            if (events_processed % stride == 0) {
                result.snapshots.push_back(book.snapshot(events_processed, event.timestamp_ms));
                result.latency_samples_ns.push_back(static_cast<std::uint64_t>(latency_ns));
                if constexpr (requires { engine.strategy().snapshot(events_processed); }) {
                    result.strategy_snapshots.push_back(engine.strategy().snapshot(events_processed));
                }
            }
            ++events_processed;
        } else if (done.load(std::memory_order_acquire)) {
            break;
        } else {
            std::this_thread::yield();
        }
    }
    const auto wall_end = std::chrono::steady_clock::now();
    producer.join();

    const double end_price = book.mid() > 0.0 ? book.mid() : last_event_price;
    if constexpr (requires { engine.strategy().on_end(end_price); }) {
        engine.strategy().on_end(end_price);
    }

    const double wall_ms = std::chrono::duration<double, std::milli>(wall_end - wall_start).count();
    const double throughput = wall_ms > 0.0
        ? static_cast<double>(events_processed) * 1000.0 / wall_ms : 0.0;

    result.metrics.input_path = cfg_.input_path;
    result.metrics.events_processed = events_processed;
    result.metrics.malformed_rows = parse_result.malformed_rows;
    result.metrics.seed = cfg_.seed;
    result.metrics.book_levels = cfg_.book_levels;
    result.metrics.wall_clock_ms = wall_ms;
    result.metrics.throughput_events_per_s = throughput;
    result.metrics.latency = recorder.stats();
    result.metrics.book_state_hash = book.hash(cfg_.seed, events_processed);
    result.metrics.ring_capacity = Capacity;
    result.metrics.strategy_name = std::string(strategy.name());
    result.latency_histogram = build_histogram(recorder.samples());
    if constexpr (requires { engine.strategy().metrics(); }) {
        result.strategy_metrics = engine.strategy().metrics();
    }
    result.exit_code = parse_result.malformed_rows > 0 ? 2 : 0;
    return result;
}

template <StrategyHook StrategyT>
ReplayResult ReplayRunner::run_once(StrategyT& strategy) {
    switch (normalize_capacity(cfg_.ring_capacity)) {
        case 4096: return run_with_capacity<4096>(strategy);
        case 8192: return run_with_capacity<8192>(strategy);
        case 16384: return run_with_capacity<16384>(strategy);
        case 32768: return run_with_capacity<32768>(strategy);
        case 131072: return run_with_capacity<131072>(strategy);
        default: return run_with_capacity<65536>(strategy);
    }
}

template <StrategyHook StrategyT>
ReplayResult ReplayRunner::run(StrategyT strategy) {
    if (cfg_.sample_seconds <= 0) {
        ReplayResult result = run_once(strategy);
        if (!cfg_.metrics_output.empty() || !cfg_.snapshots_output.empty()) {
            MetricsJsonWriter writer(cfg_.metrics_output, cfg_.snapshots_output);
            writer.write(result, cfg_);
        }
        return result;
    }

    ReplayResult result;
    const auto deadline = std::chrono::steady_clock::now() +
        std::chrono::seconds(cfg_.sample_seconds);
    do {
        if constexpr (requires { strategy.reset(); }) {
            strategy.reset();
        }
        result = run_once(strategy);
    } while (std::chrono::steady_clock::now() < deadline);
    if (!cfg_.metrics_output.empty() || !cfg_.snapshots_output.empty()) {
        MetricsJsonWriter writer(cfg_.metrics_output, cfg_.snapshots_output);
        writer.write(result, cfg_);
    }
    return result;
}

template ReplayResult ReplayRunner::run<NullStrategy>(NullStrategy);
template ReplayResult ReplayRunner::run_once<NullStrategy>(NullStrategy&);
template ReplayResult ReplayRunner::run<MomentumStrategy>(MomentumStrategy);
template ReplayResult ReplayRunner::run_once<MomentumStrategy>(MomentumStrategy&);
template ReplayResult ReplayRunner::run<MarketMakingStrategy>(MarketMakingStrategy);
template ReplayResult ReplayRunner::run_once<MarketMakingStrategy>(MarketMakingStrategy&);

}  // namespace lowlatency
