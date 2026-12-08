// Stage 1: horizon backtest.
//
// The Stage 0 analysis showed that at a 200-event horizon the largest possible
// price move in the sample (10 bps) is smaller than the round-trip fee (15 bps),
// so no strategy trading that fast can win. The break-even horizon was about
// 10,000 events, which caps the number of round trips at single digits.
//
// This tool tests exactly that regime: a Donchian breakout trend follower on
// hourly bars, holding for tens to hundreds of bars, with an expanding-window
// walk-forward so the channel length is chosen in-sample and scored out-of-sample.
//
// Decisions are made on a closed bar and executed at the next bar's open, so
// there is no look-ahead.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Bar {
    std::int64_t ts_ms = 0;
    double open = 0.0;
    double high = 0.0;
    double low = 0.0;
    double close = 0.0;
    double volume = 0.0;
};

struct Options {
    std::string input = "data/btcusdt_1h.csv";
    std::string output;
    double fee_bps = 7.5;
    double starting_equity = 10000.0;
    int folds = 5;
    // Volatility targeting: scale exposure down when recent realised
    // volatility exceeds the target. Standard risk management, not a
    // fitted parameter: it only ever reduces position size.
    bool vol_target = false;
    double target_sigma = 0.010;  // 1 percent per bar
    bool help = false;
};

struct Result {
    double net_return_pct = 0.0;
    double max_drawdown_pct = 0.0;
    int trades = 0;
    int wins = 0;
    double fees_paid = 0.0;
    double buy_hold_pct = 0.0;
};

void print_help() {
    std::cout << "horizon_backtest: Donchian trend follower with walk-forward\n\n"
              << "  --input <csv>        OHLCV CSV (timestamp_ms,open,high,low,close,volume)\n"
              << "  --fee-bps <X>        Per-side fee, default 7.5\n"
              << "  --equity <X>         Starting equity, default 10000\n"
              << "  --folds <N>          Walk-forward folds, default 5\n"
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

bool parse_int(std::string_view text, int& out) {
    try {
        std::size_t used = 0;
        out = std::stoi(std::string(text), &used);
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
        else if (flag == "--equity") { if (!parse_double(value, o.starting_equity)) return false; }
        else if (flag == "--folds") { if (!parse_int(value, o.folds)) return false; }
        else if (flag == "--vol-target") o.vol_target = (value == "true" || value == "1");
        else if (flag == "--target-sigma") { if (!parse_double(value, o.target_sigma)) return false; }
        else {
            std::cerr << "Unknown flag: " << flag << "\n";
            return false;
        }
    }
    return true;
}

std::vector<Bar> load_bars(const std::string& path, bool& ok) {
    std::vector<Bar> bars;
    std::ifstream file(path);
    ok = false;
    if (!file) return bars;
    std::string line;
    std::getline(file, line);  // header
    while (std::getline(file, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string f[6];
        bool good = true;
        for (int i = 0; i < 6; ++i) {
            if (!std::getline(ss, f[i], ',')) { good = false; break; }
        }
        if (!good) continue;
        Bar b;
        try {
            b.ts_ms = std::stoll(f[0]);
            b.open = std::stod(f[1]);
            b.high = std::stod(f[2]);
            b.low = std::stod(f[3]);
            b.close = std::stod(f[4]);
            b.volume = std::stod(f[5]);
        } catch (...) {
            continue;
        }
        if (b.close > 0.0 && b.high >= b.low) bars.push_back(b);
    }
    ok = bars.size() > 10;
    return bars;
}

// Donchian breakout with symmetric long/short. Entry channel of `entry_n`
// bars, exit channel of entry_n/2 bars. Position is +1, -1 or 0.
// Trades at the open of the bar after the signal, which is why the loop reads
// bar i-1's close against the channel formed by bars before it.
Result run(const std::vector<Bar>& bars, std::size_t begin, std::size_t end,
           int entry_n, double fee_bps, double starting_equity,
           bool vol_target = false, double target_sigma = 0.010) {
    Result r;
    if (end <= begin + static_cast<std::size_t>(entry_n) + 2) return r;

    const double fee = fee_bps / 10000.0;
    const int exit_n = std::max(2, entry_n / 2);
    double equity = starting_equity;
    double peak = starting_equity;
    double position = 0.0;      // units of base asset, signed
    double entry_price = 0.0;
    int side = 0;               // +1 long, -1 short, 0 flat

    const auto channel = [&](std::size_t i, int n, bool want_high) {
        // Highest high or lowest low over the n bars that END BEFORE the
        // decision bar i-1, i.e. bars [i-1-n, i-2]. Including bar i-1 would
        // make close[i-1] <= channel high by construction and no breakout
        // could ever trigger.
        const std::size_t last = i - 2;
        std::size_t first = (i >= static_cast<std::size_t>(n) + 1)
                                ? i - 1 - static_cast<std::size_t>(n)
                                : begin;
        if (first < begin) first = begin;
        double best = want_high ? bars[first].high : bars[first].low;
        for (std::size_t j = first + 1; j <= last; ++j) {
            best = want_high ? std::max(best, bars[j].high) : std::min(best, bars[j].low);
        }
        return best;
    };

    const auto close_position = [&](double price) {
        if (side == 0) return;
        const double notional = std::abs(position) * price;
        const double exit_fee = notional * fee;
        equity += side * (price - entry_price) * std::abs(position) - exit_fee;
        r.fees_paid += exit_fee;
        if (side * (price - entry_price) > 0.0) ++r.wins;
        position = 0.0;
        side = 0;
        entry_price = 0.0;
    };

    for (std::size_t i = begin + static_cast<std::size_t>(entry_n) + 2; i < end; ++i) {
        const double px = bars[i].open;

        if (side != 0) {
            const bool hit_exit = side > 0
                ? bars[i - 1].close < channel(i, exit_n, false)
                : bars[i - 1].close > channel(i, exit_n, true);
            if (hit_exit) close_position(px);
        }

        if (side == 0) {
            const double hi = channel(i, entry_n, true);
            const double lo = channel(i, entry_n, false);
            int want = 0;
            if (bars[i - 1].close > hi) want = 1;
            else if (bars[i - 1].close < lo) want = -1;
            if (want != 0) {
                // Volatility targeting only shrinks exposure. When realised
                // sigma exceeds the target, size falls proportionally, which
                // reduces drawdown without changing the signal.
                double exposure = 1.0;
                if (vol_target) {
                    const std::size_t look = 24;
                    if (i > begin + look) {
                        double sum = 0.0;
                        double sum_sq = 0.0;
                        for (std::size_t j = i - look; j < i; ++j) {
                            const double ret = bars[j].close / bars[j - 1].close - 1.0;
                            sum += ret;
                            sum_sq += ret * ret;
                        }
                        const double mean = sum / static_cast<double>(look);
                        const double var = sum_sq / static_cast<double>(look) - mean * mean;
                        const double sigma = var > 0.0 ? std::sqrt(var) : 0.0;
                        if (sigma > 1e-9) {
                            exposure = std::min(1.0, target_sigma / sigma);
                        }
                    }
                }
                const double notional = equity * exposure;
                position = static_cast<double>(want) * (notional / px);
                entry_price = px;
                side = want;
                const double entry_fee = notional * fee;
                equity -= entry_fee;
                r.fees_paid += entry_fee;
                ++r.trades;
            }
        }

        const double mark = equity + side * (bars[i].close - entry_price) * std::abs(position);
        peak = std::max(peak, mark);
        if (peak > 0.0) {
            r.max_drawdown_pct = std::max(r.max_drawdown_pct, (peak - mark) / peak * 100.0);
        }
    }

    close_position(bars[end - 1].close);
    r.net_return_pct = (equity / starting_equity - 1.0) * 100.0;
    r.buy_hold_pct = (bars[end - 1].close / bars[begin].open - 1.0) * 100.0;
    return r;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    if (!parse_args(argc, argv, o)) return 1;
    if (o.help) { print_help(); return 0; }

    bool ok = false;
    const std::vector<Bar> bars = load_bars(o.input, ok);
    if (!ok) {
        std::cerr << "Cannot load bars from " << o.input << "\n";
        return 1;
    }
    if (o.folds < 2) {
        std::cerr << "--folds must be at least 2\n";
        return 1;
    }

    const std::vector<int> grid = {24, 48, 72, 120, 168, 240};
    const std::size_t n = bars.size();
    const std::size_t fold_span = n / static_cast<std::size_t>(o.folds);

    std::ostringstream out;
    out << std::setprecision(6);
    out << "{\n";
    out << "  \"schema_version\": 1,\n";
    out << "  \"strategy\": \"donchian-trend\",\n";
    out << "  \"input\": \"" << o.input << "\",\n";
    out << "  \"bars\": " << n << ",\n";
    out << "  \"fee_bps_per_side\": " << o.fee_bps << ",\n";
    out << "  \"fee_round_trip_bps\": " << o.fee_bps * 2.0 << ",\n";
    out << "  \"grid\": [24, 48, 72, 120, 168, 240],\n";
    out << "  \"folds\": [";

    int positive = 0;
    double compounded = 1.0;
    double bh_compounded = 1.0;
    double sum_oos = 0.0;
    int scored = 0;

    for (int k = 1; k < o.folds; ++k) {
        const std::size_t is_begin = 0;
        const std::size_t is_end = fold_span * static_cast<std::size_t>(k);
        const std::size_t oos_end =
            (k == o.folds - 1) ? n : fold_span * static_cast<std::size_t>(k + 1);

        // Choose the channel length that maximised in-sample net return.
        int best_n = grid.front();
        double best_is = -1e18;
        for (int cand : grid) {
            if (is_end <= is_begin + static_cast<std::size_t>(cand) + 2) continue;
            const Result r = run(bars, is_begin, is_end, cand, o.fee_bps, o.starting_equity,
                                 o.vol_target, o.target_sigma);
            if (r.net_return_pct > best_is) {
                best_is = r.net_return_pct;
                best_n = cand;
            }
        }

        const Result oos = run(bars, is_end, oos_end, best_n, o.fee_bps, o.starting_equity,
                               o.vol_target, o.target_sigma);
        if (oos.net_return_pct > 0.0) ++positive;
        compounded *= (1.0 + oos.net_return_pct / 100.0);
        bh_compounded *= (1.0 + oos.buy_hold_pct / 100.0);
        sum_oos += oos.net_return_pct;
        ++scored;

        if (k > 1) out << ",";
        out << "\n    {\"fold\": " << k
            << ", \"chosen_entry_n\": " << best_n
            << ", \"is_return_pct\": " << best_is
            << ", \"oos_return_pct\": " << oos.net_return_pct
            << ", \"oos_buy_hold_pct\": " << oos.buy_hold_pct
            << ", \"oos_trades\": " << oos.trades
            << ", \"oos_wins\": " << oos.wins
            << ", \"oos_max_drawdown_pct\": " << oos.max_drawdown_pct
            << ", \"oos_fees_paid\": " << oos.fees_paid << "}";
    }
    out << "\n  ],\n";
    out << "  \"oos_compounded_return_pct\": " << (compounded - 1.0) * 100.0 << ",\n";
    out << "  \"oos_buy_hold_compounded_pct\": " << (bh_compounded - 1.0) * 100.0 << ",\n";
    out << "  \"oos_mean_return_pct\": " << (scored > 0 ? sum_oos / scored : 0.0) << ",\n";
    out << "  \"positive_fold_fraction\": "
        << (scored > 0 ? static_cast<double>(positive) / scored : 0.0) << ",\n";
    out << "  \"folds_scored\": " << scored << ",\n";
    out << "  \"gate_positive_folds_60pct\": "
        << ((scored > 0 && static_cast<double>(positive) / scored >= 0.6) ? "true" : "false")
        << "\n";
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
