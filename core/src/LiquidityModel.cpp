#include <lowlatency/LiquidityModel.hpp>

#include <algorithm>

#include <lowlatency/OrderBook.hpp>

namespace lowlatency {

LiquidityModel::LiquidityModel(LiquidityConfig cfg) noexcept
    : cfg_(cfg), rng_(cfg.seed) {}

std::int64_t LiquidityModel::seeded_factor(std::mt19937_64& rng) noexcept {
    return 80 + static_cast<std::int64_t>(rng() % 41);
}

void LiquidityModel::initialize(OrderBook& book, std::int64_t reference_ticks,
                                std::int64_t reference_qty_scaled) const {
    const std::int64_t base = std::clamp<std::int64_t>(reference_qty_scaled, 1, 1000000000000LL);
    for (std::size_t i = 0; i < cfg_.levels_per_side; ++i) {
        const std::int64_t price = reference_ticks - static_cast<std::int64_t>(i) - 1;
        const std::int64_t layer = 100 + 25 * static_cast<std::int64_t>(i);
        const std::int64_t factor = seeded_factor(rng_);
        const std::int64_t size = std::max<std::int64_t>(
            1, base * layer * factor / 10000);
        book.set_bid(price, size);
    }
    for (std::size_t i = 0; i < cfg_.levels_per_side; ++i) {
        const std::int64_t price = reference_ticks + static_cast<std::int64_t>(i) + 1;
        const std::int64_t layer = 100 + 25 * static_cast<std::int64_t>(i);
        const std::int64_t factor = seeded_factor(rng_);
        const std::int64_t size = std::max<std::int64_t>(
            1, base * layer * factor / 10000);
        book.set_ask(price, size);
    }
    book.canonicalize();
}

void LiquidityModel::on_trade(OrderBook& book, const TradeEvent& event) const {
    const std::int64_t px = to_ticks(event.price);
    const std::int64_t qty = to_scaled_size(event.qty);
    std::int64_t remaining = qty;
    bool lifted_asks = false;

    if (!event.is_buyer_maker) {
        lifted_asks = true;
        auto& levels = const_cast<std::vector<InternalLevel>&>(book.asks());
        for (auto& level : levels) {
            if (remaining <= 0 || level.price_ticks > px) {
                break;
            }
            const std::int64_t consumed = std::min(remaining, level.size_scaled);
            book.reduce_ask(level.price_ticks, consumed);
            remaining -= consumed;
        }
    } else {
        auto& levels = const_cast<std::vector<InternalLevel>&>(book.bids());
        for (auto& level : levels) {
            if (remaining <= 0 || level.price_ticks < px) {
                break;
            }
            const std::int64_t consumed = std::min(remaining, level.size_scaled);
            book.reduce_bid(level.price_ticks, consumed);
            remaining -= consumed;
        }
    }

    const std::int64_t factor = seeded_factor(rng_);
    const std::int64_t replenish = std::max<std::int64_t>(1, qty * factor / 100);
    if (lifted_asks) {
        book.add_ask(px, replenish);
    } else {
        book.add_bid(px, replenish);
    }
    book.canonicalize();
}

std::uint64_t LiquidityModel::seed() const noexcept { return cfg_.seed; }

const LiquidityConfig& LiquidityModel::config() const noexcept { return cfg_; }

}  // namespace lowlatency
