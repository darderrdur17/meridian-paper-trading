#pragma once

// Machine-readable label for a fee profile applied to a replay tape.
//
// The exact rule, kept deliberately simple and deterministic:
//   1. The data source comes from the file name, lowercased. "hyperliquid"
//      wins if present; otherwise "binance" if the name contains "binance",
//      "btcusdt" or "ethusdt"; otherwise "unknown".
//   2. A profile is counterfactual when its name starts with "hl_" and the
//      run is not paper mode on a Hyperliquid-sourced tape. Every other
//      profile is treated as venue-matched by this narrow rule.
//   3. Live startup is forbidden whenever the profile is counterfactual and
//      the mode is not paper. This is a label and a guard, not validation of
//      any venue's fee schedule or of any filled order.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace lowlatency {

inline std::string data_source_from_path(const std::string& path) {
    std::string name = std::filesystem::path(path).filename().string();
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (name.find("hyperliquid") != std::string::npos) {
        return "hyperliquid";
    }
    if (name.find("binance") != std::string::npos ||
        name.find("btcusdt") != std::string::npos ||
        name.find("ethusdt") != std::string::npos) {
        return "binance";
    }
    return "unknown";
}

inline bool fee_venue_counterfactual(const std::string& profile,
                                     const std::string& data_source,
                                     bool paper_mode) {
    const bool hl_profile = profile.rfind("hl_", 0) == 0;
    if (hl_profile == false) {
        return false;
    }
    return paper_mode == false || data_source != "hyperliquid";
}

inline std::string fee_venue_note(const std::string& profile,
                                  const std::string& data_source,
                                  bool counterfactual) {
    if (counterfactual) {
        return "hl_* fee profile models Hyperliquid economics on a non-Hyperliquid tape; "
               "net PnL is a counterfactual simulation, not live validated";
    }
    if (profile.rfind("hl_", 0) == 0 && data_source == "hyperliquid") {
        return "hl_* fee profile matches the Hyperliquid tape; costs are modeled, not live validated";
    }
    return "fee profile matches the Binance tape; costs are modeled, not live validated";
}

inline bool live_start_forbidden(const std::string& profile,
                                 const std::string& data_source,
                                 const std::string& mode) {
    const bool paper_mode = mode == "paper";
    return paper_mode == false && fee_venue_counterfactual(profile, data_source, paper_mode);
}

}  // namespace lowlatency
