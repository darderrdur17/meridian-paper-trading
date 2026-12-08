// Stage 4: fee tier and effective cost model.
//
// Stage 0 established that a 15 bps round trip is the binding constraint. This
// tool answers the only two questions that matter for it: what effective cost
// does a given 30-day volume actually buy, and what volume is needed to reach a
// target cost.
//
// Rate source: Binance official fee schedule, retrieved 2026-12-08. Only
// figures that were verified are encoded. Futures tiers above VIP0 are marked
// unverified in the source research and are deliberately omitted rather than
// guessed.

#include <cstddef>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct Tier {
    std::string name;
    double volume_30d;
    double maker_bps;
    double taker_bps;
    bool verified;
};

// Binance Spot, standard rates before the 25 percent BNB discount.
const std::vector<Tier>& spot_tiers() {
    static const std::vector<Tier> tiers = {
        {"VIP0", 0.0, 10.0, 10.0, true},
        {"VIP1", 1.0e6, 9.0, 10.0, true},
        {"VIP2", 5.0e6, 8.0, 10.0, true},
        {"VIP3", 2.0e7, 4.0, 6.0, true},
        {"VIP4", 7.5e7, 4.0, 5.2, true},
        {"VIP5", 1.5e8, 2.5, 3.1, true},
        {"VIP6", 4.0e8, 2.0, 2.9, true},
        {"VIP7", 8.0e8, 1.9, 2.8, true},
        {"VIP8", 2.0e9, 1.6, 2.5, true},
        {"VIP9", 4.0e9, 1.1, 2.3, true},
    };
    return tiers;
}

struct Options {
    double volume = 0.0;
    double target_bps = 3.0;
    bool bnb_discount = true;
    bool help = false;
};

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
        if (flag == "--volume") { if (!parse_double(value, o.volume)) return false; }
        else if (flag == "--target-bps") { if (!parse_double(value, o.target_bps)) return false; }
        else if (flag == "--bnb") o.bnb_discount = (value == "true" || value == "1");
        else {
            std::cerr << "Unknown flag: " << flag << "\n";
            return false;
        }
    }
    return true;
}

const Tier& tier_for(double volume) {
    const auto& tiers = spot_tiers();
    const Tier* chosen = &tiers.front();
    for (const Tier& t : tiers) {
        if (volume >= t.volume_30d) chosen = &t;
    }
    return *chosen;
}

}  // namespace

int main(int argc, char** argv) {
    Options o;
    if (!parse_args(argc, argv, o)) return 1;
    if (o.help) {
        std::cout << "fee_tiers: Binance spot effective cost by tier\n\n"
                  << "  --volume <X>      30-day volume in USD (default 0)\n"
                  << "  --target-bps <X>  Target round-trip cost (default 3)\n"
                  << "  --bnb <true|false> Apply the 25 percent BNB discount (default true)\n";
        return 0;
    }

    const double factor = o.bnb_discount ? 0.75 : 1.0;

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Binance Spot effective cost"
              << (o.bnb_discount ? " (with 25% BNB discount)" : " (no BNB discount)") << "\n\n";
    std::cout << std::left << std::setw(8) << "tier" << std::right << std::setw(16) << "30d volume"
              << std::setw(12) << "maker bps" << std::setw(12) << "taker bps"
              << std::setw(16) << "round trip bps" << "\n";
    for (const Tier& t : spot_tiers()) {
        std::cout << std::left << std::setw(8) << t.name << std::right
                  << std::setw(16) << static_cast<long long>(t.volume_30d)
                  << std::setw(12) << t.maker_bps * factor
                  << std::setw(12) << t.taker_bps * factor
                  << std::setw(16) << t.maker_bps * factor * 2.0 << "\n";
    }

    const Tier& here = tier_for(o.volume);
    std::cout << "\nAt a 30-day volume of " << static_cast<long long>(o.volume) << " USD:\n";
    std::cout << "  tier            " << here.name << "\n";
    std::cout << "  maker           " << here.maker_bps * factor << " bps\n";
    std::cout << "  round trip      " << here.maker_bps * factor * 2.0 << " bps\n";

    // Cheapest tier that meets the target, and the volume needed to reach it.
    const Tier* best = nullptr;
    for (const Tier& t : spot_tiers()) {
        if (t.maker_bps * factor * 2.0 <= o.target_bps) {
            if (best == nullptr || t.volume_30d < best->volume_30d) best = &t;
        }
    }
    std::cout << "\nTarget round-trip cost of " << o.target_bps << " bps:\n";
    if (best == nullptr) {
        std::cout << "  NOT ACHIEVABLE on Binance Spot at any tier.\n";
    } else {
        std::cout << "  reachable at    " << best->name << "\n";
        std::cout << "  required 30d volume " << static_cast<long long>(best->volume_30d)
                  << " USD\n";
        std::cout << "  multiplier over current volume "
                  << (o.volume > 0.0 ? best->volume_30d / o.volume : 0.0) << "x\n";
    }

    std::cout << "\nUnverified and therefore excluded: Binance USD-M futures tiers above VIP0\n"
                 "(VIP0 is maker 2.0 bps, taker 5.0 bps, so a maker round trip is 4.0 bps).\n"
                 "Hyperliquid perpetuals at base tier are maker 1.5 bps, taker 4.5 bps, with\n"
                 "maker rebate tiers down to -0.3 bps at high maker volume share.\n";
    return 0;
}
