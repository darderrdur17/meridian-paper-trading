#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

class OrderBook {
public:
    explicit OrderBook(std::size_t max_levels_per_side);

    void set_bid(std::int64_t price_ticks, std::int64_t size_scaled);
    void set_ask(std::int64_t price_ticks, std::int64_t size_scaled);
    void add_bid(std::int64_t price_ticks, std::int64_t size_delta);
    void add_ask(std::int64_t price_ticks, std::int64_t size_delta);
    void reduce_bid(std::int64_t price_ticks, std::int64_t amount_scaled);
    void reduce_ask(std::int64_t price_ticks, std::int64_t amount_scaled);

    // Consume resting liquidity from best price outward. Returns unconsumed size.
    std::int64_t consume_bid(std::int64_t limit_price_ticks, std::int64_t amount_scaled);
    std::int64_t consume_ask(std::int64_t limit_price_ticks, std::int64_t amount_scaled);

    void canonicalize() noexcept;
    void clear() noexcept;

    const std::vector<InternalLevel>& bids() const noexcept { return bids_; }
    const std::vector<InternalLevel>& asks() const noexcept { return asks_; }
    std::int64_t best_bid_ticks() const noexcept;
    std::int64_t best_ask_ticks() const noexcept;
    double mid() const noexcept;
    double spread() const noexcept;
    std::size_t levels_per_side() const noexcept { return max_levels_; }

    std::uint64_t hash(std::uint64_t seed, std::uint64_t events_processed) const noexcept;

    BookSnapshot snapshot(std::uint64_t event_index, std::int64_t timestamp_ms) const;

private:
    static void set_level(std::vector<InternalLevel>& levels,
                          std::int64_t price_ticks, std::int64_t size_scaled);
    static void add_level(std::vector<InternalLevel>& levels,
                          std::int64_t price_ticks, std::int64_t size_delta);
    static void reduce_level(std::vector<InternalLevel>& levels,
                             std::int64_t price_ticks, std::int64_t amount_scaled);

    std::size_t max_levels_ = 10;
    std::vector<InternalLevel> bids_;
    std::vector<InternalLevel> asks_;
};

}  // namespace lowlatency
