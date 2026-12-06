#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lowlatency {

enum class Side : std::uint8_t { Buy = 0, Sell = 1 };

// Decoded row from the Binance trade CSV.
struct TradeEvent {
    std::uint64_t trade_id = 0;
    double price = 0.0;
    double qty = 0.0;
    double quote_qty = 0.0;
    std::int64_t timestamp_ms = 0;
    bool is_buyer_maker = false;
    bool is_best_match = false;
};

// Internal book level. Integers make hashing deterministic.
struct InternalLevel {
    std::int64_t price_ticks = 0;
    std::int64_t size_scaled = 0;
};

// Public presentation level used by snapshots and the dashboard.
struct BookLevel {
    double price = 0.0;
    double size = 0.0;
    double cumulative = 0.0;
    Side side = Side::Buy;
};

struct BookSnapshot {
    std::uint64_t event_index = 0;
    std::int64_t timestamp_ms = 0;
    std::vector<BookLevel> bids;
    std::vector<BookLevel> asks;
    double mid = 0.0;
    double spread = 0.0;
};

struct LatencyStats {
    std::uint64_t count = 0;
    std::uint64_t min_ns = 0;
    std::uint64_t median_ns = 0;
    std::uint64_t p95_ns = 0;
    std::uint64_t p99_ns = 0;
    std::uint64_t max_ns = 0;
};

struct RunMetrics {
    std::string input_path;
    std::uint64_t events_processed = 0;
    std::uint64_t malformed_rows = 0;
    std::uint64_t seed = 0;
    std::size_t book_levels = 0;
    double wall_clock_ms = 0.0;
    double throughput_events_per_s = 0.0;
    LatencyStats latency;
    std::uint64_t book_state_hash = 0;
};

class OrderBook;

template <typename S>
concept StrategyHook = requires(S& s, const TradeEvent& e, const OrderBook& b) {
    { s.on_trade(e, b) } -> std::same_as<void>;
    { s.name() } -> std::convertible_to<std::string_view>;
};

class NullStrategy {
public:
    void on_trade(const TradeEvent&, const OrderBook&) noexcept {}
    std::string_view name() const noexcept { return "null"; }
};

constexpr double kTickSize = 0.01;
constexpr double kSizeScale = 1.0e8;

inline std::int64_t to_ticks(double price) noexcept {
    return std::llround(price / kTickSize);
}

inline double from_ticks(std::int64_t ticks) noexcept {
    return static_cast<double>(ticks) * kTickSize;
}

inline std::int64_t to_scaled_size(double qty) noexcept {
    return std::max<std::int64_t>(1, std::llround(qty * kSizeScale));
}

inline double from_scaled_size(std::int64_t scaled) noexcept {
    return static_cast<double>(scaled) / kSizeScale;
}

}  // namespace lowlatency
