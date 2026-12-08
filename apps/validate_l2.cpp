#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <lowlatency/CsvTradeSource.hpp>
#include <lowlatency/L2DepthSource.hpp>
#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/types.hpp>

namespace {

struct Options {
    std::string trades;
    std::string l2;
    std::string output;
    std::size_t levels = 100;
    std::size_t max_snapshots = 12;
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
        else if (flag == "--levels") {
            try { opts.levels = static_cast<std::size_t>(std::stoul(value)); }
            catch (...) { return false; }
        } else if (flag == "--max-snapshots") {
            try { opts.max_snapshots = static_cast<std::size_t>(std::stoul(value)); }
            catch (...) { return false; }
        } else {
            return false;
        }
    }
    return !opts.trades.empty() && !opts.l2.empty();
}

std::vector<lowlatency::TradeEvent> load_trades(const std::string& path) {
    std::vector<lowlatency::TradeEvent> trades;
    std::ifstream input(path);
    std::string line;
    while (std::getline(input, line)) {
        lowlatency::TradeEvent event;
        if (lowlatency::CsvTradeSource::parse_line(line, event)) {
            trades.push_back(event);
        }
    }
    std::stable_sort(trades.begin(), trades.end(),
                     [](const lowlatency::TradeEvent& a, const lowlatency::TradeEvent& b) {
                         return a.timestamp_ms < b.timestamp_ms;
                     });
    return trades;
}

struct Comparison {
    std::int64_t timestamp_ms = 0;
    std::size_t trades_applied = 0;
    double reconstructed_mid = 0.0;
    double l2_mid = 0.0;
    double mid_error = 0.0;
    double spread_error = 0.0;
    std::size_t top_price_mismatches = 0;
    std::size_t levels_compared = 0;
    double size_rmse_scaled = 0.0;
};

Comparison compare_at(const Options& opts,
                      const std::vector<lowlatency::TradeEvent>& trades,
                      const lowlatency::L2DepthSource& depth,
                      std::int64_t timestamp_ms) {
    Comparison out;
    out.timestamp_ms = timestamp_ms;
    lowlatency::OrderBook reconstructed(opts.levels);
    lowlatency::LiquidityConfig model_cfg;
    model_cfg.seed = 42;
    model_cfg.levels_per_side = opts.levels;
    lowlatency::LiquidityModel model(model_cfg);

    const auto first = std::find_if(trades.begin(), trades.end(),
        [timestamp_ms](const lowlatency::TradeEvent& e) {
            return e.timestamp_ms <= timestamp_ms;
        });
    if (first == trades.end()) {
        return out;
    }
    model.initialize(reconstructed, lowlatency::to_ticks(first->price),
                     lowlatency::to_scaled_size(first->qty));
    for (const auto& event : trades) {
        if (event.timestamp_ms > timestamp_ms) {
            break;
        }
        model.on_trade(reconstructed, event);
        ++out.trades_applied;
    }

    lowlatency::OrderBook real(opts.levels);
    depth.apply_snapshot(real, timestamp_ms);
    out.reconstructed_mid = reconstructed.mid();
    out.l2_mid = real.mid();
    out.mid_error = out.reconstructed_mid - out.l2_mid;
    out.spread_error = reconstructed.spread() - real.spread();

    const auto& rb = reconstructed.bids();
    const auto& lb = real.bids();
    const auto& ra = reconstructed.asks();
    const auto& la = real.asks();
    double size_sq = 0.0;
    const auto compare_levels = [&](const std::vector<lowlatency::InternalLevel>& left,
                                    const std::vector<lowlatency::InternalLevel>& right) {
        for (std::size_t i = 0; i < std::min(left.size(), right.size()); ++i) {
            if (left[i].price_ticks != right[i].price_ticks) {
                ++out.top_price_mismatches;
            }
            const double diff = static_cast<double>(left[i].size_scaled - right[i].size_scaled);
            size_sq += diff * diff;
            ++out.levels_compared;
        }
    };
    compare_levels(rb, lb);
    compare_levels(ra, la);
    out.size_rmse_scaled = out.levels_compared > 0
        ? std::sqrt(size_sq / static_cast<double>(out.levels_compared)) : 0.0;
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (!parse_args(argc, argv, opts)) {
        std::cerr << "usage: validate_l2 --trades <csv> --l2 <csv> [--events N] "
                     "[--levels N] [--max-snapshots N] [--output path]\n";
        return 1;
    }
    const auto trades = load_trades(opts.trades);
    if (trades.empty()) {
        std::cerr << "No valid trades found\n";
        return 1;
    }
    lowlatency::L2DepthSource depth(opts.l2);
    if (!depth.load() || depth.snapshot_timestamps().empty()) {
        std::cerr << "Unable to load L2 depth CSV\n";
        return 1;
    }

    std::vector<Comparison> comparisons;
    const auto& times = depth.snapshot_timestamps();
    const std::size_t stride = std::max<std::size_t>(
        1, times.size() / std::max<std::size_t>(1, opts.max_snapshots));
    for (std::size_t i = 0; i < times.size(); i += stride) {
        comparisons.push_back(compare_at(opts, trades, depth, times[i]));
        if (comparisons.size() >= opts.max_snapshots) {
            break;
        }
    }

    double abs_mid_sum = 0.0;
    double abs_spread_sum = 0.0;
    double rmse_sum = 0.0;
    std::size_t mismatch_sum = 0;
    std::size_t level_sum = 0;
    for (const auto& c : comparisons) {
        abs_mid_sum += std::fabs(c.mid_error);
        abs_spread_sum += std::fabs(c.spread_error);
        rmse_sum += c.size_rmse_scaled;
        mismatch_sum += c.top_price_mismatches;
        level_sum += c.levels_compared;
    }
    const double n = static_cast<double>(comparisons.size());

    std::ostringstream out;
    out << std::setprecision(10);
    out << "{\n";
    out << "  \"schema_version\": 2,\n";
    out << "  \"trades_available\": " << trades.size() << ",\n";
    out << "  \"depth_snapshots_available\": " << times.size() << ",\n";
    out << "  \"snapshots_compared\": " << comparisons.size() << ",\n";
    out << "  \"mean_abs_mid_error\": " << (n > 0.0 ? abs_mid_sum / n : 0.0) << ",\n";
    out << "  \"mean_abs_spread_error\": " << (n > 0.0 ? abs_spread_sum / n : 0.0) << ",\n";
    out << "  \"top_price_mismatch_fraction\": "
        << (level_sum > 0 ? static_cast<double>(mismatch_sum) / static_cast<double>(level_sum) : 0.0)
        << ",\n";
    out << "  \"mean_size_rmse_scaled\": " << (n > 0.0 ? rmse_sum / n : 0.0) << ",\n";
    out << "  \"snapshots\": [";
    for (std::size_t i = 0; i < comparisons.size(); ++i) {
        const auto& c = comparisons[i];
        if (i > 0) {
            out << ",";
        }
        out << "\n    {\"timestamp_ms\": " << c.timestamp_ms
            << ", \"trades_applied\": " << c.trades_applied
            << ", \"reconstructed_mid\": " << c.reconstructed_mid
            << ", \"l2_mid\": " << c.l2_mid
            << ", \"mid_error\": " << c.mid_error
            << ", \"spread_error\": " << c.spread_error
            << ", \"top_price_mismatches\": " << c.top_price_mismatches
            << ", \"levels_compared\": " << c.levels_compared
            << ", \"size_rmse_scaled\": " << c.size_rmse_scaled << "}";
    }
    out << "\n  ]\n";
    out << "}\n";
    if (opts.output.empty()) {
        std::cout << out.str();
    } else {
        std::ofstream file(opts.output);
        file << out.str();
    }
    return 0;
}
