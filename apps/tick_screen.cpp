// Stage 2: tick-size screen.
//
// A passive market maker earns roughly the half spread per fill. On a grid
// where one tick is worth 0.0021 bps (BTCUSDT), the spread cannot come close
// to a 15 bps round-trip fee, so the strategy is unviable no matter how it is
// tuned. This tool ranks instruments by tick-to-price ratio and reports how
// many ticks of spread are needed to cover a given fee, which is the correct
// first filter before any market-making work.
//
// Input CSV: symbol,price,tick_size,volume_24h_usdt

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Row {
    std::string symbol;
    double price = 0.0;
    double tick_size = 0.0;
    double volume = 0.0;
    double tick_bps = 0.0;
    double one_tick_round_trip_bps = 0.0;
    double ticks_to_cover = 0.0;
    bool viable = false;
};

struct Options {
    std::string input = "data/tick_screen_2026-12-08.csv";
    std::string output;
    double fee_bps = 7.5;      // per side
    double min_volume = 5000000.0;
    bool help = false;
};

void print_help() {
    std::cout << "tick_screen: rank instruments by tick-to-price ratio\n\n"
              << "  --input <csv>        symbol,price,tick_size,volume_24h_usdt\n"
              << "  --fee-bps <X>        Per-side fee, default 7.5\n"
              << "  --min-volume <X>     Liquidity floor in USDT, default 5000000\n"
              << "  --output <path>      Metrics JSON\n";
}

bool parse_double(std::string_view text, double& out) {
    try {
        std::size_t used = 0;
        out = std::stod(std::string(text), &used);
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
        if (flag == "--input") o.input = std::string(value);
        else if (flag == "--output") o.output = std::string(value);
        else if (flag == "--fee-bps") { if (!parse_double(value, o.fee_bps)) return false; }
        else if (flag == "--min-volume") { if (!parse_double(value, o.min_volume)) return false; }
        else {
            std::cerr << "Unknown flag: " << flag << "\n";
            return false;
        }
    }
    return true;
}

std::vector<Row> load(const std::string& path, bool& ok) {
    std::vector<Row> rows;
    std::ifstream file(path);
    ok = false;
    if (!file) return rows;
    std::string line;
    std::getline(file, line);
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string sym, p, t, v;
        if (!std::getline(ss, sym, ',') || !std::getline(ss, p, ',') ||
            !std::getline(ss, t, ',') || !std::getline(ss, v, ',')) {
            continue;
        }
        Row r;
        r.symbol = sym;
        try {
            r.price = std::stod(p);
            r.tick_size = std::stod(t);
            r.volume = std::stod(v);
        } catch (...) {
            continue;
        }
        if (r.price > 0.0 && r.tick_size > 0.0) rows.push_back(r);
    }
    ok = !rows.empty();
    return rows;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    if (!parse_args(argc, argv, o)) return 1;
    if (o.help) { print_help(); return 0; }

    bool ok = false;
    std::vector<Row> rows = load(o.input, ok);
    if (!ok) {
        std::cerr << "Cannot load " << o.input << "\n";
        return 1;
    }

    const double round_trip_fee = 2.0 * o.fee_bps;
    for (Row& r : rows) {
        r.tick_bps = r.tick_size / r.price * 10000.0;
        // A one-tick half spread on each side captures one tick per side.
        r.one_tick_round_trip_bps = 2.0 * r.tick_bps;
        r.ticks_to_cover = r.tick_bps > 0.0 ? round_trip_fee / r.tick_bps : 0.0;
        r.viable = r.one_tick_round_trip_bps >= round_trip_fee && r.volume >= o.min_volume;
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.tick_bps > b.tick_bps;
    });

    int viable = 0;
    int liquid = 0;
    for (const Row& r : rows) {
        if (r.volume >= o.min_volume) ++liquid;
        if (r.viable) ++viable;
    }

    std::ostringstream out;
    out << std::setprecision(8);
    out << "{\n";
    out << "  \"schema_version\": 1,\n";
    out << "  \"input\": \"" << o.input << "\",\n";
    out << "  \"fee_bps_per_side\": " << o.fee_bps << ",\n";
    out << "  \"fee_round_trip_bps\": " << round_trip_fee << ",\n";
    out << "  \"min_volume_usdt\": " << o.min_volume << ",\n";
    out << "  \"instruments\": " << rows.size() << ",\n";
    out << "  \"liquid_instruments\": " << liquid << ",\n";
    out << "  \"viable_instruments\": " << viable << ",\n";
    out << "  \"rows\": [";
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        if (i > 0) out << ",";
        out << "\n    {\"symbol\": \"" << r.symbol
            << "\", \"tick_bps\": " << r.tick_bps
            << ", \"one_tick_round_trip_bps\": " << r.one_tick_round_trip_bps
            << ", \"ticks_needed_to_cover_fee\": " << r.ticks_to_cover
            << ", \"volume_24h_usdt\": " << r.volume
            << ", \"viable\": " << (r.viable ? "true" : "false") << "}";
    }
    out << "\n  ]\n";
    out << "}\n";

    if (o.output.empty()) std::cout << out.str();
    else {
        std::ofstream file(o.output);
        if (!file) {
            std::cerr << "Cannot write " << o.output << "\n";
            return 1;
        }
        file << out.str();
    }
    return 0;
}
