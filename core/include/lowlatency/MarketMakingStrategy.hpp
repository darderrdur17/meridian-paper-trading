#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

class OrderBook;

// Stream-safe market maker. Fills are simulated at our own quote when an
// aggressive trade crosses it. The book is the reconstructed L2 book, so all
// results are simulated and disclosed as such.
class MarketMakingStrategy {
public:
    explicit MarketMakingStrategy(MarketMakingConfig cfg = {}) noexcept;

    void on_trade(const TradeEvent& event, const OrderBook& book);
    std::string_view name() const noexcept { return "market-maker"; }
    void reset() noexcept;
    StrategyMetrics metrics() const noexcept;
    StrategySnapshot snapshot(std::uint64_t event_index) const noexcept;
    const MarketMakingConfig& config() const noexcept { return cfg_; }

private:
    MarketMakingConfig cfg_;
    bool seeded_ = false;
    double fair_ = 0.0;
    double last_mid_ = 0.0;
    double inventory_ = 0.0;
    double cash_ = 0.0;
    double peak_equity_ = 0.0;
    double max_drawdown_ = 0.0;
    double max_abs_inventory_ = 0.0;
    double gross_pnl_ = 0.0;
    double fees_ = 0.0;
    double adverse_selection_ = 0.0;
    double on_trade_total_ns_ = 0.0;
    std::uint64_t on_trade_calls_ = 0;
    std::uint64_t fills_ = 0;
    std::uint64_t buy_fills_ = 0;
    std::uint64_t sell_fills_ = 0;
    std::int64_t bid_quote_ticks_ = 0;
    std::int64_t ask_quote_ticks_ = 0;
    std::vector<double> equity_curve_;
};

static_assert(StrategyHook<MarketMakingStrategy>);

}  // namespace lowlatency
