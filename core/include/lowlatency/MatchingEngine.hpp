#pragma once

#include <utility>

#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {

template <StrategyHook StrategyT = NullStrategy>
class MatchingEngine {
public:
    MatchingEngine(OrderBook& book, const LiquidityModel& model,
                   StrategyT strategy = StrategyT{})
        : book_(book), model_(model), strategy_(std::move(strategy)) {}

    void apply(const TradeEvent& event) {
        model_.on_trade(book_, event);
        strategy_.on_trade(event, book_);
    }

    const OrderBook& book() const noexcept { return book_; }
    StrategyT& strategy() noexcept { return strategy_; }

private:
    OrderBook& book_;
    const LiquidityModel& model_;
    StrategyT strategy_;
};

}  // namespace lowlatency
