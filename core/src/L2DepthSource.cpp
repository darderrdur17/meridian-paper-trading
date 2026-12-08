#include <lowlatency/L2DepthSource.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#include <lowlatency/OrderBook.hpp>

namespace lowlatency {
namespace {

bool parse_i64(std::string_view text, std::int64_t& out) {
    if (text.empty()) {
        return false;
    }
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto result = std::from_chars(first, last, out);
    return result.ec == std::errc() && result.ptr == last;
}

bool parse_double(std::string_view text, double& out) {
    if (text.empty()) {
        return false;
    }
    const std::string buffer(text);
    char* end = nullptr;
    out = std::strtod(buffer.c_str(), &end);
    return end == buffer.c_str() + buffer.size();
}

}  // namespace

bool L2DepthSource::load() {
    updates_.clear();
    snapshot_timestamps_.clear();
    std::ifstream input(path_);
    if (!input.is_open()) {
        return false;
    }
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::array<std::string_view, 4> fields{};
        std::size_t count = 0;
        std::size_t start = 0;
        for (std::size_t i = 0; i <= line.size(); ++i) {
            if (i == line.size() || line[i] == ',') {
                if (count >= fields.size()) {
                    return false;
                }
                fields[count++] = std::string_view(line).substr(start, i - start);
                start = i + 1;
            }
        }
        if (count != 4) {
            return false;
        }
        L2Update update;
        double price = 0.0;
        double qty = 0.0;
        if (!parse_i64(fields[0], update.timestamp_ms)
            || !parse_double(fields[2], price)
            || !parse_double(fields[3], qty)
            || !(price > 0.0) || !(qty >= 0.0)
            || (fields[1] != "A" && fields[1] != "B")) {
            return false;
        }
        update.symbol = "BTCUSDT";
        update.side = fields[1] == "B" ? Side::Buy : Side::Sell;
        update.price_ticks = to_ticks(price);
        update.size_scaled = qty > 0.0 ? to_scaled_size(qty) : 0;
        if (snapshot_timestamps_.empty() || snapshot_timestamps_.back() != update.timestamp_ms) {
            snapshot_timestamps_.push_back(update.timestamp_ms);
        }
        updates_.push_back(std::move(update));
    }
    std::sort(snapshot_timestamps_.begin(), snapshot_timestamps_.end());
    snapshot_timestamps_.erase(
        std::unique(snapshot_timestamps_.begin(), snapshot_timestamps_.end()),
        snapshot_timestamps_.end());
    return true;
}

std::size_t L2DepthSource::apply_up_to(OrderBook& book, std::int64_t timestamp_ms) const {
    std::size_t applied = 0;
    for (const auto& update : updates_) {
        if (update.timestamp_ms > timestamp_ms) {
            continue;
        }
        if (update.side == Side::Buy) {
            book.set_bid(update.price_ticks, update.size_scaled);
        } else {
            book.set_ask(update.price_ticks, update.size_scaled);
        }
        ++applied;
    }
    book.canonicalize();
    return applied;
}

std::size_t L2DepthSource::apply_snapshot(OrderBook& book, std::int64_t timestamp_ms) const {
    book.clear();
    std::size_t applied = 0;
    for (const auto& update : updates_) {
        if (update.timestamp_ms != timestamp_ms) {
            continue;
        }
        if (update.side == Side::Buy) {
            book.set_bid(update.price_ticks, update.size_scaled);
        } else {
            book.set_ask(update.price_ticks, update.size_scaled);
        }
        ++applied;
    }
    book.canonicalize();
    return applied;
}

}  // namespace lowlatency
