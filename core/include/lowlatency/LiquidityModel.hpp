#pragma once

#include <cstddef>
#include <cstdint>
#include <random>

#include <lowlatency/types.hpp>

namespace lowlatency {

class OrderBook;

struct LiquidityConfig {
    std::uint64_t seed = 42;
    std::size_t levels_per_side = 10;
    double tick_size = kTickSize;
};

class LiquidityModel {
public:
    explicit LiquidityModel(LiquidityConfig cfg) noexcept;

    void initialize(OrderBook& book, std::int64_t reference_ticks,
                    std::int64_t reference_qty_scaled) const;
    void on_trade(OrderBook& book, const TradeEvent& event) const;

    std::uint64_t seed() const noexcept;
    const LiquidityConfig& config() const noexcept;
    double flow_imbalance() const noexcept;

private:
    static std::int64_t seeded_factor(std::mt19937_64& rng) noexcept;
    LiquidityConfig cfg_;
    mutable std::mt19937_64 rng_;
    mutable double flow_imbalance_ = 0.0;
};

}  // namespace lowlatency
