#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string_view>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

class OrderBook;

struct PendingMarkout {
    std::uint64_t due_event = 0;
    double price = 0.0;
    double qty = 0.0;
    Side side = Side::Buy;
};

// Stream-safe market maker with Avellaneda-Stoikov quoting, queue position,
// order-flow imbalance, volatility adaptation, markout filtering and dynamic
// inventory budgeting. Fills are simulated on a reconstructed book, so all
// results are disclosed as simulated.
class MarketMakingStrategy {
public:
    explicit MarketMakingStrategy(MarketMakingConfig cfg = {}) noexcept;

    void on_trade(const TradeEvent& event, const OrderBook& book);
    void on_end(double price) noexcept;
    std::string_view name() const noexcept { return "market-maker"; }
    void reset() noexcept;
    StrategyMetrics metrics() const noexcept;
    StrategySnapshot snapshot(std::uint64_t event_index) const noexcept;
    const MarketMakingConfig& config() const noexcept { return cfg_; }

private:
    void update_signals(const TradeEvent& event, const OrderBook& book);
    void process_markouts(double mid);
    std::int64_t queue_ahead_at(const OrderBook& book, Side side,
                                std::int64_t price_ticks) const noexcept;

    MarketMakingConfig cfg_;
    bool seeded_ = false;
    bool halted_ = false;
    double fair_ = 0.0;
    double last_price_ = 0.0;
    double last_mid_ = 0.0;
    double ofi_ewma_ = 0.0;
    double return_variance_ = 0.0;
    double sigma_ = 0.0;
    double inventory_ = 0.0;
    double cash_ = 0.0;
    double peak_equity_ = 0.0;
    double max_drawdown_ = 0.0;
    double max_abs_inventory_ = 0.0;
    double gross_pnl_ = 0.0;
    double fees_ = 0.0;
    double taker_fees_ = 0.0;
    double adverse_selection_ = 0.0;
    double on_trade_total_ns_ = 0.0;
    std::uint64_t on_trade_calls_ = 0;
    std::uint64_t fills_ = 0;
    std::uint64_t buy_fills_ = 0;
    std::uint64_t sell_fills_ = 0;
    std::uint64_t suppressed_fills_ = 0;
    std::uint64_t quote_saturation_events_ = 0;
    std::uint64_t event_index_ = 0;
    std::uint64_t cooldown_until_event_ = 0;
    double markout_sum_ = 0.0;
    double markout_qty_ = 0.0;
    std::int64_t bid_quote_ticks_ = 0;
    std::int64_t ask_quote_ticks_ = 0;
    std::int64_t queue_ahead_bid_ = 0;
    std::int64_t queue_ahead_ask_ = 0;
    std::deque<PendingMarkout> pending_markouts_;
    std::vector<double> equity_curve_;
};

static_assert(StrategyHook<MarketMakingStrategy>);

}  // namespace lowlatency
