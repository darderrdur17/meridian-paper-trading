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
    double qty = 0.001;
};

// Cross-sectional mean reversion on the log price ratio of two symbols.
// Position +1 means long A and short B. Position -1 means the reverse.
class PairsStrategy {
public:
    explicit PairsStrategy(PairsConfig cfg = {}, std::string symbol_a = "A",
                           std::string symbol_b = "B");

    void on_trade(const std::string& symbol, const TradeEvent& event);
    StrategyMetrics metrics() const noexcept;
    int position() const noexcept { return position_; }
    const std::string& symbol_a() const noexcept { return symbol_a_; }
    const std::string& symbol_b() const noexcept { return symbol_b_; }
    void reset() noexcept;

private:
    PairsConfig cfg_;
    std::string symbol_a_;
    std::string symbol_b_;
    std::unordered_map<std::string, std::deque<double>> prices_;
    int position_ = 0;
    double entry_ratio_ = 0.0;
    double last_ratio_ = 0.0;
    double realized_pnl_ = 0.0;
    std::uint64_t events_ = 0;
    std::uint64_t entries_ = 0;
    std::uint64_t exits_ = 0;
    std::vector<double> equity_curve_;
};

}  // namespace lowlatency
