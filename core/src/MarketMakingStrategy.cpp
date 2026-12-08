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
    halted_ = false;
    fair_ = 0.0;
    last_price_ = 0.0;
    last_mid_ = 0.0;
    ofi_ewma_ = 0.0;
    return_variance_ = 0.0;
    sigma_ = 0.0;
    inventory_ = 0.0;
    cash_ = 0.0;
    peak_equity_ = 0.0;
    max_drawdown_ = 0.0;
    max_abs_inventory_ = 0.0;
    gross_pnl_ = 0.0;
    fees_ = 0.0;
    taker_fees_ = 0.0;
    adverse_selection_ = 0.0;
    on_trade_total_ns_ = 0.0;
    on_trade_calls_ = 0;
    fills_ = 0;
    buy_fills_ = 0;
    sell_fills_ = 0;
    suppressed_fills_ = 0;
    quote_saturation_events_ = 0;
    event_index_ = 0;
    cooldown_until_event_ = 0;
    markout_sum_ = 0.0;
    markout_qty_ = 0.0;
    bid_quote_ticks_ = 0;
    ask_quote_ticks_ = 0;
    queue_ahead_bid_ = 0;
    queue_ahead_ask_ = 0;
    pending_markouts_.clear();
    equity_curve_.clear();
}

// Resting orders at better prices have priority, plus everything already at
// the same price. Book levels are sorted best first.
std::int64_t MarketMakingStrategy::queue_ahead_at(const OrderBook& book, Side side,
                                                   std::int64_t price_ticks) const noexcept {
    if (!cfg_.queue_position_enabled) {
        return 0;
    }
    const auto& levels = side == Side::Buy ? book.bids() : book.asks();
    std::int64_t total = 0;
    for (const auto& level : levels) {
        const bool ahead = side == Side::Buy
            ? level.price_ticks >= price_ticks
            : level.price_ticks <= price_ticks;
        if (!ahead) {
            break;
        }
        total += level.size_scaled;
    }
    return total;
}

void MarketMakingStrategy::update_signals(const TradeEvent& event, const OrderBook& book) {
    if (!seeded_) {
        fair_ = event.price;
        last_price_ = event.price;
        seeded_ = true;
    } else {
        const double log_return = std::log(event.price / last_price_);
        const double var_alpha = 1.0 / std::max(2.0, cfg_.sigma_window);
        return_variance_ = (1.0 - var_alpha) * return_variance_ + var_alpha * log_return * log_return;
        sigma_ = std::sqrt(return_variance_);
        last_price_ = event.price;
    }

    const double signed_qty = event.is_buyer_maker ? -event.qty : event.qty;
    const double ofi_alpha = 1.0 / std::max(2.0, cfg_.ofi_window);
    ofi_ewma_ = (1.0 - ofi_alpha) * ofi_ewma_ + ofi_alpha * signed_qty;

    double reference = event.price;
    if (cfg_.fair_value_source != FairValueSource::TradeEwma) {
        if (cfg_.fair_value_source == FairValueSource::L2Microprice) {
            const auto& bids = book.bids();
            const auto& asks = book.asks();
            if (!bids.empty() && !asks.empty()
                && bids.front().size_scaled > 0 && asks.front().size_scaled > 0) {
                const double bid_price = from_ticks(bids.front().price_ticks);
                const double ask_price = from_ticks(asks.front().price_ticks);
                const double bid_size = static_cast<double>(bids.front().size_scaled);
                const double ask_size = static_cast<double>(asks.front().size_scaled);
                reference = (bid_size * ask_price + ask_size * bid_price) / (bid_size + ask_size);
            } else if (book.mid() > 0.0) {
                reference = book.mid();
            }
        } else if (book.mid() > 0.0) {
            reference = book.mid();
        }
    }

    fair_ = cfg_.alpha * reference + (1.0 - cfg_.alpha) * fair_;
    const double ofi_norm = ofi_ewma_ / (1.0 + std::fabs(ofi_ewma_));
    const double sigma_price = sigma_ * fair_;
    fair_ += cfg_.ofi_weight * ofi_norm * sigma_price;
}

void MarketMakingStrategy::process_markouts(double mid) {
    while (!pending_markouts_.empty() && pending_markouts_.front().due_event <= event_index_) {
        const PendingMarkout item = pending_markouts_.front();
        pending_markouts_.pop_front();
        const double pnl_per_qty = item.side == Side::Buy
            ? (mid - item.price) : (item.price - mid);
        markout_sum_ += pnl_per_qty * item.qty;
        markout_qty_ += item.qty;
    }
    if (markout_qty_ > 0.0 && cooldown_until_event_ < event_index_) {
        const double avg = markout_sum_ / markout_qty_;
        if (avg < -cfg_.markout_threshold_ticks * tick_size()) {
            cooldown_until_event_ = event_index_ + cfg_.markout_cooldown_events;
        }
    }
}

void MarketMakingStrategy::on_trade(const TradeEvent& event, const OrderBook& book) {
    const auto t0 = std::chrono::steady_clock::now();
    ++on_trade_calls_;
    ++event_index_;

    update_signals(event, book);
    last_mid_ = book.mid() > 0.0 ? book.mid() : fair_;
    process_markouts(last_mid_);

    const double sigma_price = sigma_ * fair_;
    const double horizon = std::max(0.0, cfg_.time_horizon);
    const double risk_term = cfg_.gamma * inventory_ * sigma_price * sigma_price * horizon;
    const double reservation = fair_ - risk_term;

    double as_half = cfg_.gamma * sigma_price * sigma_price * horizon / 2.0;
    if (cfg_.gamma > 0.0 && cfg_.kappa > 0.0 && cfg_.as_price_reference > 0.0) {
        // Rescale the absolute log term to the instrument's price level. At the
        // reference price the factor is exactly 1.0, so BTC behaviour is
        // unchanged; on a cheaper instrument the term no longer swamps price.
        const double scale = fair_ / cfg_.as_price_reference;
        as_half += std::log1p(cfg_.gamma / cfg_.kappa) / cfg_.gamma * scale;
    }
    double queue_widen = 0.0;
    if (cfg_.queue_position_enabled) {
        const double max_queue = std::max(queue_ahead_bid_, queue_ahead_ask_);
        queue_widen = cfg_.queue_ahead_weight * tick_size()
            * std::log2(1.0 + from_scaled_size(max_queue));
    }
    const double cap = std::max(tick_size(), cfg_.max_half_spread_ticks * tick_size());
    const double raw_half = cfg_.half_spread_ticks * tick_size() + as_half + queue_widen
        + cfg_.vol_multiplier * cfg_.vol_weight * sigma_price
        + cfg_.inventory_skew_ticks * tick_size() * std::fabs(inventory_);
    if (raw_half > cap) {
        ++quote_saturation_events_;
    }
    const double half = std::clamp(raw_half, tick_size(), cap);
    const std::int64_t half_ticks = std::llround(half / tick_size());

    const std::int64_t reservation_ticks = to_ticks(reservation);
    const std::int64_t new_bid = reservation_ticks - half_ticks;
    const std::int64_t new_ask = reservation_ticks + half_ticks;
    if (new_bid != bid_quote_ticks_) {
        bid_quote_ticks_ = new_bid;
        queue_ahead_bid_ = queue_ahead_at(book, Side::Buy, new_bid);
    }
    if (new_ask != ask_quote_ticks_) {
        ask_quote_ticks_ = new_ask;
        queue_ahead_ask_ = queue_ahead_at(book, Side::Sell, new_ask);
    }

    double dynamic_cap = cfg_.max_inventory;
    if (cfg_.max_inventory_notional > 0.0 && fair_ > 0.0) {
        dynamic_cap = std::min(dynamic_cap, cfg_.max_inventory_notional / fair_);
    }
    if (cfg_.dynamic_inventory_budget && cfg_.drawdown_limit > 0.0) {
        const double remaining = std::max(0.1, 1.0 - max_drawdown_ / cfg_.drawdown_limit);
        dynamic_cap *= remaining;
    }
    if (cfg_.drawdown_limit > 0.0 && max_drawdown_ >= cfg_.drawdown_limit) {
        halted_ = true;
    }
    const bool can_trade = !halted_ && event_index_ >= cooldown_until_event_;

    const std::int64_t trade_ticks = to_ticks(event.price);
    const double qty = std::max(0.0, event.qty);
    const std::int64_t traded_scaled = to_scaled_size(qty);

    // A resting bid is hit by an aggressive sell at or below the bid.
    if (event.is_buyer_maker && trade_ticks <= bid_quote_ticks_) {
        queue_ahead_bid_ = std::max<std::int64_t>(0, queue_ahead_bid_ - traded_scaled);
        if (can_trade && queue_ahead_bid_ <= 0 && inventory_ < dynamic_cap) {
            const double allowed = std::min(qty, dynamic_cap - inventory_);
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
                pending_markouts_.push_back(PendingMarkout{
                    event_index_ + cfg_.markout_events, fill_price, allowed, Side::Buy});
            }
        } else if (!can_trade) {
            ++suppressed_fills_;
        }
    // A resting ask is lifted by an aggressive buy at or above the ask.
    } else if (!event.is_buyer_maker && trade_ticks >= ask_quote_ticks_) {
        queue_ahead_ask_ = std::max<std::int64_t>(0, queue_ahead_ask_ - traded_scaled);
        if (can_trade && queue_ahead_ask_ <= 0 && inventory_ > -dynamic_cap) {
            const double allowed = std::min(qty, dynamic_cap + inventory_);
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
                pending_markouts_.push_back(PendingMarkout{
                    event_index_ + cfg_.markout_events, fill_price, allowed, Side::Sell});
            }
        } else if (!can_trade) {
            ++suppressed_fills_;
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

void MarketMakingStrategy::on_end(double price) noexcept {
    const double close = price > 0.0 ? price : last_mid_;
    if (close <= 0.0 || std::fabs(inventory_) <= 1e-12) {
        return;
    }
    const double fee = std::fabs(inventory_) * close * cfg_.taker_fee_bps / 10000.0;
    // A forced close is aggressive: it crosses the spread and pays impact.
    // Charge the adverse side of slippage so the flat-out cost is realistic.
    const double slip = std::fabs(inventory_) * close * cfg_.slippage_bps / 10000.0;
    cash_ += inventory_ * close - fee - slip;
    fees_ += fee + slip;
    taker_fees_ += fee + slip;
    inventory_ = 0.0;
    ++fills_;
    last_mid_ = close;
    const double equity = cash_;
    equity_curve_.push_back(equity);
    peak_equity_ = std::max(peak_equity_, equity);
    max_drawdown_ = std::max(max_drawdown_, peak_equity_ - equity);
}

StrategyMetrics MarketMakingStrategy::metrics() const noexcept {
    StrategyMetrics out;
    out.name = "market-maker";
    out.fills = fills_;
    out.buy_fills = buy_fills_;
    out.sell_fills = sell_fills_;
    out.fees = fees_;
    out.taker_fees = taker_fees_;
    out.maker_fees = fees_ - taker_fees_;
    out.net_pnl = cash_ + inventory_ * last_mid_;
    out.gross_pnl = out.net_pnl + fees_;
    out.final_inventory = inventory_;
    out.max_abs_inventory = max_abs_inventory_;
    out.max_drawdown = max_drawdown_;
    out.adverse_selection_cost = adverse_selection_;
    out.on_trade_total_ns = on_trade_total_ns_;
    out.on_trade_calls = on_trade_calls_;
    out.suppressed_fills = suppressed_fills_;
    out.quote_saturation_events = quote_saturation_events_;
    out.final_sigma = sigma_;
    out.final_ofi = ofi_ewma_;
    out.markout_avg = markout_qty_ > 0.0 ? markout_sum_ / markout_qty_ : 0.0;
    out.halted = halted_;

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
    out.ofi = ofi_ewma_;
    out.sigma = sigma_;
    out.queue_ahead_bid = static_cast<double>(queue_ahead_bid_);
    out.queue_ahead_ask = static_cast<double>(queue_ahead_ask_);
    out.markout_avg = markout_qty_ > 0.0 ? markout_sum_ / markout_qty_ : 0.0;
    return out;
}

}  // namespace lowlatency
