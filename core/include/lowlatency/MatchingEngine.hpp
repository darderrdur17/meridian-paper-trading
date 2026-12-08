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
                   StrategyT strategy = StrategyT{}, bool model_enabled = true)
        : book_(book), model_(model), strategy_(std::move(strategy)),
          model_enabled_(model_enabled) {}

    void apply(const TradeEvent& event) {
        if (model_enabled_) {
            model_.on_trade(book_, event);
        }
        strategy_.on_trade(event, book_);
    }

    const OrderBook& book() const noexcept { return book_; }
    StrategyT& strategy() noexcept { return strategy_; }

private:
    OrderBook& book_;
    const LiquidityModel& model_;
    StrategyT strategy_;
    bool model_enabled_ = true;
};

}  // namespace lowlatency
