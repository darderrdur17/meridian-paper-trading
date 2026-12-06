#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

#include "risk/RiskEngine.hpp"

namespace meridian {

struct Config {
    std::string mode{"paper"};
    std::string symbol{"BTCUSDT"};
    std::filesystem::path root;
    std::string data_path{"data/btcusdt_2026-12-05_30m.csv"};
    std::string db_path{"results/meridian.db"};
    std::string audit_path{"results/audit.jsonl"};
    std::string dashboard_dir{"web/public"};
    std::string kill_switch_path{"results/KILL_SWITCH"};
    std::string exchange_base_url{"https://testnet.binance.vision"};
    bool testnet{true};
    std::int64_t feed_staleness_ms{30000};
    std::string heartbeat_path{"results/heartbeat.json"};
    std::string secrets_source{"env"};
    std::string compliance_config_path{"config/compliance.example.yaml"};
    double starting_cash_usdt{10000.0};
    double order_qty{0.001};
    double limit_offset_pct{0.0002};
    int max_events{0};
    int signal_every_events{200};
    RiskLimits risk{RiskEngine::defaults()};

    bool is_live() const { return mode == "live"; }

    static Config defaults();
    static Config load(const std::string& path, std::string& error);
};

}  // namespace meridian
