#pragma once

#include <cstddef>
#include <deque>
#include <string_view>

#include <lowlatency/types.hpp>

namespace lowlatency {

class MomentumStrategy {
public:
    explicit MomentumStrategy(std::size_t window = 20) : window_(window == 0 ? 1 : window) {}
    void on_trade(const TradeEvent& event, const OrderBook& book);
    std::string_view name() const noexcept { return "momentum"; }
    int position() const noexcept { return position_; }
    void reset() noexcept;
    StrategyMetrics metrics() const noexcept;

private:
    std::size_t window_;
    std::deque<double> prices_;
    int position_ = 0;
};

static_assert(StrategyHook<MomentumStrategy>);

}  // namespace lowlatency
