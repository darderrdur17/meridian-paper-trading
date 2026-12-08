#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include <lowlatency/CsvTradeSource.hpp>
#include <lowlatency/L2DepthSource.hpp>
#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/SpscRingBuffer.hpp>
#include <lowlatency/types.hpp>

namespace {

struct Options {
    std::string trades;
    std::string l2;
    std::string output;
    std::size_t events = 100000;
    std::size_t levels = 10;
};

bool parse_args(int argc, char** argv, Options& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (i + 1 >= argc) {
            return false;
        }
        const std::string value = argv[++i];
        if (flag == "--trades") opts.trades = value;
        else if (flag == "--l2") opts.l2 = value;
        else if (flag == "--output") opts.output = value;
        else if (flag == "--events") {
            try { opts.events = static_cast<std::size_t>(std::stoul(value)); }
            catch (...) { return false; }
        } else if (flag == "--levels") {
            try { opts.levels = static_cast<std::size_t>(std::stoul(value)); }
            catch (...) { return false; }
        } else {
            return false;
        }
    }
    return !opts.trades.empty() && !opts.l2.empty();
}

bool read_reference(const std::string& path, lowlatency::TradeEvent& first) {
    lowlatency::CsvTradeSource source(path, 1);
    std::atomic<bool> stop{false};
    lowlatency::SpscRingBuffer<lowlatency::TradeEvent, 4096> ring;
    const auto result = source.produce(ring, stop);
    return result.rows_emitted > 0 && ring.try_pop(first);
}

std::size_t replay(const Options& opts, const lowlatency::TradeEvent& reference,
                   lowlatency::OrderBook& book) {
    lowlatency::LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = opts.levels;
    lowlatency::LiquidityModel model(cfg);
    model.initialize(book, lowlatency::to_ticks(reference.price),
                     lowlatency::to_scaled_size(reference.qty));

    lowlatency::CsvTradeSource source(opts.trades, opts.events);
    std::atomic<bool> stop{false};
    std::atomic<bool> done{false};
    lowlatency::SpscRingBuffer<lowlatency::TradeEvent, 65536> ring;
    lowlatency::CsvTradeSource::ParseResult parse;
    std::thread producer([&]() {
        parse = source.produce(ring, stop);
        done.store(true, std::memory_order_release);
    });
    lowlatency::TradeEvent event;
    std::size_t processed = 0;
    while (true) {
        if (ring.try_pop(event)) {
            model.on_trade(book, event);
            ++processed;
        } else if (done.load(std::memory_order_acquire)) {
            break;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();
    return processed;
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (!parse_args(argc, argv, opts)) {
        std::cerr << "usage: validate_l2 --trades <csv> --l2 <csv> [--events N] [--levels N] [--output path]\n";
        return 1;
    }
    lowlatency::TradeEvent reference;
    if (!read_reference(opts.trades, reference)) {
        std::cerr << "Unable to read reference trade\n";
        return 1;
    }

    lowlatency::OrderBook reconstructed(opts.levels);
    const std::size_t processed = replay(opts, reference, reconstructed);

    lowlatency::L2DepthSource depth(opts.l2);
    if (!depth.load()) {
        std::cerr << "Unable to load L2 depth CSV\n";
        return 1;
    }
    lowlatency::OrderBook real(opts.levels);
    depth.apply_up_to(real, depth.updates().empty() ? 0 : depth.updates().back().timestamp_ms);

    const double mid_error = reconstructed.mid() - real.mid();
    const double spread_error = reconstructed.spread() - real.spread();
    std::size_t price_mismatches = 0;
    double size_sq = 0.0;
    std::size_t size_count = 0;
    const auto& rb = reconstructed.bids();
    const auto& lb = real.bids();
    for (std::size_t i = 0; i < std::min(rb.size(), lb.size()); ++i) {
        if (rb[i].price_ticks != lb[i].price_ticks) ++price_mismatches;
        const double diff = static_cast<double>(rb[i].size_scaled - lb[i].size_scaled);
        size_sq += diff * diff;
        ++size_count;
    }
    const double size_rmse = size_count > 0 ? std::sqrt(size_sq / static_cast<double>(size_count)) : 0.0;

    std::ostringstream out;
    out << "{\n";
    out << "  \"schema_version\": 1,\n";
    out << "  \"trades_processed\": " << processed << ",\n";
    out << "  \"l2_updates\": " << depth.updates().size() << ",\n";
    out << "  \"reconstructed_mid\": " << reconstructed.mid() << ",\n";
    out << "  \"l2_mid\": " << real.mid() << ",\n";
    out << "  \"mid_error\": " << mid_error << ",\n";
    out << "  \"spread_error\": " << spread_error << ",\n";
    out << "  \"top_price_mismatches\": " << price_mismatches << ",\n";
    out << "  \"size_rmse_scaled\": " << size_rmse << "\n";
    out << "}\n";
    if (opts.output.empty()) {
        std::cout << out.str();
    } else {
        std::ofstream file(opts.output);
        file << out.str();
    }
    return 0;
}
