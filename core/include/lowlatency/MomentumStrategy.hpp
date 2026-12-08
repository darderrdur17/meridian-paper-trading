#pragma once

#include <cstddef>
#include <deque>
#include <string_view>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

// Directional strategy on a trade tape. It crosses the spread at the printed
// price and pays the taker fee, so its fills and PnL are conservative.
struct MomentumConfig {
    std::size_t window = 20;
    double qty = 0.01;
    // Binance Spot VIP0 with BNB discount. Was 1.0 bps, which understated the
    // real cost by roughly 7.5 times.
    double fee_bps = 7.5;
};

class MomentumStrategy {
public:
    explicit MomentumStrategy(MomentumConfig cfg = {}) noexcept;

    void on_trade(const TradeEvent& event, const OrderBook& book);
    void on_end(double price) noexcept;
    std::string_view name() const noexcept { return "momentum"; }
    void reset() noexcept;
    StrategyMetrics metrics() const noexcept;
    StrategySnapshot snapshot(std::uint64_t event_index) const noexcept;
    const MomentumConfig& config() const noexcept { return cfg_; }

private:
    void execute(double delta, double price) noexcept;
    void mark_equity(double price) noexcept;

    MomentumConfig cfg_;
    std::deque<double> prices_;
    int target_ = 0;
    double position_ = 0.0;
    double cash_ = 0.0;
    double fees_ = 0.0;
    double peak_equity_ = 0.0;
    double max_drawdown_ = 0.0;
    double last_price_ = 0.0;
    double simple_mean_ = 0.0;
    std::uint64_t event_index_ = 0;
    std::uint64_t fills_ = 0;
    std::uint64_t buy_fills_ = 0;
    std::uint64_t sell_fills_ = 0;
    std::vector<double> equity_curve_;
};

static_assert(StrategyHook<MomentumStrategy>);

}  // namespace lowlatency
