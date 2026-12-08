#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lowlatency {

enum class Side : std::uint8_t { Buy = 0, Sell = 1 };

enum class FairValueSource : std::uint8_t {
    L2Microprice = 0,
    L2Mid = 1,
    TradeEwma = 2
};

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

struct StrategySnapshot {
    std::uint64_t event_index = 0;
    double fair_value = 0.0;
    double bid_quote = 0.0;
    double ask_quote = 0.0;
    double inventory = 0.0;
    double equity = 0.0;
    double ofi = 0.0;
    double sigma = 0.0;
    double queue_ahead_bid = 0.0;
    double queue_ahead_ask = 0.0;
    double markout_avg = 0.0;
};

struct LatencyStats {
    std::uint64_t count = 0;
    std::uint64_t min_ns = 0;
    std::uint64_t median_ns = 0;
    std::uint64_t p95_ns = 0;
    std::uint64_t p99_ns = 0;
    std::uint64_t max_ns = 0;
};

struct StrategyMetrics {
    std::string name = "none";
    std::uint64_t fills = 0;
    std::uint64_t buy_fills = 0;
    std::uint64_t sell_fills = 0;
    double gross_pnl = 0.0;
    double fees = 0.0;
    double maker_fees = 0.0;
    double taker_fees = 0.0;
    double net_pnl = 0.0;
    double final_inventory = 0.0;
    double max_abs_inventory = 0.0;
    double max_drawdown = 0.0;
    double sharpe_event_scaled = 0.0;
    double adverse_selection_cost = 0.0;
    double on_trade_total_ns = 0.0;
    std::uint64_t on_trade_calls = 0;
    std::uint64_t suppressed_fills = 0;
    double final_sigma = 0.0;
    double final_ofi = 0.0;
    double markout_avg = 0.0;
    std::uint64_t quote_saturation_events = 0;
    bool halted = false;
};

struct InputValidationStats {
    std::uint64_t duplicate_trade_ids = 0;
    std::uint64_t out_of_order_ids = 0;
    std::uint64_t out_of_order_timestamps = 0;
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
    std::size_t ring_capacity = 0;
    std::string strategy_name = "none";
    InputValidationStats validation;
};

struct MarketMakingConfig {
    double alpha = 0.02;
    double gamma = 0.10;
    double half_spread_ticks = 1.0;
    double inventory_skew_ticks = 0.50;
    double max_inventory = 0.50;
    // Notional cap on inventory in quote currency. max_inventory is expressed
    // in base units and was calibrated for 0.5 BTC, so on a cheaper instrument
    // it becomes a meaningless position size. When this is positive the
    // effective cap is the tighter of the two. Zero disables it, which
    // preserves the original BTC-only behaviour.
    double max_inventory_notional = 0.0;
    // Fee defaults model Binance Spot VIP0 with the 25 percent BNB discount:
    // maker 7.5 bps, taker 10.0 bps. Earlier revisions used 0.5 bps, which is
    // roughly 15 times below the cheapest realistic retail rate and made every
    // result look better than it was. Override these per venue and tier.
    double fee_bps = 7.50;
    double taker_fee_bps = 10.00;
    // Extra slippage applied to forced closes. A market order crossing the
    // spread pays the half spread plus impact, so closing at the touch alone
    // understates the cost of flattening inventory.
    double slippage_bps = 2.00;

    // Avellaneda-Stoikov parameters. kappa is calibrated so that the
    // log1p(gamma/kappa)/gamma term is a few ticks at BTC-scale prices.
    double sigma_window = 50.0;
    double kappa = 50.0;
    double time_horizon = 1.0;
    double max_half_spread_ticks = 25.0;
    // The A-S log term log1p(gamma/kappa)/gamma is an absolute price quantity
    // whose scale depends on kappa, which has units of 1/price. kappa was
    // calibrated at BTC-scale prices, so on a sub-dollar instrument the term
    // becomes a large fraction of price and saturates the quote cap on every
    // event. The term is rescaled by fair_value / as_price_reference so it
    // stays a few ticks at any price level. The default preserves the original
    // BTC calibration exactly.
    double as_price_reference = 47000.0;
    FairValueSource fair_value_source = FairValueSource::L2Microprice;

    // Queue position and order-flow imbalance.
    bool queue_position_enabled = true;
    double queue_ahead_weight = 1.0;
    double ofi_weight = 0.20;
    double ofi_window = 50.0;

    // Volatility adaptation.
    double vol_weight = 0.50;
    double vol_multiplier = 2.0;

    // Adverse-selection markout filter.
    std::size_t markout_events = 5;
    double markout_threshold_ticks = 2.0;
    std::size_t markout_cooldown_events = 50;

    // Inventory budget and kill switch.
    double drawdown_limit = 50.0;
    bool dynamic_inventory_budget = true;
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
    std::string_view name() const noexcept { return "none"; }
    void reset() noexcept {}
    StrategyMetrics metrics() const noexcept { return StrategyMetrics{}; }
};

// Default tick size for BTCUSDT-style instruments. A run may target an
// instrument with a different tick: call set_tick_size() before it starts.
// Everything that converts between price and ticks reads the current value, so
// a wide-tick instrument is modelled on its own grid instead of being
// collapsed onto a 0.01 grid, which would make its spread meaningless.
constexpr double kTickSize = 0.01;
constexpr double kSizeScale = 1.0e8;

inline double& tick_size_ref() noexcept {
    static double value = kTickSize;
    return value;
}

inline double tick_size() noexcept { return tick_size_ref(); }

inline void set_tick_size(double value) noexcept {
    if (value > 0.0) {
        tick_size_ref() = value;
    }
}

inline std::int64_t to_ticks(double price) noexcept {
    return std::llround(price / tick_size());
}

inline double from_ticks(std::int64_t ticks) noexcept {
    return static_cast<double>(ticks) * tick_size();
}

inline std::int64_t to_scaled_size(double qty) noexcept {
    return std::max<std::int64_t>(1, std::llround(qty * kSizeScale));
}

inline double from_scaled_size(std::int64_t scaled) noexcept {
    return static_cast<double>(scaled) / kSizeScale;
}

}  // namespace lowlatency
