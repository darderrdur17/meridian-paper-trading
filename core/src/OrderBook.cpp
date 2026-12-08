#include <lowlatency/OrderBook.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

namespace lowlatency {
namespace {

constexpr std::uint64_t kFnvBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

void mix_u64(std::uint64_t& hash, std::uint64_t value) noexcept {
    for (int i = 0; i < 8; ++i) {
        const std::uint8_t byte = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF);
        hash ^= byte;
        hash *= kFnvPrime;
    }
}

}  // namespace

OrderBook::OrderBook(std::size_t max_levels_per_side) : max_levels_(max_levels_per_side) {
    bids_.reserve(max_levels_ + 1);
    asks_.reserve(max_levels_ + 1);
}

void OrderBook::set_level(std::vector<InternalLevel>& levels,
                          std::int64_t price_ticks, std::int64_t size_scaled) {
    for (auto& level : levels) {
        if (level.price_ticks == price_ticks) {
            level.size_scaled = size_scaled;
            return;
        }
    }
    levels.push_back(InternalLevel{price_ticks, size_scaled});
}

void OrderBook::add_level(std::vector<InternalLevel>& levels,
                          std::int64_t price_ticks, std::int64_t size_delta) {
    for (auto& level : levels) {
        if (level.price_ticks == price_ticks) {
            level.size_scaled += size_delta;
            return;
        }
    }
    levels.push_back(InternalLevel{price_ticks, size_delta});
}

void OrderBook::reduce_level(std::vector<InternalLevel>& levels,
                             std::int64_t price_ticks, std::int64_t amount_scaled) {
    for (auto& level : levels) {
        if (level.price_ticks == price_ticks) {
            level.size_scaled -= amount_scaled;
            return;
        }
    }
}

void OrderBook::set_bid(std::int64_t price_ticks, std::int64_t size_scaled) {
    set_level(bids_, price_ticks, size_scaled);
}

void OrderBook::set_ask(std::int64_t price_ticks, std::int64_t size_scaled) {
    set_level(asks_, price_ticks, size_scaled);
}

void OrderBook::add_bid(std::int64_t price_ticks, std::int64_t size_delta) {
    add_level(bids_, price_ticks, size_delta);
}

void OrderBook::add_ask(std::int64_t price_ticks, std::int64_t size_delta) {
    add_level(asks_, price_ticks, size_delta);
}

void OrderBook::reduce_bid(std::int64_t price_ticks, std::int64_t amount_scaled) {
    reduce_level(bids_, price_ticks, amount_scaled);
}

void OrderBook::reduce_ask(std::int64_t price_ticks, std::int64_t amount_scaled) {
    reduce_level(asks_, price_ticks, amount_scaled);
}

std::int64_t OrderBook::consume_bid(std::int64_t limit_price_ticks,
                                    std::int64_t amount_scaled) {
    std::int64_t remaining = amount_scaled;
    for (auto& level : bids_) {
        if (remaining <= 0 || level.price_ticks < limit_price_ticks) {
            break;
        }
        const std::int64_t consumed = std::min(remaining, level.size_scaled);
        level.size_scaled -= consumed;
        remaining -= consumed;
    }
    return remaining;
}

std::int64_t OrderBook::consume_ask(std::int64_t limit_price_ticks,
                                    std::int64_t amount_scaled) {
    std::int64_t remaining = amount_scaled;
    for (auto& level : asks_) {
        if (remaining <= 0 || level.price_ticks > limit_price_ticks) {
            break;
        }
        const std::int64_t consumed = std::min(remaining, level.size_scaled);
        level.size_scaled -= consumed;
        remaining -= consumed;
    }
    return remaining;
}

void OrderBook::clear() noexcept {
    bids_.clear();
    asks_.clear();
}

void OrderBook::canonicalize() noexcept {
    bids_.erase(std::remove_if(bids_.begin(), bids_.end(),
                               [](const InternalLevel& l) { return l.size_scaled <= 0; }),
                bids_.end());
    asks_.erase(std::remove_if(asks_.begin(), asks_.end(),
                               [](const InternalLevel& l) { return l.size_scaled <= 0; }),
                asks_.end());
    std::sort(bids_.begin(), bids_.end(),
              [](const InternalLevel& a, const InternalLevel& b) {
                  return a.price_ticks > b.price_ticks;
              });
    std::sort(asks_.begin(), asks_.end(),
              [](const InternalLevel& a, const InternalLevel& b) {
                  return a.price_ticks < b.price_ticks;
              });
    if (bids_.size() > max_levels_) {
        bids_.resize(max_levels_);
    }
    if (asks_.size() > max_levels_) {
        asks_.resize(max_levels_);
    }
}

std::int64_t OrderBook::best_bid_ticks() const noexcept {
    return bids_.empty() ? 0 : bids_.front().price_ticks;
}

std::int64_t OrderBook::best_ask_ticks() const noexcept {
    return asks_.empty() ? 0 : asks_.front().price_ticks;
}

double OrderBook::mid() const noexcept {
    if (bids_.empty() || asks_.empty()) {
        return 0.0;
    }
    return from_ticks(bids_.front().price_ticks + asks_.front().price_ticks) / 2.0;
}

double OrderBook::spread() const noexcept {
    if (bids_.empty() || asks_.empty()) {
        return 0.0;
    }
    const std::int64_t diff = asks_.front().price_ticks - bids_.front().price_ticks;
    return from_ticks(std::max<std::int64_t>(0, diff));
}

std::uint64_t OrderBook::hash(std::uint64_t seed,
                              std::uint64_t events_processed) const noexcept {
    std::uint64_t h = kFnvBasis;
    mix_u64(h, seed);
    mix_u64(h, events_processed);
    mix_u64(h, static_cast<std::uint64_t>(max_levels_));
    for (const auto& level : bids_) {
        mix_u64(h, static_cast<std::uint64_t>(level.price_ticks));
        mix_u64(h, static_cast<std::uint64_t>(level.size_scaled));
    }
    for (const auto& level : asks_) {
        mix_u64(h, static_cast<std::uint64_t>(level.price_ticks));
        mix_u64(h, static_cast<std::uint64_t>(level.size_scaled));
    }
    return h;
}

BookSnapshot OrderBook::snapshot(std::uint64_t event_index,
                                 std::int64_t timestamp_ms) const {
    BookSnapshot snap;
    snap.event_index = event_index;
    snap.timestamp_ms = timestamp_ms;
    snap.mid = mid();
    snap.spread = spread();
    snap.bids.reserve(bids_.size());
    snap.asks.reserve(asks_.size());
    double cumulative = 0.0;
    for (const auto& level : bids_) {
        const double size = from_scaled_size(level.size_scaled);
        cumulative += size;
        snap.bids.push_back(BookLevel{from_ticks(level.price_ticks), size, cumulative, Side::Buy});
    }
    cumulative = 0.0;
    for (const auto& level : asks_) {
        const double size = from_scaled_size(level.size_scaled);
        cumulative += size;
        snap.asks.push_back(BookLevel{from_ticks(level.price_ticks), size, cumulative, Side::Sell});
    }
    return snap;
}

}  // namespace lowlatency
