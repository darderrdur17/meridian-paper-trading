#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <lowlatency/SpscRingBuffer.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {

class CsvTradeSource {
public:
    CsvTradeSource(std::string path, std::size_t max_events);

    struct ParseResult {
        std::uint64_t rows_emitted = 0;
        std::uint64_t malformed_rows = 0;
    };

    template <std::size_t Capacity>
    ParseResult produce(SpscRingBuffer<TradeEvent, Capacity>& out,
                        const std::atomic<bool>& stop);

    static bool parse_line(std::string_view line, TradeEvent& out) noexcept;

    const std::string& path() const noexcept { return path_; }

private:
    std::string path_;
    std::size_t max_events_;
};

}  // namespace lowlatency
