#include <lowlatency/MarketMakingStrategy.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

#include <lowlatency/OrderBook.hpp>

namespace lowlatency {

MarketMakingStrategy::MarketMakingStrategy(MarketMakingConfig cfg) noexcept
    : cfg_(cfg) {}

void MarketMakingStrategy::reset() noexcept {
    seeded_ = false;
    fair_ = 0.0;
    last_mid_ = 0.0;
    inventory_ = 0.0;
    cash_ = 0.0;
    peak_equity_ = 0.0;
    max_drawdown_ = 0.0;
    max_abs_inventory_ = 0.0;
    gross_pnl_ = 0.0;
    fees_ = 0.0;
    adverse_selection_ = 0.0;
    on_trade_total_ns_ = 0.0;
    on_trade_calls_ = 0;
    fills_ = 0;
    buy_fills_ = 0;
    sell_fills_ = 0;
    bid_quote_ticks_ = 0;
    ask_quote_ticks_ = 0;
    equity_curve_.clear();
}

void MarketMakingStrategy::on_trade(const TradeEvent& event, const OrderBook& book) {
    const auto t0 = std::chrono::steady_clock::now();
    ++on_trade_calls_;

    if (!seeded_) {
        fair_ = event.price;
        seeded_ = true;
    }
    fair_ = cfg_.alpha * event.price + (1.0 - cfg_.alpha) * fair_;
    last_mid_ = book.mid() > 0.0 ? book.mid() : fair_;

    // Reservation price shifts against inventory. The penalty is expressed in
    // dollars per BTC of inventory at the configured risk aversion, which is
    // about one tick for the default 0.10 gamma and 0.10 BTC inventory.
    const double reservation = fair_ - cfg_.gamma * inventory_;
    const std::int64_t reservation_ticks = to_ticks(reservation);
    const double half = std::clamp(
        cfg_.half_spread_ticks + cfg_.inventory_skew_ticks * std::fabs(inventory_),
        1.0, 50.0);
    const std::int64_t half_ticks = std::llround(half);
    bid_quote_ticks_ = reservation_ticks - half_ticks;
    ask_quote_ticks_ = reservation_ticks + half_ticks;

    const std::int64_t trade_ticks = to_ticks(event.price);
    const double qty = std::max(0.0, event.qty);

    if (event.is_buyer_maker && trade_ticks >= bid_quote_ticks_
        && inventory_ < cfg_.max_inventory) {
        const double allowed = std::min(qty, cfg_.max_inventory - inventory_);
        if (allowed > 0.0) {
            const double fill_price = from_ticks(bid_quote_ticks_);
            const double fee = fill_price * allowed * cfg_.fee_bps / 10000.0;
            const double realized = (last_mid_ - fill_price) * allowed;
            cash_ -= fill_price * allowed + fee;
            inventory_ += allowed;
            fees_ += fee;
            gross_pnl_ += realized;
            adverse_selection_ -= realized;
            ++fills_;
            ++buy_fills_;
        }
    } else if (!event.is_buyer_maker && trade_ticks <= ask_quote_ticks_
               && inventory_ > -cfg_.max_inventory) {
        const double allowed = std::min(qty, cfg_.max_inventory + inventory_);
        if (allowed > 0.0) {
            const double fill_price = from_ticks(ask_quote_ticks_);
            const double fee = fill_price * allowed * cfg_.fee_bps / 10000.0;
            const double realized = (fill_price - last_mid_) * allowed;
            cash_ += fill_price * allowed - fee;
            inventory_ -= allowed;
            fees_ += fee;
            gross_pnl_ += realized;
            adverse_selection_ -= realized;
            ++fills_;
            ++sell_fills_;
        }
    }

    max_abs_inventory_ = std::max(max_abs_inventory_, std::fabs(inventory_));
    const double equity = cash_ + inventory_ * last_mid_;
    equity_curve_.push_back(equity);
    peak_equity_ = std::max(peak_equity_, equity);
    max_drawdown_ = std::max(max_drawdown_, peak_equity_ - equity);

    const auto t1 = std::chrono::steady_clock::now();
    on_trade_total_ns_ += static_cast<double>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
}

StrategyMetrics MarketMakingStrategy::metrics() const noexcept {
    StrategyMetrics out;
    out.name = "market-maker";
    out.fills = fills_;
    out.buy_fills = buy_fills_;
    out.sell_fills = sell_fills_;
    out.fees = fees_;
    out.net_pnl = cash_ + inventory_ * last_mid_;
    out.gross_pnl = out.net_pnl + fees_;
    out.final_inventory = inventory_;
    out.max_abs_inventory = max_abs_inventory_;
    out.max_drawdown = max_drawdown_;
    out.adverse_selection_cost = adverse_selection_;
    out.on_trade_total_ns = on_trade_total_ns_;
    out.on_trade_calls = on_trade_calls_;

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

StrategySnapshot MarketMakingStrategy::snapshot(std::uint64_t event_index) const noexcept {
    StrategySnapshot out;
    out.event_index = event_index;
    out.fair_value = fair_;
    out.bid_quote = from_ticks(bid_quote_ticks_);
    out.ask_quote = from_ticks(ask_quote_ticks_);
    out.inventory = inventory_;
    out.equity = cash_ + inventory_ * last_mid_;
    return out;
}

}  // namespace lowlatency
