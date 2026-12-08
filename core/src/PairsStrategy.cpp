#include <lowlatency/PairsStrategy.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace lowlatency {

PairsStrategy::PairsStrategy(PairsConfig cfg, std::string symbol_a, std::string symbol_b)
    : cfg_(cfg), symbol_a_(std::move(symbol_a)), symbol_b_(std::move(symbol_b)) {}

void PairsStrategy::reset() noexcept {
    prices_.clear();
    position_ = 0;
    entry_pa_ = 0.0;
    entry_pb_ = 0.0;
    qty_a_ = 0.0;
    qty_b_ = 0.0;
    last_pa_ = 0.0;
    last_pb_ = 0.0;
    last_ratio_ = 0.0;
    realized_pnl_ = 0.0;
    fees_ = 0.0;
    peak_equity_ = 0.0;
    max_drawdown_ = 0.0;
    events_ = 0;
    entries_ = 0;
    exits_ = 0;
    equity_curve_.clear();
}

double PairsStrategy::unrealized(double pa, double pb) const noexcept {
    if (position_ == 0 || pa <= 0.0 || pb <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(position_)
        * (qty_a_ * (pa - entry_pa_) - qty_b_ * (pb - entry_pb_));
}

void PairsStrategy::close_position(double pa, double pb) noexcept {
    if (position_ == 0) {
        return;
    }
    realized_pnl_ += unrealized(pa, pb);
    fees_ += (qty_a_ * pa + qty_b_ * pb) * cfg_.fee_bps / 10000.0;
    position_ = 0;
    ++exits_;
}

void PairsStrategy::mark_equity(double pa, double pb) noexcept {
    if (pa <= 0.0 || pb <= 0.0) {
        return;
    }
    const double equity = realized_pnl_ + unrealized(pa, pb) - fees_;
    equity_curve_.push_back(equity);
    peak_equity_ = std::max(peak_equity_, equity);
    max_drawdown_ = std::max(max_drawdown_, peak_equity_ - equity);
}

void PairsStrategy::on_trade(const std::string& symbol, const TradeEvent& event) {
    if (symbol != symbol_a_ && symbol != symbol_b_) {
        return;
    }
    auto& series = prices_[symbol];
    series.push_back(event.price);
    if (series.size() > cfg_.window) {
        series.pop_front();
    }
    ++events_;
    if (symbol == symbol_a_) {
        last_pa_ = event.price;
    } else {
        last_pb_ = event.price;
    }

    const auto it_a = prices_.find(symbol_a_);
    const auto it_b = prices_.find(symbol_b_);
    if (it_a == prices_.end() || it_b == prices_.end()
        || it_a->second.size() < cfg_.window || it_b->second.size() < cfg_.window) {
        mark_equity(last_pa_, last_pb_);
        return;
    }

    const double pa = it_a->second.back();
    const double pb = it_b->second.back();
    if (pa <= 0.0 || pb <= 0.0) {
        return;
    }
    const double ratio = std::log(pa / pb);
    last_ratio_ = ratio;

    double sum = 0.0;
    for (std::size_t i = 0; i < cfg_.window; ++i) {
        const double a = it_a->second[i];
        const double b = it_b->second[i];
        if (a <= 0.0 || b <= 0.0) {
            return;
        }
        sum += std::log(a / b);
    }
    const double mean = sum / static_cast<double>(cfg_.window);
    double variance = 0.0;
    for (std::size_t i = 0; i < cfg_.window; ++i) {
        const double diff = std::log(it_a->second[i] / it_b->second[i]) - mean;
        variance += diff * diff;
    }
    variance /= static_cast<double>(cfg_.window);
    const double sd = std::sqrt(variance);
    if (sd <= 0.0) {
        mark_equity(pa, pb);
        return;
    }
    const double z = (ratio - mean) / sd;

    if (position_ == 0) {
        if (z > cfg_.entry_z || z < -cfg_.entry_z) {
            position_ = z > cfg_.entry_z ? -1 : 1;
            entry_pa_ = pa;
            entry_pb_ = pb;
            qty_a_ = cfg_.notional / pa;
            qty_b_ = cfg_.notional / pb;
            fees_ += 2.0 * cfg_.notional * cfg_.fee_bps / 10000.0;
            ++entries_;
        }
    } else if (std::fabs(z) <= cfg_.exit_z) {
        close_position(pa, pb);
    }
    mark_equity(pa, pb);
}

void PairsStrategy::on_end(double price) noexcept {
    (void)price;
    close_position(last_pa_, last_pb_);
    mark_equity(last_pa_, last_pb_);
}

StrategyMetrics PairsStrategy::metrics() const noexcept {
    StrategyMetrics out;
    out.name = "pairs";
    out.fills = entries_ + exits_;
    out.buy_fills = entries_;
    out.sell_fills = exits_;
    out.fees = fees_;
    out.taker_fees = fees_;
    out.net_pnl = realized_pnl_ + unrealized(last_pa_, last_pb_) - fees_;
    out.gross_pnl = out.net_pnl + fees_;
    out.final_inventory = static_cast<double>(position_);
    out.max_abs_inventory = position_ == 0 ? 0.0 : 1.0;
    out.max_drawdown = max_drawdown_;
    out.on_trade_calls = events_;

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

StrategySnapshot PairsStrategy::snapshot(std::uint64_t event_index) const noexcept {
    StrategySnapshot out;
    out.event_index = event_index;
    out.fair_value = last_ratio_;
    out.inventory = static_cast<double>(position_);
    out.equity = realized_pnl_ + unrealized(last_pa_, last_pb_) - fees_;
    out.bid_quote = last_pa_;
    out.ask_quote = last_pb_;
    return out;
}

}  // namespace lowlatency
