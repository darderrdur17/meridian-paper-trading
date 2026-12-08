#include <lowlatency/MomentumStrategy.hpp>

#include <algorithm>
#include <cmath>

#include <lowlatency/OrderBook.hpp>

namespace lowlatency {

MomentumStrategy::MomentumStrategy(MomentumConfig cfg) noexcept
    : cfg_(cfg) {}

void MomentumStrategy::reset() noexcept {
    prices_.clear();
    target_ = 0;
    position_ = 0.0;
    cash_ = 0.0;
    fees_ = 0.0;
    peak_equity_ = 0.0;
    max_drawdown_ = 0.0;
    last_price_ = 0.0;
    simple_mean_ = 0.0;
    event_index_ = 0;
    fills_ = 0;
    buy_fills_ = 0;
    sell_fills_ = 0;
    equity_curve_.clear();
}

void MomentumStrategy::execute(double delta, double price) noexcept {
    if (std::fabs(delta) <= 1e-12 || price <= 0.0) {
        return;
    }
    const double fee = std::fabs(delta) * price * cfg_.fee_bps / 10000.0;
    cash_ -= delta * price + fee;
    position_ += delta;
    fees_ += fee;
    ++fills_;
    if (delta > 0.0) {
        ++buy_fills_;
    } else {
        ++sell_fills_;
    }
}

void MomentumStrategy::mark_equity(double price) noexcept {
    const double equity = cash_ + position_ * price;
    equity_curve_.push_back(equity);
    peak_equity_ = std::max(peak_equity_, equity);
    max_drawdown_ = std::max(max_drawdown_, peak_equity_ - equity);
}

void MomentumStrategy::on_trade(const TradeEvent& event, const OrderBook& book) {
    (void)book;
    ++event_index_;
    last_price_ = event.price;
    prices_.push_back(event.price);
    if (prices_.size() > cfg_.window) {
        prices_.pop_front();
    }
    if (prices_.size() < cfg_.window) {
        mark_equity(last_price_);
        return;
    }

    double sum = 0.0;
    for (const double price : prices_) {
        sum += price;
    }
    simple_mean_ = sum / static_cast<double>(prices_.size());
    target_ = event.price > simple_mean_ ? 1 : (event.price < simple_mean_ ? -1 : 0);

    const double desired = static_cast<double>(target_) * cfg_.qty;
    execute(desired - position_, event.price);
    mark_equity(last_price_);
}

void MomentumStrategy::on_end(double price) noexcept {
    const double close_price = price > 0.0 ? price : last_price_;
    if (close_price > 0.0) {
        execute(-position_, close_price);
        mark_equity(close_price);
    }
}

StrategyMetrics MomentumStrategy::metrics() const noexcept {
    StrategyMetrics out;
    out.name = "momentum";
    out.fills = fills_;
    out.buy_fills = buy_fills_;
    out.sell_fills = sell_fills_;
    out.taker_fees = fees_;
    out.fees = fees_;
    out.maker_fees = 0.0;
    out.net_pnl = cash_ + position_ * last_price_;
    out.gross_pnl = out.net_pnl + fees_;
    out.final_inventory = position_;
    out.max_abs_inventory = std::fabs(position_);
    out.max_drawdown = max_drawdown_;
    out.on_trade_calls = event_index_;

    if (equity_curve_.size() > 1) {
        double sum = 0.0;
        for (std::size_t i = 1; i < equity_curve_.size(); ++i) {
            sum += equity_curve_[i] - equity_curve_[i - 1];
        }
        const double mean = sum / static_cast<double>(equity_curve_.size() - 1);
        double variance = 0.0;
        for (std::size_t i = 1; i < equity_curve_.size(); ++i) {
            const double diff = (equity_curve_[i] - equity_curve_[i - 1]) - mean;
            variance += diff * diff;
        }
        variance /= static_cast<double>(equity_curve_.size() - 1);
        const double sd = std::sqrt(variance);
        if (sd > 0.0) {
            out.sharpe_event_scaled = mean / sd
                * std::sqrt(static_cast<double>(equity_curve_.size() - 1));
        }
    }
    return out;
}

StrategySnapshot MomentumStrategy::snapshot(std::uint64_t event_index) const noexcept {
    StrategySnapshot out;
    out.event_index = event_index;
    out.fair_value = simple_mean_;
    out.bid_quote = last_price_;
    out.ask_quote = last_price_;
    out.inventory = position_;
    out.equity = cash_ + position_ * last_price_;
    return out;
}

}  // namespace lowlatency
