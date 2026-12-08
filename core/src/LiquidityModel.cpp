#include <lowlatency/LiquidityModel.hpp>

#include <algorithm>
#include <cmath>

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

    // Positive means buyer-initiated flow pressure, negative means seller-initiated.
    flow_imbalance_ = 0.90 * flow_imbalance_ + 0.10 * (event.is_buyer_maker ? -1.0 : 1.0);

    if (!event.is_buyer_maker) {
        book.consume_ask(px, qty);
    } else {
        book.consume_bid(px, qty);
    }

    const std::int64_t factor = seeded_factor(rng_);
    const std::int64_t base = std::max<std::int64_t>(1, qty * factor / 100);
    const std::int64_t skew = std::llround(50.0 * flow_imbalance_);
    const std::int64_t lifted = std::max<std::int64_t>(1, base * (100 + skew) / 100);
    const std::int64_t passive = std::max<std::int64_t>(1, base * (100 - skew) / 400);

    if (!event.is_buyer_maker) {
        book.add_ask(px, lifted);
        book.add_bid(std::max<std::int64_t>(1, px - 1), passive);
    } else {
        book.add_bid(px, lifted);
        book.add_ask(px + 1, passive);
    }
    book.canonicalize();
}

std::uint64_t LiquidityModel::seed() const noexcept { return cfg_.seed; }

const LiquidityConfig& LiquidityModel::config() const noexcept { return cfg_; }

double LiquidityModel::flow_imbalance() const noexcept { return flow_imbalance_; }

}  // namespace lowlatency
