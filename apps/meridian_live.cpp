#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include <lowlatency/json.hpp>

#include "audit/AuditLog.hpp"
#include "common/Signing.hpp"
#include "compliance/ComplianceLedger.hpp"
#include "config/Config.hpp"
#include "exchange/BinanceSpotExchange.hpp"
#include "exchange/MarketDataFeed.hpp"
#include "ops/HealthMonitor.hpp"
#include "ops/Logger.hpp"
#include "reconcile/Reconciler.hpp"
#include "risk/RiskEngine.hpp"
#include "storage/Storage.hpp"

namespace {

using meridian::Json;

std::int64_t system_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

struct Args {
    std::string config_path{"config/live.example.json"};
    bool live_flag{false};
    std::string confirmation;
    int max_events{0};
};

bool parse_args(int argc, char** argv, Args& args, std::string& error) {
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (flag == "--config" && i + 1 < argc) {
            args.config_path = argv[++i];
        } else if (flag == "--live") {
            args.live_flag = true;
        } else if (flag == "--confirm-live-trading" && i + 1 < argc) {
            args.confirmation = argv[++i];
        } else if (flag == "--max-events" && i + 1 < argc) {
            const char* value = argv[++i];
            try {
                args.max_events = std::stoi(value);
            } catch (const std::exception&) {
                error = std::string("invalid --max-events value: ") + value;
                return false;
            }
        } else if (flag == "--help") {
            std::cout << "usage: meridian_live_app --config path --live --confirm-live-trading phrase [--max-events n]\n";
            return false;
        } else {
            error = "unknown argument: " + flag;
            return false;
        }
    }
    return true;
}

bool read_gate(const std::filesystem::path& path, std::string& jurisdiction, std::string& error) {
    std::ifstream input(path);
    if (input.is_open() == false) {
        error = "live gate file not found: " + path.string();
        return false;
    }
    Json gate;
    try {
        input >> gate;
    } catch (const std::exception& ex) {
        error = std::string("invalid live gate JSON: ") + ex.what();
        return false;
    }
    static const char* keys[] = {"testnet_passed", "keys_restricted", "kill_switch_tested",
                                 "audit_valid", "deployment_hardened", "capital_cap_set",
                                 "legal_reviewed", "live_authorized"};
    for (const char* key : keys) {
        if (gate.contains(key) == false || gate[key].is_boolean() == false || gate[key].get<bool>() == false) {
            error = std::string("live gate not satisfied: ") + key;
            return false;
        }
    }
    jurisdiction = gate.value("jurisdiction", std::string{"SG"});
    return true;
}

std::string host_from_url(const std::string& url) {
    const std::string scheme = "https://";
    if (url.rfind(scheme, 0) != 0) return url;
    const std::string rest = url.substr(scheme.size());
    const std::size_t slash = rest.find('/');
    return slash == std::string::npos ? rest : rest.substr(0, slash);
}

std::string feed_ws_url(const meridian::Config& config) {
    const char* host = config.testnet ? "stream.testnet.binance.vision" : "stream.binance.com";
    std::string symbol = config.symbol;
    std::transform(symbol.begin(), symbol.end(), symbol.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return std::string{"wss://"} + host + "/ws/" + symbol + "@aggTrade";
}

bool should_trade(const std::deque<double>& prices, double last, double position,
                  double qty, double offset, std::string& side, double& price) {
    (void)qty;
    if (prices.size() < 20 || last <= 0.0) return false;
    double sum = 0.0;
    for (double value : prices) sum += value;
    const double mean = sum / static_cast<double>(prices.size());
    if (last < mean * (1.0 - offset)) {
        side = "BUY";
        price = last * (1.0 - offset);
        return true;
    }
    if (last > mean * (1.0 + offset) && position > 1e-12) {
        side = "SELL";
        price = last * (1.0 + offset);
        return true;
    }
    return false;
}

bool write_summary(const std::filesystem::path& path, const Json& value, std::string& error) {
    std::ofstream output(path.string() + ".tmp", std::ios::trunc);
    output << value.dump(2) << "\n";
    output.flush();
    if (output.good() == false) {
        error = "cannot write live summary";
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(path.string() + ".tmp", path, ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    Args args;
    std::string error;
    if (parse_args(argc, argv, args, error) == false) {
        if (error.empty() == false) {
            std::cerr << error << "\n";
            return 2;
        }
        return 0;
    }
    if (args.live_flag == false) {
        std::cerr << "live mode requires --live\n";
        return 2;
    }
    if (args.confirmation != "I UNDERSTAND LIVE TRADING RISKS REAL CAPITAL") {
        std::cerr << "live mode requires the exact confirmation phrase\n";
        return 2;
    }

    const auto config = meridian::Config::load(args.config_path, error);
    if (error.empty() == false) {
        std::cerr << "config error: " << error << "\n";
        return 2;
    }
    if (config.is_live() == false) {
        std::cerr << "config mode must be live\n";
        return 2;
    }

    std::string jurisdiction;
    const std::filesystem::path gate_path = config.root / "state" / "live_gate.json";
    if (read_gate(gate_path, jurisdiction, error) == false) {
        std::cerr << "live gate: " << error << "\n";
        return 2;
    }
    if (meridian::ops::Logger::init((config.root / "results" / "meridian_live.log").string(), error) == false) {
        std::cerr << "logger error: " << error << "\n";
        return 2;
    }
    meridian::ops::Logger::log("info", "live_preflight_started", Json{{"host", host_from_url(config.exchange_base_url)}});

    const meridian::ExchangeSecrets secrets = meridian::SecretsLoader::load(config.secrets_source, error);
    if (error.empty() == false) {
        std::cerr << "secrets error: " << error << "\n";
        return 2;
    }

    const std::set<std::string> hosts{"api.binance.com", "testnet.binance.vision",
                                       "data-api.binance.vision", "stream.binance.com",
                                       "stream.testnet.binance.vision"};
    auto http = std::make_shared<meridian::net::OpenSslHttpTransport>(hosts);
    auto ws = std::make_shared<meridian::net::OpenSslWsTransport>(hosts);
    meridian::BinanceSpotExchange exchange(config.exchange_base_url, secrets, http, ws, system_ms);
    meridian::BinanceMarketData feed(feed_ws_url(config), ws, config.feed_staleness_ms, system_ms);
    meridian::RiskEngine risk(config.risk);
    meridian::AuditLog audit(config.audit_path);
    meridian::Storage storage(config.db_path);
    if (storage.open(error) == false || storage.init_schema(error) == false || storage.health(error) == false) {
        std::cerr << "storage error: " << error << "\n";
        return 3;
    }
    if (audit.chain_error()) {
        std::cerr << "audit error: " << audit.last_error() << "\n";
        return 3;
    }

    meridian::OrderManager orders(exchange, risk, audit, storage);
    meridian::Reconciler reconciler;
    meridian::ops::HealthMonitor health(config.heartbeat_path, system_ms);
    meridian::ComplianceLedger compliance(storage);
    audit.set_clock(system_ms());
    audit.append("live_preflight", Json{{"jurisdiction", jurisdiction}, {"testnet", config.testnet}});

    if (exchange.start_user_stream(error) == false || feed.connect(error) == false) {
        std::cerr << "stream error: " << error << "\n";
        audit.append("run_failed", Json{{"reason", error}});
        return 3;
    }
    reconciler.reconcile(orders, exchange, risk, audit, "startup");
    if (risk.halted()) {
        std::cerr << "startup reconciliation halted trading\n";
        return 3;
    }

    std::deque<double> prices;
    std::uint64_t events = 0;
    std::uint64_t signals = 0;
    std::uint64_t accepted = 0;
    std::uint64_t rejected = 0;
    bool failed = false;
    while (args.max_events == 0 || static_cast<int>(events) < args.max_events) {
        lowlatency::TradeEvent event;
        std::string feed_error;
        if (feed.next(event, feed_error) == false) {
            error = "market data error: " + feed_error;
            failed = true;
            break;
        }
        ++events;
        const std::int64_t now = system_ms();
        audit.set_clock(event.timestamp_ms);
        orders.set_clock(event.timestamp_ms);
        exchange.on_market_price(event.price, event.timestamp_ms);
        orders.apply_updates(exchange.poll_updates());
        prices.push_back(event.price);
        if (prices.size() > 240) prices.pop_front();

        if (feed.is_stale()) {
            health.record_stale();
            risk.set_halted(true);
            audit.append("feed_stale", Json{{"last_event_ms", feed.last_event_ms()}});
        }
        if (events % 100 == 0) {
            health.heartbeat(risk.halted() ? meridian::ops::HealthState::Halted
                                           : meridian::ops::HealthState::Healthy,
                             risk.halted() ? "halted" : "ok");
            if (std::filesystem::exists(config.kill_switch_path)) {
                risk.set_halted(true);
                audit.append("trading_halted", Json{{"reason", "kill switch file"}});
                for (const auto& record : orders.open_orders()) {
                    std::string cancel_error;
                    orders.cancel(record.request.client_order_id, cancel_error);
                }
            }
        }
        if (events % 1000 == 0) {
            reconciler.reconcile(orders, exchange, risk, audit, "periodic");
            if (audit.write_failed() || audit.chain_error() || storage.health(error) == false) {
                failed = true;
                risk.set_halted(true);
                break;
            }
        }
        if (risk.halted()) continue;

        if (static_cast<int>(events) % config.signal_every_events != 0) continue;
        std::string side;
        double limit_price = 0.0;
        if (should_trade(prices, event.price, orders.position_btc(), config.order_qty,
                         config.limit_offset_pct, side, limit_price) == false) {
            continue;
        }
        ++signals;
        meridian::OrderRequest request;
        request.client_order_id = "LIVE-" + std::to_string(signals);
        request.symbol = config.symbol;
        request.side = side;
        request.type = "LIMIT";
        request.price = limit_price;
        request.qty = config.order_qty;
        request.created_ms = event.timestamp_ms;
        if (compliance.check_order(request.client_order_id, jurisdiction, false, false, now, error) == false) {
            ++rejected;
            audit.append("compliance_rejected", Json{{"reason", error}});
            continue;
        }
        if (orders.submit(request, error)) {
            ++accepted;
            if (request.side == "BUY") {
                compliance.record_tax_lot(request.client_order_id, request.symbol, request.qty,
                                          request.price, 0.0, now, error);
            }
            meridian::ops::Logger::log("info", "order_submitted",
                                       Json{{"client_order_id", request.client_order_id},
                                            {"side", request.side}});
        } else {
            ++rejected;
        }
    }

    if (failed == false) {
        reconciler.reconcile(orders, exchange, risk, audit, "shutdown");
    } else {
        audit.append("run_failed", Json{{"reason", error}});
        meridian::ops::Logger::log("error", "run_failed", Json{{"reason", error}});
    }
    health.heartbeat(risk.halted() || failed ? meridian::ops::HealthState::Halted
                                             : meridian::ops::HealthState::Healthy,
                     failed ? error : "stopped");

    Json summary = Json::object();
    summary["events"] = events;
    summary["signals"] = signals;
    summary["accepted"] = accepted;
    summary["rejected"] = rejected;
    summary["halted"] = risk.halted();
    summary["failed"] = failed;
    summary["error"] = error;
    summary["health"] = health.snapshot();
    std::string summary_error;
    write_summary(config.root / "results" / "meridian_live_summary.json", summary, summary_error);
    std::cout << summary.dump(2) << "\n";

    std::string audit_error;
    const bool audit_ok = failed == false && audit.verify(audit_error);
    return failed || audit_ok == false ? 3 : 0;
}
