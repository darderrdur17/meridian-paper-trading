// Baseline benchmarks for any strategy run on a trade tape.
//
// Without these, a positive PnL cannot be attributed to skill. This tool
// answers three questions on the same data and the same fee assumption:
//   1. What would buy-and-hold have returned?
//   2. What does a strategy with no predictive power return (random entry)?
//   3. What is the fee floor that any round trip must clear?
//
// A strategy only has edge if it beats both the random-entry distribution and
// buy-and-hold after fees.

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <lowlatency/CsvTradeSource.hpp>
#include <lowlatency/types.hpp>

namespace {

struct Options {
    std::string input;
    std::string output;
    double fee_bps = 7.5;
    double notional_usdt = 10000.0;
    std::size_t trials = 10000;
    std::size_t holding_events = 200;
    std::uint64_t seed = 42;
    bool help = false;
};

void print_help() {
    std::cout << "strategy_benchmark: baselines for a trade tape\n\n"
              << "Usage:\n"
              << "  strategy_benchmark --input <csv> [flags]\n\n"
              << "Flags:\n"
              << "  --input <path>            Trade tape CSV\n"
              << "  --fee-bps <X>             Per-fill fee in bps (default 7.5)\n"
              << "  --notional <X>            Capital used for USDT figures (default 10000)\n"
              << "  --trials <N>              Random-entry trials (default 10000)\n"
              << "  --holding-events <N>      Events held per random trade (default 200)\n"
              << "  --seed <N>                PRNG seed (default 42)\n"
              << "  --output <path>           Write JSON here instead of stdout\n";
}

bool parse_double(std::string_view text, double& out) {
    if (text.empty()) return false;
    try {
        std::size_t used = 0;
        out = std::stod(std::string(text), &used);
        return used == text.size();
    } catch (...) {
        return false;
    }
}

bool parse_u64(std::string_view text, std::uint64_t& out) {
    if (text.empty()) return false;
    try {
        std::size_t used = 0;
        out = std::stoull(std::string(text), &used);
        return used == text.size();
    } catch (...) {
        return false;
    }
}

bool parse_args(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "--help") { o.help = true; return true; }
        if (i + 1 >= argc) {
            std::cerr << "Missing value for " << flag << "\n";
            return false;
        }
        const std::string_view value(argv[++i]);
        std::uint64_t as_u64 = 0;
        if (flag == "--input") o.input = std::string(value);
        else if (flag == "--output") o.output = std::string(value);
        else if (flag == "--fee-bps") { if (!parse_double(value, o.fee_bps)) return false; }
        else if (flag == "--notional") { if (!parse_double(value, o.notional_usdt)) return false; }
        else if (flag == "--trials") { if (!parse_u64(value, as_u64)) return false; o.trials = as_u64; }
        else if (flag == "--holding-events") { if (!parse_u64(value, as_u64)) return false; o.holding_events = as_u64; }
        else if (flag == "--seed") { if (!parse_u64(value, o.seed)) return false; }
        else {
            std::cerr << "Unknown flag: " << flag << "\n";
            return false;
        }
    }
    if (o.input.empty()) {
        std::cerr << "--input is required\n";
        return false;
    }
    if (o.holding_events == 0) {
        std::cerr << "--holding-events must be positive\n";
        return false;
    }
    return true;
}

std::vector<double> load_prices(const std::string& path, std::uint64_t& malformed) {
    std::vector<double> prices;
    std::ifstream file(path);
    std::string line;
    malformed = 0;
    while (std::getline(file, line)) {
        lowlatency::TradeEvent event;
        if (!lowlatency::CsvTradeSource::parse_line(line, event)) {
            ++malformed;
            continue;
        }
        if (event.price > 0.0) {
            prices.push_back(event.price);
        }
    }
    return prices;
}

double percentile(std::vector<double> values, double q) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const double pos = q * static_cast<double>(values.size() - 1);
    const auto lower = static_cast<std::size_t>(pos);
    const auto upper = std::min(lower + 1, values.size() - 1);
    const double frac = pos - static_cast<double>(lower);
    return values[lower] * (1.0 - frac) + values[upper] * frac;
}

double mean(const std::vector<double>& values) {
    if (values.empty()) return 0.0;
    double sum = 0.0;
    for (double v : values) sum += v;
    return sum / static_cast<double>(values.size());
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    if (!parse_args(argc, argv, o)) return 1;
    if (o.help) { print_help(); return 0; }

    std::uint64_t malformed = 0;
    const std::vector<double> prices = load_prices(o.input, malformed);
    if (prices.size() < o.holding_events + 2) {
        std::cerr << "Not enough valid prices in " << o.input << "\n";
        return 1;
    }

    const double round_trip_bps = 2.0 * o.fee_bps;

    // Buy and hold: one entry, one exit, so exactly one round trip of fees.
    const double first = prices.front();
    const double last = prices.back();
    const double bh_gross_bps = (last / first - 1.0) * 10000.0;
    const double bh_net_bps = bh_gross_bps - round_trip_bps;

    // Random entry with a fixed holding period. This is the null hypothesis:
    // a strategy that knows nothing about future direction.
    std::mt19937_64 rng(o.seed);
    const std::size_t span = prices.size() - o.holding_events;
    std::uniform_int_distribution<std::size_t> pick(0, span - 1);
    std::vector<double> random_bps;
    random_bps.reserve(o.trials);
    for (std::size_t t = 0; t < o.trials; ++t) {
        const std::size_t entry = pick(rng);
        const double p0 = prices[entry];
        const double p1 = prices[entry + o.holding_events];
        random_bps.push_back((p1 / p0 - 1.0) * 10000.0 - round_trip_bps);
    }

    std::size_t positive = 0;
    for (double v : random_bps) {
        if (v > 0.0) ++positive;
    }
    const double positive_fraction =
        static_cast<double>(positive) / static_cast<double>(random_bps.size());

    const double mean_bps = mean(random_bps);
    const double median_bps = percentile(random_bps, 0.5);
    const double p05 = percentile(random_bps, 0.05);
    const double p95 = percentile(random_bps, 0.95);

    std::ostringstream out;
    out << std::setprecision(6);
    out << "{\n";
    out << "  \"schema_version\": 1,\n";
    out << "  \"input\": \"" << o.input << "\",\n";
    out << "  \"events\": " << prices.size() << ",\n";
    out << "  \"malformed_rows\": " << malformed << ",\n";
    out << "  \"fee_bps_per_fill\": " << o.fee_bps << ",\n";
    out << "  \"fee_round_trip_bps\": " << round_trip_bps << ",\n";
    out << "  \"notional_usdt\": " << o.notional_usdt << ",\n";
    out << "  \"buy_and_hold\": {\n";
    out << "    \"first_price\": " << first << ",\n";
    out << "    \"last_price\": " << last << ",\n";
    out << "    \"gross_bps\": " << bh_gross_bps << ",\n";
    out << "    \"net_bps\": " << bh_net_bps << ",\n";
    out << "    \"net_usdt\": " << bh_net_bps / 10000.0 * o.notional_usdt << "\n";
    out << "  },\n";
    out << "  \"random_entry\": {\n";
    out << "    \"trials\": " << o.trials << ",\n";
    out << "    \"holding_events\": " << o.holding_events << ",\n";
    out << "    \"mean_net_bps\": " << mean_bps << ",\n";
    out << "    \"median_net_bps\": " << median_bps << ",\n";
    out << "    \"p05_net_bps\": " << p05 << ",\n";
    out << "    \"p95_net_bps\": " << p95 << ",\n";
    out << "    \"positive_fraction\": " << positive_fraction << ",\n";
    out << "    \"mean_net_usdt\": " << mean_bps / 10000.0 * o.notional_usdt << "\n";
    out << "  },\n";
    out << "  \"interpretation\": \"";
    out << "A strategy must beat random_entry.median_net_bps and buy_and_hold.net_bps "
           "after fees to have demonstrable edge; anything between them is noise.\"\n";
    out << "}\n";

    if (o.output.empty()) {
        std::cout << out.str();
    } else {
        std::ofstream file(o.output);
        if (!file) {
            std::cerr << "Cannot write " << o.output << "\n";
            return 1;
        }
        file << out.str();
    }
    return 0;
}
