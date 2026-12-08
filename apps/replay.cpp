#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <type_traits>

#include <spdlog/spdlog.h>

#include <lowlatency/MarketMakingStrategy.hpp>
#include <lowlatency/MomentumStrategy.hpp>
#include <lowlatency/ReplayRunner.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace cli {

struct Options {
    std::string input;
    std::uint64_t seed = 42;
    std::size_t events = 0;
    std::size_t book_levels = 10;
    std::size_t ring_capacity = 65536;
    std::string strategy = "none";
    std::string l2_depth_path;
    std::string output;
    std::string snapshots_output;
    int sample_seconds = 0;
    double tick_size = 0.01;
    MarketMakingConfig mm;
    MomentumConfig momentum;
    bool help = false;
};

constexpr const char* kDisclosure =
    "The trade tape is real public Binance data. The resting L2 order book is reconstructed "
    "deterministically from that tape by a documented, seeded liquidity model. This project "
    "does not use or claim a real historical L2 feed.";

void print_help() {
    std::cout << "replay: deterministic Binance trade tape replay with strategy research flags\n\n";
    std::cout << "Usage:\n";
    std::cout << "  replay --input <csv> [--strategy none|momentum|market-maker] [flags]\n\n";
    std::cout << "Core flags:\n";
    std::cout << "  --input <path>                 CSV trade tape\n";
    std::cout << "  --seed <uint64>                PRNG seed (default 42)\n";
    std::cout << "  --events <N>                   Events, 0 means all\n";
    std::cout << "  --book-levels <N>              Levels per side\n";
    std::cout << "  --ring-capacity <N>            SPSC capacity, rounded up to a supported size\n";
    std::cout << "  --output <path>                Metrics JSON\n";
    std::cout << "  --snapshots-output <path>      Snapshots JSON\n";
    std::cout << "  --sample-seconds <N>           Profiling repeat window\n";
    std::cout << "  --l2-depth <path>              Real L2 depth CSV, timestamp_ms,B|A,price,size\n";
    std::cout << "  --tick-size <X>                Instrument price increment (default 0.01)\n\n";
    std::cout << "Market-making flags:\n";
    std::cout << "  --mm-alpha <X> --mm-gamma <X> --mm-half-spread-ticks <X>\n";
    std::cout << "  --mm-inventory-skew-ticks <X> --mm-max-inventory <X> --mm-fee-bps <X>\n";
    std::cout << "  --mm-taker-fee-bps <X>         Taker rate for aggressive strategies\n";
    std::cout << "  --mm-kappa <X> --mm-time-horizon <X> --mm-sigma-window <X>\n";
    std::cout << "  --mm-max-half-spread-ticks <X> Half-spread cap in ticks\n";
    std::cout << "  --mm-fair-value-source <l2-microprice|l2-mid|trade-ewma>\n";
    std::cout << "  --mm-ofi-weight <X> --mm-ofi-window <X>\n";
    std::cout << "  --mm-vol-weight <X> --mm-vol-multiplier <X>\n";
    std::cout << "  --mm-markout-events <N> --mm-markout-threshold-ticks <X>\n";
    std::cout << "  --mm-markout-cooldown-events <N>\n";
    std::cout << "  --mm-drawdown-limit <X>\n";
    std::cout << "  --mm-queue-position <true|false> --mm-queue-ahead-weight <X>\n";
    std::cout << "  --mm-dynamic-inventory <true|false>\n";
    std::cout << "Momentum flags:\n";
    std::cout << "  --momentum-window <N> --momentum-qty <X> --momentum-fee-bps <X>\n\n";
    std::cout << kDisclosure << "\n";
}

template <typename T>
bool parse_number(std::string_view text, T& out) {
    if (text.empty()) return false;
    std::size_t consumed = 0;
    try {
        if constexpr (std::is_unsigned_v<T>) {
            out = static_cast<T>(std::stoull(std::string(text), &consumed));
        } else {
            out = static_cast<T>(std::stoll(std::string(text), &consumed));
        }
    } catch (...) {
        return false;
    }
    return consumed == text.size();
}

bool parse_double(std::string_view text, double& out) {
    if (text.empty()) return false;
    std::size_t consumed = 0;
    try {
        out = std::stod(std::string(text), &consumed);
    } catch (...) {
        return false;
    }
    return consumed == text.size();
}

bool parse_bool(std::string_view text, bool& out) {
    if (text == "true" || text == "1") { out = true; return true; }
    if (text == "false" || text == "0") { out = false; return true; }
    return false;
}

bool parse_fair_value_source(std::string_view text, FairValueSource& out) {
    if (text == "l2-microprice") { out = FairValueSource::L2Microprice; return true; }
    if (text == "l2-mid") { out = FairValueSource::L2Mid; return true; }
    if (text == "trade-ewma") { out = FairValueSource::TradeEwma; return true; }
    return false;
}

bool parse_args(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag(argv[i]);
        if (flag == "--help") { o.help = true; return true; }
        if (i + 1 >= argc) { std::cerr << "Missing value for " << flag << "\n"; return false; }
        const std::string_view value(argv[++i]);
        if (flag == "--input") o.input = std::string(value);
        else if (flag == "--seed") { if (!parse_number(value, o.seed)) return false; }
        else if (flag == "--events") { if (!parse_number(value, o.events)) return false; }
        else if (flag == "--book-levels") { if (!parse_number(value, o.book_levels)) return false; }
        else if (flag == "--ring-capacity") { if (!parse_number(value, o.ring_capacity)) return false; }
        else if (flag == "--strategy") {
            if (value != "none" && value != "momentum" && value != "market-maker") return false;
            o.strategy = std::string(value);
        } else if (flag == "--l2-depth") o.l2_depth_path = std::string(value);
        else if (flag == "--output") o.output = std::string(value);
        else if (flag == "--snapshots-output") o.snapshots_output = std::string(value);
        else if (flag == "--sample-seconds") { if (!parse_number(value, o.sample_seconds)) return false; }
        else if (flag == "--tick-size") { if (!parse_double(value, o.tick_size)) return false; }
        else if (flag == "--mm-alpha") { if (!parse_double(value, o.mm.alpha)) return false; }
        else if (flag == "--mm-gamma") { if (!parse_double(value, o.mm.gamma)) return false; }
        else if (flag == "--mm-half-spread-ticks") { if (!parse_double(value, o.mm.half_spread_ticks)) return false; }
        else if (flag == "--mm-inventory-skew-ticks") { if (!parse_double(value, o.mm.inventory_skew_ticks)) return false; }
        else if (flag == "--mm-max-inventory") { if (!parse_double(value, o.mm.max_inventory)) return false; }
        else if (flag == "--mm-max-inventory-notional") { if (!parse_double(value, o.mm.max_inventory_notional)) return false; }
        else if (flag == "--mm-fee-bps") { if (!parse_double(value, o.mm.fee_bps)) return false; }
        else if (flag == "--mm-taker-fee-bps") { if (!parse_double(value, o.mm.taker_fee_bps)) return false; }
        else if (flag == "--mm-kappa") { if (!parse_double(value, o.mm.kappa)) return false; }
        else if (flag == "--mm-max-half-spread-ticks") {
            if (!parse_double(value, o.mm.max_half_spread_ticks)) return false;
        }
        else if (flag == "--mm-fair-value-source") {
            if (!parse_fair_value_source(value, o.mm.fair_value_source)) return false;
        }
        else if (flag == "--mm-time-horizon") { if (!parse_double(value, o.mm.time_horizon)) return false; }
        else if (flag == "--mm-sigma-window") { if (!parse_double(value, o.mm.sigma_window)) return false; }
        else if (flag == "--mm-ofi-weight") { if (!parse_double(value, o.mm.ofi_weight)) return false; }
        else if (flag == "--mm-ofi-window") { if (!parse_double(value, o.mm.ofi_window)) return false; }
        else if (flag == "--mm-vol-weight") { if (!parse_double(value, o.mm.vol_weight)) return false; }
        else if (flag == "--mm-vol-multiplier") { if (!parse_double(value, o.mm.vol_multiplier)) return false; }
        else if (flag == "--mm-markout-events") { if (!parse_number(value, o.mm.markout_events)) return false; }
        else if (flag == "--mm-markout-threshold-ticks") { if (!parse_double(value, o.mm.markout_threshold_ticks)) return false; }
        else if (flag == "--mm-markout-cooldown-events") { if (!parse_number(value, o.mm.markout_cooldown_events)) return false; }
        else if (flag == "--mm-drawdown-limit") { if (!parse_double(value, o.mm.drawdown_limit)) return false; }
        else if (flag == "--mm-queue-position") { if (!parse_bool(value, o.mm.queue_position_enabled)) return false; }
        else if (flag == "--mm-queue-ahead-weight") { if (!parse_double(value, o.mm.queue_ahead_weight)) return false; }
        else if (flag == "--mm-dynamic-inventory") { if (!parse_bool(value, o.mm.dynamic_inventory_budget)) return false; }
        else if (flag == "--momentum-window") {
            std::size_t parsed = 0;
            if (!parse_number(value, parsed)) return false;
            o.momentum.window = parsed;
        }
        else if (flag == "--momentum-qty") { if (!parse_double(value, o.momentum.qty)) return false; }
        else if (flag == "--momentum-fee-bps") { if (!parse_double(value, o.momentum.fee_bps)) return false; }
        else { std::cerr << "Unknown flag: " << flag << "\n"; return false; }
    }
    return !o.input.empty();
}

void print_summary(const RunMetrics& m, const StrategyMetrics& s) {
    std::cout << std::fixed << std::setprecision(3);
    std::cout << "events_processed: " << m.events_processed << "\n";
    std::cout << "malformed_rows: " << m.malformed_rows << "\n";
    std::cout << "book_state_hash: " << m.book_state_hash << "\n";
    std::cout << "latency_median_ns: " << m.latency.median_ns << "\n";
    std::cout << "latency_p99_ns: " << m.latency.p99_ns << "\n";
    std::cout << "strategy: " << m.strategy_name << "\n";
    std::cout << "strategy_fills: " << s.fills << "\n";
    std::cout << "strategy_maker_fees: " << std::setprecision(4) << s.maker_fees << "\n";
    std::cout << "strategy_taker_fees: " << s.taker_fees << "\n";
    std::cout << "quote_saturation_events: " << s.quote_saturation_events << "\n";
    std::cout << "strategy_net_pnl: " << s.net_pnl << "\n";
    std::cout << "strategy_halted: " << (s.halted ? "true" : "false") << "\n";
    std::cout << std::defaultfloat;
}

}  // namespace cli
}  // namespace lowlatency

int main(int argc, char** argv) {
    lowlatency::cli::Options o;
    if (!lowlatency::cli::parse_args(argc, argv, o)) return 1;
    if (o.help) { lowlatency::cli::print_help(); return 0; }

    std::error_code ec;
    const std::filesystem::path resolved = std::filesystem::absolute(o.input, ec);
    if (ec || !std::filesystem::is_regular_file(resolved)) {
        std::cerr << "Input file not found: " << o.input << "\n";
        return 1;
    }

    lowlatency::ReplayConfig cfg;
    cfg.input_path = resolved.string();
    cfg.seed = o.seed;
    cfg.max_events = o.events;
    cfg.book_levels = o.book_levels;
    cfg.ring_capacity = o.ring_capacity;
    cfg.sample_seconds = o.sample_seconds;
    cfg.strategy = o.strategy;
    cfg.mm_config = o.mm;
    cfg.tick_size = o.tick_size;
    cfg.l2_depth_path = o.l2_depth_path;
    cfg.metrics_output = o.output;
    cfg.snapshots_output = o.snapshots_output.empty() && !o.output.empty()
        ? (std::filesystem::path(o.output).parent_path() / "book_snapshots.json").string()
        : o.snapshots_output;

    // Set the price grid before any book or strategy object is constructed so
    // every tick conversion in this run uses the instrument's real increment.
    lowlatency::set_tick_size(cfg.tick_size);
    lowlatency::ReplayRunner runner(cfg);
    lowlatency::ReplayResult result;
    if (o.strategy == "momentum") {
        result = runner.run(lowlatency::MomentumStrategy{o.momentum});
    } else if (o.strategy == "market-maker") {
        result = runner.run(lowlatency::MarketMakingStrategy{o.mm});
    } else {
        result = runner.run();
    }
    if (result.exit_code == 1) {
        std::cerr << "Replay failed\n";
        return 1;
    }
    lowlatency::cli::print_summary(result.metrics, result.strategy_metrics);
    return result.exit_code == 2 ? 2 : 0;
}
