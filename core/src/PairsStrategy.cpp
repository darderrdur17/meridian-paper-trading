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
    entry_ratio_ = 0.0;
    last_ratio_ = 0.0;
    realized_pnl_ = 0.0;
    events_ = 0;
    entries_ = 0;
    exits_ = 0;
    equity_curve_.clear();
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

    const auto it_a = prices_.find(symbol_a_);
    const auto it_b = prices_.find(symbol_b_);
    if (it_a == prices_.end() || it_b == prices_.end()
        || it_a->second.size() < cfg_.window || it_b->second.size() < cfg_.window) {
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
        return;
    }
    const double z = (ratio - mean) / sd;

    if (position_ == 0) {
        if (z > cfg_.entry_z) {
            position_ = -1;
            entry_ratio_ = ratio;
            ++entries_;
        } else if (z < -cfg_.entry_z) {
            position_ = 1;
            entry_ratio_ = ratio;
            ++entries_;
        }
    } else if (std::fabs(z) <= cfg_.exit_z) {
        realized_pnl_ += position_ * (entry_ratio_ - ratio) * cfg_.qty * pa;
        position_ = 0;
        ++exits_;
    }
    equity_curve_.push_back(realized_pnl_);
}

StrategyMetrics PairsStrategy::metrics() const noexcept {
    StrategyMetrics out;
    out.name = "pairs";
    out.fills = entries_ + exits_;
    out.buy_fills = entries_;
    out.sell_fills = exits_;
    out.net_pnl = realized_pnl_;
    out.gross_pnl = realized_pnl_;
    out.final_inventory = static_cast<double>(position_);
    out.max_abs_inventory = position_ == 0 ? 0.0 : 1.0;
    out.on_trade_calls = events_;
    return out;
}

}  // namespace lowlatency
