#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <lowlatency/CsvTradeSource.hpp>
#include <lowlatency/PairsStrategy.hpp>
#include <lowlatency/types.hpp>

namespace {

struct Options {
    std::string path_a;
    std::string path_b;
    std::string symbol_a = "A";
    std::string symbol_b = "B";
    std::string output;
    std::size_t window = 20;
    double entry_z = 2.0;
    double exit_z = 0.5;
    double notional = 100.0;
};

struct TimedTrade {
    std::int64_t timestamp_ms = 0;
    std::string symbol;
    lowlatency::TradeEvent event;
};

bool parse_number(const std::string& text, double& value) {
    std::size_t consumed = 0;
    try {
        value = std::stod(text, &consumed);
    } catch (...) {
        return false;
    }
    return consumed == text.size();
}

bool parse_args(int argc, char** argv, Options& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (i + 1 >= argc) {
            std::cerr << "Missing value for " << flag << "\n";
            return false;
        }
        const std::string value = argv[++i];
        if (flag == "--a") opts.path_a = value;
        else if (flag == "--b") opts.path_b = value;
        else if (flag == "--symbol-a") opts.symbol_a = value;
        else if (flag == "--symbol-b") opts.symbol_b = value;
        else if (flag == "--output") opts.output = value;
        else if (flag == "--window") {
            try { opts.window = static_cast<std::size_t>(std::stoul(value)); }
            catch (...) { return false; }
        } else if (flag == "--entry-z") {
            if (!parse_number(value, opts.entry_z)) return false;
        } else if (flag == "--exit-z") {
            if (!parse_number(value, opts.exit_z)) return false;
        } else if (flag == "--notional" || flag == "--qty") {
            if (!parse_number(value, opts.notional)) return false;
        } else {
            std::cerr << "Unknown flag: " << flag << "\n";
            return false;
        }
    }
    if (opts.path_a.empty() || opts.path_b.empty()) {
        std::cerr << "Both --a and --b are required\n";
        return false;
    }
    return true;
}

bool load_trades(const std::string& path, const std::string& symbol,
                 std::vector<TimedTrade>& out) {
    std::ifstream input(path);
    if (!input.is_open()) {
        return false;
    }
    std::string line;
    while (std::getline(input, line)) {
        lowlatency::TradeEvent event;
        if (!lowlatency::CsvTradeSource::parse_line(line, event)) {
            continue;
        }
        out.push_back(TimedTrade{event.timestamp_ms, symbol, event});
    }
    return true;
}

void write_json(const std::string& path, const lowlatency::StrategyMetrics& m,
                std::size_t events) {
    std::ostringstream out;
    out << "{\n";
    out << "  \"schema_version\": 1,\n";
    out << "  \"strategy\": \"pairs\",\n";
    out << "  \"events\": " << events << ",\n";
    out << "  \"fills\": " << m.fills << ",\n";
    out << "  \"entries\": " << m.buy_fills << ",\n";
    out << "  \"exits\": " << m.sell_fills << ",\n";
    out << "  \"fees\": " << m.fees << ",\n";
    out << "  \"gross_pnl\": " << m.gross_pnl << ",\n";
    out << "  \"net_pnl\": " << m.net_pnl << ",\n";
    out << "  \"max_drawdown\": " << m.max_drawdown << ",\n";
    out << "  \"final_inventory\": " << m.final_inventory << "\n";
    out << "}\n";
    if (path.empty()) {
        std::cout << out.str();
        return;
    }
    std::ofstream file(path);
    file << out.str();
}

}  // namespace

int main(int argc, char** argv) {
    Options opts;
    if (!parse_args(argc, argv, opts)) {
        return 1;
    }
    std::vector<TimedTrade> trades;
    if (!load_trades(opts.path_a, opts.symbol_a, trades)
        || !load_trades(opts.path_b, opts.symbol_b, trades)) {
        std::cerr << "Unable to read one or both CSV files\n";
        return 1;
    }
    std::stable_sort(trades.begin(), trades.end(),
                     [](const TimedTrade& a, const TimedTrade& b) {
                         return a.timestamp_ms < b.timestamp_ms;
                     });

    lowlatency::PairsConfig cfg;
    cfg.window = std::max<std::size_t>(2, opts.window);
    cfg.entry_z = opts.entry_z;
    cfg.exit_z = opts.exit_z;
    cfg.notional = opts.notional;
    lowlatency::PairsStrategy strategy(cfg, opts.symbol_a, opts.symbol_b);
    for (const auto& item : trades) {
        strategy.on_trade(item.symbol, item.event);
    }
    strategy.on_end(0.0);
    write_json(opts.output, strategy.metrics(), trades.size());
    return 0;
}
