#include <lowlatency/CsvTradeSource.hpp>

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include <lowlatency/ObjectPool.hpp>

namespace lowlatency {

CsvTradeSource::CsvTradeSource(std::string path, std::size_t max_events)
    : path_(std::move(path)), max_events_(max_events) {}

bool CsvTradeSource::parse_line(std::string_view line, TradeEvent& out) const noexcept {
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }
    std::string_view fields[7];
    std::size_t field_count = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= line.size(); ++i) {
        if (i == line.size() || line[i] == ',') {
            if (field_count >= 7) {
                return false;
            }
            fields[field_count++] = line.substr(start, i - start);
            start = i + 1;
        }
    }
    if (field_count != 7) {
        return false;
    }

    const auto parse_u64 = [](std::string_view text, std::uint64_t& value) {
        if (text.empty()) {
            return false;
        }
        const char* first = text.data();
        const char* last = text.data() + text.size();
        const auto result = std::from_chars(first, last, value);
        return result.ec == std::errc() && result.ptr == last;
    };
    const auto parse_i64 = [](std::string_view text, std::int64_t& value) {
        if (text.empty()) {
            return false;
        }
        const char* first = text.data();
        const char* last = text.data() + text.size();
        const auto result = std::from_chars(first, last, value);
        return result.ec == std::errc() && result.ptr == last;
    };
    const auto parse_double = [](std::string_view text, double& value) {
        if (text.empty()) {
            return false;
        }
        std::string buffer(text);
        char* end = nullptr;
        value = std::strtod(buffer.c_str(), &end);
        return end == buffer.c_str() + buffer.size();
    };
    const auto parse_bool = [](std::string_view text, bool& value) {
        // The design specifies 0/1. The published Binance archive actually
        // uses True/False, so both spellings are accepted and validated.
        if (text == "0" || text == "False" || text == "false") {
            value = false;
            return true;
        }
        if (text == "1" || text == "True" || text == "true") {
            value = true;
            return true;
        }
        return false;
    };

    TradeEvent event;
    if (!parse_u64(fields[0], event.trade_id) ||
        !parse_double(fields[1], event.price) ||
        !parse_double(fields[2], event.qty) ||
        !parse_double(fields[3], event.quote_qty) ||
        !parse_i64(fields[4], event.timestamp_ms) ||
        !parse_bool(fields[5], event.is_buyer_maker) ||
        !parse_bool(fields[6], event.is_best_match)) {
        return false;
    }
    if (!(event.price > 0.0) || !(event.qty > 0.0) || event.timestamp_ms <= 0) {
        return false;
    }
    out = event;
    return true;
}

template <std::size_t Capacity>
CsvTradeSource::ParseResult CsvTradeSource::produce(
    SpscRingBuffer<TradeEvent, Capacity>& out, const std::atomic<bool>& stop) {
    ParseResult result;
    std::ifstream input(path_);
    if (!input.is_open()) {
        return result;
    }
    ObjectPool<TradeEvent, 4096> pool;
    std::string line;
    while (!stop.load(std::memory_order_relaxed) &&
           (max_events_ == 0 || result.rows_emitted < max_events_) &&
           std::getline(input, line)) {
        TradeEvent parsed;
        if (!parse_line(line, parsed)) {
            ++result.malformed_rows;
            continue;
        }
        auto handle = pool.acquire(parsed);
        while (!stop.load(std::memory_order_relaxed) && !out.try_push(std::move(*handle))) {
            std::this_thread::yield();
        }
        if (stop.load(std::memory_order_relaxed)) {
            break;
        }
        ++result.rows_emitted;
        handle.reset();
    }
    return result;
}

template CsvTradeSource::ParseResult CsvTradeSource::produce<4096>(
    SpscRingBuffer<TradeEvent, 4096>&, const std::atomic<bool>&);
template CsvTradeSource::ParseResult CsvTradeSource::produce<8192>(
    SpscRingBuffer<TradeEvent, 8192>&, const std::atomic<bool>&);
template CsvTradeSource::ParseResult CsvTradeSource::produce<16384>(
    SpscRingBuffer<TradeEvent, 16384>&, const std::atomic<bool>&);
template CsvTradeSource::ParseResult CsvTradeSource::produce<32768>(
    SpscRingBuffer<TradeEvent, 32768>&, const std::atomic<bool>&);
template CsvTradeSource::ParseResult CsvTradeSource::produce<65536>(
    SpscRingBuffer<TradeEvent, 65536>&, const std::atomic<bool>&);
template CsvTradeSource::ParseResult CsvTradeSource::produce<131072>(
    SpscRingBuffer<TradeEvent, 131072>&, const std::atomic<bool>&);

}  // namespace lowlatency
