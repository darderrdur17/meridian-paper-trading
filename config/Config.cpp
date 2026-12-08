#include "config/Config.hpp"

#include <charconv>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>

#include <lowlatency/json.hpp>

#include "common/paths.hpp"

namespace meridian {

using Json = nlohmann::json;

Config Config::defaults() {
    return Config{};
}

namespace {

bool is_number(const Json& value) {
    return value.is_number_integer() || value.is_number_unsigned() || value.is_number_float();
}

template <typename T>
bool get_number(const Json& raw, const char* key, T& out, std::string& error) {
    if (raw.contains(key) == false) {
        return true;
    }
    if (is_number(raw.at(key)) == false) {
        error = std::string("config field must be a number: ") + key;
        return false;
    }
    out = raw.at(key).get<T>();
    return true;
}

bool get_string(const Json& raw, const char* key, std::string& out, std::string& error) {
    if (raw.contains(key) == false) {
        return true;
    }
    if (raw.at(key).is_string() == false) {
        error = std::string("config field must be a string: ") + key;
        return false;
    }
    out = raw.at(key).get<std::string>();
    return true;
}

bool get_bool(const Json& raw, const char* key, bool& out, std::string& error) {
    if (raw.contains(key) == false) {
        return true;
    }
    if (raw.at(key).is_boolean() == false) {
        error = std::string("config field must be a boolean: ") + key;
        return false;
    }
    out = raw.at(key).get<bool>();
    return true;
}

}  // namespace

Config Config::load(const std::string& path, std::string& error) {
    Config config;
    const std::filesystem::path config_path = paths::absolute_config(path);
    config.root = paths::project_root(config_path);

    std::ifstream input(config_path);
    if (input.is_open() == false) {
        error = "cannot open config file: " + path;
        return config;
    }
    Json raw;
    try {
        input >> raw;
    } catch (const std::exception& ex) {
        error = std::string("invalid config JSON: ") + ex.what();
        return config;
    }
    if (raw.is_object() == false) {
        error = "config root must be a JSON object";
        return config;
    }

    try {
        if (get_string(raw, "mode", config.mode, error) == false) return config;
        if (get_string(raw, "symbol", config.symbol, error) == false) return config;
        if (get_string(raw, "data_path", config.data_path, error) == false) return config;
        if (get_string(raw, "db_path", config.db_path, error) == false) return config;
        if (get_string(raw, "audit_path", config.audit_path, error) == false) return config;
        if (get_string(raw, "dashboard_dir", config.dashboard_dir, error) == false) return config;
        if (get_string(raw, "kill_switch_path", config.kill_switch_path, error) == false) return config;
        if (get_string(raw, "exchange_base_url", config.exchange_base_url, error) == false) return config;
        if (get_bool(raw, "testnet", config.testnet, error) == false) return config;
        if (get_number(raw, "feed_staleness_ms", config.feed_staleness_ms, error) == false) return config;
        if (get_string(raw, "heartbeat_path", config.heartbeat_path, error) == false) return config;
        if (get_string(raw, "secrets_source", config.secrets_source, error) == false) return config;
        if (get_string(raw, "compliance_config_path", config.compliance_config_path, error) == false) return config;
        if (get_number(raw, "starting_cash_usdt", config.starting_cash_usdt, error) == false) return config;
        if (get_number(raw, "order_qty", config.order_qty, error) == false) return config;
        if (get_number(raw, "limit_offset_pct", config.limit_offset_pct, error) == false) return config;
        if (get_number(raw, "fee_bps", config.fee_bps, error) == false) return config;
        if (get_string(raw, "fee_profile", config.fee_profile, error) == false) return config;
        if (get_bool(raw, "bps_gate_enabled", config.bps_gate_enabled, error) == false) return config;
        if (get_number(raw, "bps_edge_bps", config.bps_edge_bps, error) == false) return config;
        if (get_number(raw, "bps_band_floor", config.bps_band_floor, error) == false) return config;
        if (get_number(raw, "bps_band_ceil", config.bps_band_ceil, error) == false) return config;
        if (get_number(raw, "bps_min_capture", config.bps_min_capture, error) == false) return config;
        if (get_number(raw, "bps_stability_samples", config.bps_stability_samples, error) == false) return config;
        if (get_number(raw, "bps_window", config.bps_window, error) == false) return config;
        if (get_number(raw, "bps_warmup", config.bps_warmup, error) == false) return config;
        if (get_number(raw, "bps_max_hold_events", config.bps_max_hold_events, error) == false) return config;
        if (get_number(raw, "max_events", config.max_events, error) == false) return config;
        if (get_number(raw, "signal_every_events", config.signal_every_events, error) == false) return config;
        if (get_string(raw, "strategy", config.strategy, error) == false) return config;
        if (get_number(raw, "ladder_levels", config.ladder_levels, error) == false) return config;
        if (get_number(raw, "ladder_step_pct", config.ladder_step_pct, error) == false) return config;
        if (get_bool(raw, "regime_filter_enabled", config.regime_filter_enabled, error) == false) return config;
        if (get_number(raw, "regime_window", config.regime_window, error) == false) return config;
        if (get_number(raw, "regime_min_move_bps", config.regime_min_move_bps, error) == false) return config;
        if (get_number(raw, "regime_max_trend_bps", config.regime_max_trend_bps, error) == false) return config;
        if (get_number(raw, "max_inventory_notional_usdt", config.max_inventory_notional_usdt, error) == false) return config;
        if (get_bool(raw, "flatten_at_end", config.flatten_at_end, error) == false) return config;

        if (raw.contains("risk")) {
            if (raw.at("risk").is_object() == false) {
                error = "config field must be an object: risk";
                return config;
            }
            const Json& risk = raw.at("risk");
            if (get_number(risk, "max_order_notional_usdt", config.risk.max_order_notional_usdt, error) == false) return config;
            if (get_number(risk, "max_position_btc", config.risk.max_position_btc, error) == false) return config;
            if (get_number(risk, "max_daily_loss_usdt", config.risk.max_daily_loss_usdt, error) == false) return config;
            if (get_number(risk, "max_orders_per_minute", config.risk.max_orders_per_minute, error) == false) return config;
            if (get_number(risk, "max_price_deviation_pct", config.risk.max_price_deviation_pct, error) == false) return config;
        }
    } catch (const std::exception& ex) {
        error = std::string("invalid config value: ") + ex.what();
        return config;
    }

    if (config.mode != "paper" && config.mode != "live") {
        error = "mode must be paper or live";
        return config;
    }
    if (config.symbol.empty()) {
        error = "symbol must not be empty";
        return config;
    }
    if (config.starting_cash_usdt <= 0.0) {
        error = "starting_cash_usdt must be positive";
        return config;
    }
    if (config.order_qty <= 0.0) {
        error = "order_qty must be positive";
        return config;
    }
    if (config.limit_offset_pct < 0.0) {
        error = "limit_offset_pct must not be negative";
        return config;
    }
    if (config.fee_bps < 0.0) {
        error = "fee_bps must not be negative";
        return config;
    }
    if (config.max_events < 0) {
        error = "max_events must not be negative";
        return config;
    }
    if (config.signal_every_events <= 0) {
        error = "signal_every_events must be positive";
        return config;
    }
    if (config.strategy != "scalp" && config.strategy != "ladder") {
        error = "strategy must be scalp or ladder";
        return config;
    }
    if (config.ladder_levels < 1 || config.ladder_levels > 10) {
        error = "ladder_levels must be between 1 and 10";
        return config;
    }
    if (config.ladder_step_pct < 0.0) {
        error = "ladder_step_pct must not be negative";
        return config;
    }
    if (config.regime_window < 2) {
        error = "regime_window must be at least 2";
        return config;
    }
    if (config.regime_min_move_bps < 0.0) {
        error = "regime_min_move_bps must not be negative";
        return config;
    }
    if (config.regime_max_trend_bps < 0.0) {
        error = "regime_max_trend_bps must not be negative";
        return config;
    }
    if (config.max_inventory_notional_usdt < 0.0) {
        error = "max_inventory_notional_usdt must not be negative";
        return config;
    }
    if (config.bps_max_hold_events < 0) {
        error = "bps_max_hold_events must not be negative";
        return config;
    }
    if (config.feed_staleness_ms <= 0) {
        error = "feed_staleness_ms must be positive";
        return config;
    }
    if (config.secrets_source != "env") {
        error = "secrets_source must be env";
        return config;
    }
    if (config.risk.max_order_notional_usdt <= 0.0 ||
        config.risk.max_position_btc <= 0.0 ||
        config.risk.max_daily_loss_usdt <= 0.0 ||
        config.risk.max_orders_per_minute <= 0 ||
        config.risk.max_price_deviation_pct < 0.0) {
        error = "risk limits must be positive";
        return config;
    }

    config.data_path = paths::resolve(config.root, config.data_path).string();
    config.db_path = paths::resolve(config.root, config.db_path).string();
    config.audit_path = paths::resolve(config.root, config.audit_path).string();
    config.dashboard_dir = paths::resolve(config.root, config.dashboard_dir).string();
    config.kill_switch_path = paths::resolve(config.root, config.kill_switch_path).string();
    config.heartbeat_path = paths::resolve(config.root, config.heartbeat_path).string();
    config.compliance_config_path = paths::resolve(config.root, config.compliance_config_path).string();
    return config;
}

}  // namespace meridian
