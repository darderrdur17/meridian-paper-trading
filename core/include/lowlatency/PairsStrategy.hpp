#pragma once

#include <cstddef>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

struct PairsConfig {
    std::size_t window = 20;
    double entry_z = 2.0;
    double exit_z = 0.5;
    // Dollar exposure per leg at entry. The pair is dollar-neutral, so the
    // leg quantities are notional / price for each symbol.
    double notional = 100.0;
    double fee_bps = 1.0;
};

// Cross-sectional mean reversion on the log price ratio of two symbols.
// Position +1 means long A and short B. Position -1 means the reverse.
class PairsStrategy {
public:
    explicit PairsStrategy(PairsConfig cfg = {}, std::string symbol_a = "A",
                           std::string symbol_b = "B");

    void on_trade(const std::string& symbol, const TradeEvent& event);
    void on_end(double price) noexcept;
    StrategyMetrics metrics() const noexcept;
    StrategySnapshot snapshot(std::uint64_t event_index) const noexcept;
    int position() const noexcept { return position_; }
    const std::string& symbol_a() const noexcept { return symbol_a_; }
    const std::string& symbol_b() const noexcept { return symbol_b_; }
    void reset() noexcept;

private:
    void close_position(double pa, double pb) noexcept;
    double unrealized(double pa, double pb) const noexcept;
    void mark_equity(double pa, double pb) noexcept;

    PairsConfig cfg_;
    std::string symbol_a_;
    std::string symbol_b_;
    std::unordered_map<std::string, std::deque<double>> prices_;
    int position_ = 0;
    double entry_pa_ = 0.0;
    double entry_pb_ = 0.0;
    double qty_a_ = 0.0;
    double qty_b_ = 0.0;
    double last_pa_ = 0.0;
    double last_pb_ = 0.0;
    double last_ratio_ = 0.0;
    double realized_pnl_ = 0.0;
    double fees_ = 0.0;
    double peak_equity_ = 0.0;
    double max_drawdown_ = 0.0;
    std::uint64_t events_ = 0;
    std::uint64_t entries_ = 0;
    std::uint64_t exits_ = 0;
    std::vector<double> equity_curve_;
};

}  // namespace lowlatency
