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
    // Per-fill fee in basis points. Defaults to Binance Spot VIP0 with the
    // BNB discount (7.5 bps). Set to 0.0 only for explicitly labelled
    // frictionless comparisons.
    double fee_bps{7.5};
    // Named fee stack. When set, overrides fee_bps with the composed cost.
    // Permitted values: spot_vip0, spot_vip0_bnb, futures_vip0, hl_base,
    // hl_staked, hl_rebate.
    std::string fee_profile{"spot_vip0_bnb"};
    // Cost-floor gate. Disabled by default so published behaviour is unchanged.
    bool bps_gate_enabled{false};
    double bps_edge_bps{3.0};
    double bps_band_floor{1.0};
    double bps_band_ceil{3.0};
    double bps_min_capture{0.5};
    int bps_stability_samples{20};
    int bps_window{5000};
    int bps_warmup{500};
    // Maximum holding period for the cost-floor gate, in event indexes.
    int bps_max_hold_events{2000};
    int max_events{0};
    int signal_every_events{200};
    // Order placement shape. "scalp" submits one limit order per signal, which
    // is the original behaviour; "ladder" rests several orders per side so a
    // user can hold multiple concurrent quotes.
    std::string strategy{"scalp"};
    int ladder_levels{3};
    double ladder_step_pct{0.0002};
    // Goldilocks tape filter. Disabled by default so existing runs are
    // unchanged: a signal needs enough movement to pay for cost but not so
    // much that it is a trend.
    bool regime_filter_enabled{false};
    int regime_window{200};
    double regime_min_move_bps{8.0};
    double regime_max_trend_bps{15.0};
    // Hard cap on held inventory value. Zero disables the cap.
    double max_inventory_notional_usdt{0.0};
    // Close any open position with a MARKET order after the tape ends so the
    // published PnL is not dominated by an unrealised mark.
    bool flatten_at_end{true};
    RiskLimits risk{RiskEngine::defaults()};

    bool is_live() const { return mode == "live"; }

    static Config defaults();
    static Config load(const std::string& path, std::string& error);
};

}  // namespace meridian
