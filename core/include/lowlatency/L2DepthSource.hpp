#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <lowlatency/types.hpp>

namespace lowlatency {

struct L2Update {
    std::int64_t timestamp_ms = 0;
    std::string symbol;
    Side side = Side::Buy;
    std::int64_t price_ticks = 0;
    std::int64_t size_scaled = 0;
};

// Reads a simple depth CSV: timestamp_ms,B|A,price,size.
// A real Binance depth snapshot converted to this format is committed under
// data/btcusdt_depth_sample.csv.
class L2DepthSource {
public:
    explicit L2DepthSource(std::string path) : path_(std::move(path)) {}

    bool load();
    const std::vector<L2Update>& updates() const noexcept { return updates_; }
    const std::vector<std::int64_t>& snapshot_timestamps() const noexcept {
        return snapshot_timestamps_;
    }
    std::size_t apply_up_to(OrderBook& book, std::int64_t timestamp_ms) const;
    // Replaces the book with one full timestamped snapshot.
    std::size_t apply_snapshot(OrderBook& book, std::int64_t timestamp_ms) const;

private:
    std::string path_;
    std::vector<L2Update> updates_;
    std::vector<std::int64_t> snapshot_timestamps_;
};

}  // namespace lowlatency
