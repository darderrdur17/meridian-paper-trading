#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <lowlatency/CsvTradeSource.hpp>
#include <lowlatency/LatencyRecorder.hpp>
#include <lowlatency/SpscRingBuffer.hpp>
#include <lowlatency/json.hpp>

#include "audit/AuditLog.hpp"
#include "common/paths.hpp"
#include "config/Config.hpp"
#include "exchange/SimulatedExchange.hpp"
#include <lowlatency/BpsGate.hpp>
#include <lowlatency/FeeStack.hpp>
#include <lowlatency/FeeVenue.hpp>
#include <lowlatency/LatencySampling.hpp>
#include <lowlatency/RegimeFilter.hpp>
#include "execution/OrderManager.hpp"
#include "reconcile/Reconciler.hpp"
#include "risk/RiskEngine.hpp"
#include "storage/Storage.hpp"

namespace {

using meridian::Json;

struct Arguments {
    std::string config_path{"config/meridian.json"};
    std::string live_confirmation;
    bool live_flag{false};
};

bool parse_arguments(int argc, char** argv, Arguments& args, std::string& error) {
    for (int i = 1; i < argc; ++i) {
        const std::string flag = argv[i];
        if (flag == "--config") {
            if (i + 1 >= argc) {
                error = "--config requires a path";
                return false;
            }
            args.config_path = argv[++i];
        } else if (flag == "--live") {
            args.live_flag = true;
        } else if (flag == "--confirm-live-trading") {
            if (i + 1 >= argc) {
                error = "--confirm-live-trading requires a phrase";
                return false;
            }
            args.live_confirmation = argv[++i];
        } else if (flag == "--help") {
            std::cout << "usage: meridian [--config path] [--live] [--confirm-live-trading phrase]\n";
            return false;
        } else {
            error = "unknown argument: " + flag;
            return false;
        }
    }
    return true;
}

std::int64_t system_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::int64_t trading_day(std::int64_t timestamp_ms) {
    return timestamp_ms / 86400000LL;
}

bool write_json_atomic(const std::filesystem::path& path, const Json& value, std::string& error) {
    if (path.parent_path().empty() == false) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            error = "cannot create directory " + path.parent_path().string() + ": " + ec.message();
            return false;
        }
    }
    const std::filesystem::path temp = path.string() + ".tmp";
    {
        std::ofstream output(temp, std::ios::trunc);
        output << value.dump(2) << "\n";
        output.flush();
        if (output.good() == false) {
            error = "cannot write " + path.string();
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        error = "cannot rename " + temp.string() + " to " + path.string() + ": " + ec.message();
        return false;
    }
    return true;
}

// Named fee stacks. Stacking is permitted by design: it is the only route to
// the sub-1 bps costs that make a thin edge viable, so the profiles below
// compose a base rate with token discounts and maker rebates.
lowlatency::FeeStackConfig fee_stack_for(const std::string& profile) {
    using lowlatency::FeeLayer;
    lowlatency::FeeStackConfig cfg;
    cfg.venue = profile;
    if (profile == "spot_vip0") {
        cfg.base_maker_bps = 10.0;
    } else if (profile == "spot_vip0_bnb") {
        cfg.base_maker_bps = 10.0;
        cfg.layers.push_back(FeeLayer{"bnb_25pct", 0.75, 0.0,
                                      "binance fee schedule 2026-12-08", true});
    } else if (profile == "futures_vip0") {
        cfg.base_maker_bps = 2.0;
    } else if (profile == "hl_base") {
        cfg.base_maker_bps = 1.5;
    } else if (profile == "hl_staked") {
        cfg.base_maker_bps = 1.5;
        cfg.layers.push_back(FeeLayer{"hype_stake_40pct", 0.60, 0.0,
                                      "hyperliquid docs 2026-12-08", true});
    } else if (profile == "hl_rebate") {
        cfg.base_maker_bps = 1.5;
        cfg.layers.push_back(FeeLayer{"hype_stake_40pct", 0.60, 0.0,
                                      "hyperliquid docs 2026-12-08", true});
        cfg.layers.push_back(FeeLayer{"maker_rebate", 1.0, -0.30,
                                      "hyperliquid docs 2026-12-08", true});
    } else {
        // Unknown profile: fall back to spot with the BNB discount rather than
        // silently assuming a favourable rate.
        cfg.base_maker_bps = 10.0;
        cfg.layers.push_back(FeeLayer{"bnb_25pct", 0.75, 0.0, "fallback", false});
    }
    return cfg;
}

struct Signal {
    bool should_trade{false};
    bool regime_rejected{false};
    std::string side;
    double price{0.0};
    double qty{0.0};
};

Signal make_signal(const std::deque<double>& prices,
                   double last_price,
                   double position_btc,
                   double order_qty,
                   double offset_pct,
                   bool regime_filter_enabled,
                   int regime_window,
                   double min_move_bps,
                   double max_trend_bps) {
    Signal signal;
    if (prices.size() < 20 || last_price <= 0.0) {
        return signal;
    }
    if (regime_filter_enabled) {
        double move_bps = 0.0;
        if (lowlatency::regime_rejects(prices, last_price, regime_window, min_move_bps,
                                       max_trend_bps, move_bps)) {
            signal.regime_rejected = true;
            return signal;
        }
    }
    double sum = 0.0;
    for (double price : prices) {
        sum += price;
    }
    const double mean = sum / static_cast<double>(prices.size());
    if (last_price < mean * (1.0 - offset_pct)) {
        signal = Signal{true, false, "BUY", last_price * (1.0 - offset_pct), order_qty};
    } else if (last_price > mean * (1.0 + offset_pct) && position_btc > 1e-12) {
        signal = Signal{true, false, "SELL", last_price * (1.0 + offset_pct), order_qty};
    }
    return signal;
}

}  // namespace

int main(int argc, char** argv) {
    Arguments args;
    std::string error;
    if (parse_arguments(argc, argv, args, error) == false) {
        if (error.empty() == false) {
            std::cerr << error << "\n";
            return 2;
        }
        return 0;
    }

    const auto config = meridian::Config::load(args.config_path, error);
    if (error.empty() == false) {
        std::cerr << "config error: " << error << "\n";
        return 2;
    }

    // Label the venue before any exchange, audit or storage object exists.
    // A modeled Hyperliquid fee on Binance tape must never be paired with a
    // live config, even if the existing live triple gate were misused.
    const std::string data_source = lowlatency::data_source_from_path(config.data_path);
    const bool fee_venue_counterfactual = lowlatency::fee_venue_counterfactual(
        config.fee_profile, data_source, config.mode == "paper");
    if (lowlatency::live_start_forbidden(config.fee_profile, data_source, config.mode)) {
        std::cerr << "refusing to start: fee_profile " << config.fee_profile
                  << " is counterfactual for data source " << data_source
                  << " and cannot be used with mode=" << config.mode << "\n";
        return 2;
    }

    if (config.is_live()) {
        if (args.live_flag == false) {
            std::cerr << "live mode requires the --live flag\n";
            return 2;
        }
        if (args.live_confirmation != "I UNDERSTAND LIVE TRADING RISKS REAL CAPITAL") {
            std::cerr << "live mode requires --confirm-live-trading with the exact phrase\n";
            return 2;
        }
        std::cerr << "live gateway is intentionally not enabled in this build; "
                     "meridian cannot place real orders\n";
        return 2;
    }

    if (args.live_flag) {
        std::cerr << "warning: --live ignored; config mode is paper and this build "
                     "cannot place real orders\n";
    }

    std::error_code path_ec;
    if (std::filesystem::exists(config.data_path, path_ec) == false || path_ec) {
        std::cerr << "input data file not found: " << config.data_path << "\n";
        return 2;
    }

    // Compose the named fee stack. This overrides the flat fee_bps so stacking
    // is applied consistently wherever the cost is reported.
    const lowlatency::FeeStack fee_stack(fee_stack_for(config.fee_profile));
    const double effective_fee_bps = fee_stack.effective_bps();

    lowlatency::BpsGateConfig gate_cfg;
    gate_cfg.fee_bps = effective_fee_bps;
    gate_cfg.edge_bps = config.bps_edge_bps;
    gate_cfg.band_floor_bps = config.bps_band_floor;
    gate_cfg.band_ceil_bps = config.bps_band_ceil;
    gate_cfg.min_capture_bps = config.bps_min_capture;
    gate_cfg.stability_samples = static_cast<std::size_t>(std::max(1, config.bps_stability_samples));
    gate_cfg.window = static_cast<std::size_t>(std::max(1, config.bps_window));
    gate_cfg.warmup = static_cast<std::size_t>(std::max(0, config.bps_warmup));
    gate_cfg.max_hold_events = static_cast<std::uint64_t>(
        std::max(0, config.bps_max_hold_events));
    lowlatency::BpsGate bps_gate(gate_cfg);
    // The signal quotes limit_offset_pct away from the last price, so that
    // offset is the half spread it can capture per fill.
    const double capture_bps = config.limit_offset_pct * 10000.0;

    meridian::SimulatedExchange exchange(config.starting_cash_usdt);
    exchange.set_fee_bps(effective_fee_bps);
    meridian::RiskEngine risk(config.risk);
    meridian::AuditLog audit(config.audit_path);
    meridian::Storage storage(config.db_path);
    if (storage.open(error) == false || storage.init_schema(error) == false ||
        storage.health(error) == false) {
        std::cerr << "storage error: " << error << "\n";
        return 2;
    }

    const std::vector<std::string> existing_ids = storage.client_ids();
    if (existing_ids.empty() == false) {
        std::cerr << "warning: " << existing_ids.size()
                  << " order(s) from a previous run already exist in " << config.db_path
                  << "; duplicate client order ids will be suppressed (see duplicate_suppressed"
                  << " events in the audit log) and this run may produce 0 fills."
                  << " Use scripts/run_paper.sh for a clean run.\n";
    }
    if (audit.chain_error()) {
        std::cerr << "audit error: " << audit.last_error() << "\n";
        return 3;
    }

    meridian::OrderManager orders(exchange, risk, audit, storage);
    meridian::Reconciler reconciler;
    audit.set_clock(system_ms());
    audit.append("run_started", Json{{"mode", config.mode},
                                     {"symbol", config.symbol},
                                     {"config", args.config_path},
                                     {"root", config.root.string()}});

    if (std::filesystem::exists(config.kill_switch_path)) {
        risk.set_halted(true);
        audit.append("trading_halted", Json{{"reason", "kill switch armed at start"}});
    }

    lowlatency::SpscRingBuffer<lowlatency::TradeEvent, 65536> ring;
    lowlatency::CsvTradeSource source(config.data_path,
                                      static_cast<std::size_t>(config.max_events));
    std::atomic<bool> done{false};
    std::atomic<bool> stop{false};
    lowlatency::CsvTradeSource::ParseResult parse_result;

    std::thread producer([&]() {
        parse_result = source.produce(ring, stop);
        done.store(true, std::memory_order_release);
    });

    lowlatency::LatencyRecorder latency;
    latency.reserve(static_cast<std::size_t>(
        config.max_events > 0 ? config.max_events : 100000));
    std::vector<std::uint64_t> market_samples;
    std::vector<std::uint64_t> risk_samples;
    std::vector<std::uint64_t> signal_samples;
    market_samples.reserve(latency.samples().capacity());
    risk_samples.reserve(latency.samples().capacity());
    signal_samples.reserve(latency.samples().capacity());

    std::deque<double> prices;
    std::uint64_t events = 0;
    // Signals are counted when the strategy produces them; order ids use their
    // own counter so the two numbers stay independent and ids stay gap-free.
    std::uint64_t signals_generated = 0;
    std::uint64_t next_order_id = 0;
    std::uint64_t accepted_orders = 0;
    std::uint64_t risk_rejected = 0;
    std::uint64_t post_only_rejected = 0;
    std::uint64_t bps_blocked = 0;
    std::uint64_t regime_filtered = 0;
    std::uint64_t inventory_capped = 0;
    std::uint64_t forced_flatten = 0;
    std::uint64_t end_of_run_flatten = 0;
    std::string end_of_run_flatten_error;
    // Gate lifecycle state. Both flags are driven by order state and event
    // indexes only, never by wall time.
    bool was_in_position = false;
    bool flatten_pending = false;
    std::string flatten_order_id;
    std::uint64_t last_price_event = 0;
    std::int64_t last_ts_ms = 0;
    double last_price = 0.0;
    std::int64_t current_day = -1;
    bool runtime_failed = false;
    std::string runtime_error;

    while (true) {
        lowlatency::TradeEvent event;
        if (ring.try_pop(event)) {
            const auto t0 = std::chrono::steady_clock::now();
            std::uint64_t market_ns = 0;
            std::uint64_t risk_ns = 0;
            std::uint64_t signal_ns = 0;
            last_price = event.price;
            last_ts_ms = event.timestamp_ms;
            audit.set_clock(last_ts_ms);
            orders.set_clock(last_ts_ms);

            const std::int64_t day = trading_day(last_ts_ms);
            if (current_day < 0) {
                current_day = day;
            } else if (day != current_day) {
                current_day = day;
                orders.reset_daily_pnl();
            }

            exchange.on_market_price(last_price, last_ts_ms);
            last_price_event = events;
            orders.apply_updates(exchange.poll_updates());
            const double position_btc = orders.position_btc();
            // A position that returns to flat closes the gate's holding state.
            if (was_in_position && position_btc <= 1e-12) {
                bps_gate.on_exit();
                flatten_pending = false;
                flatten_order_id.clear();
            }
            was_in_position = position_btc > 1e-12;
            // A flatten rejected by the exchange is no longer open, so allow a
            // fresh attempt instead of leaving the position stranded.
            if (flatten_pending) {
                bool flatten_still_open = false;
                for (const meridian::OrderRecord& open : orders.open_orders()) {
                    if (open.request.client_order_id == flatten_order_id) {
                        flatten_still_open = true;
                        break;
                    }
                }
                if (flatten_still_open == false) {
                    flatten_pending = false;
                    flatten_order_id.clear();
                }
            }
            prices.push_back(last_price);
            if (prices.size() > 240) {
                prices.pop_front();
            }
            market_ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - t0).count());

            const auto risk_start = std::chrono::steady_clock::now();
            if (events % 100 == 0 && std::filesystem::exists(config.kill_switch_path) &&
                risk.halted() == false) {
                risk.set_halted(true);
                audit.append("trading_halted", Json{{"reason", "kill switch file"}});
            }
            if (events % 1000 == 0) {
                if (audit.write_failed() || audit.chain_error()) {
                    runtime_failed = true;
                    runtime_error = "audit failure: " + audit.last_error();
                    risk.set_halted(true);
                    break;
                }
                if (storage.health(runtime_error) == false) {
                    runtime_failed = true;
                    runtime_error = "storage failure: " + runtime_error;
                    risk.set_halted(true);
                    break;
                }
                reconciler.reconcile(orders, exchange, risk, audit);
            }

            // The gate's exit side is evaluated on every event with the event
            // index as its clock. A forced flatten is a single resting order:
            // flatten_pending stops a rejection or a slow fill from producing
            // one new order on every event. The flatten is always full size,
            // since a partial exit would not end the holding period.
            const bool must_flatten = bps_gate.should_exit(capture_bps, events, risk.halted());
            if (must_flatten && flatten_pending == false && position_btc > 1e-12 &&
                risk.halted() == false) {
                const double flatten_price = last_price * (1.0 + config.limit_offset_pct);
                if (flatten_price > last_price) {
                    meridian::OrderRequest request;
                    request.client_order_id = "CLI-" + std::to_string(++next_order_id);
                    request.symbol = config.symbol;
                    request.side = "SELL";
                    request.type = "LIMIT";
                    request.price = flatten_price;
                    request.qty = position_btc;
                    request.created_ms = last_ts_ms;
                    const std::string submitted_id = request.client_order_id;
                    const bool accepted = orders.submit(request, error);
                    if (accepted) {
                        ++accepted_orders;
                        ++forced_flatten;
                        flatten_pending = true;
                        flatten_order_id = submitted_id;
                    } else {
                        ++risk_rejected;
                    }
                    audit.append(accepted ? "forced_flatten" : "forced_flatten_rejected",
                                 Json{{"price", flatten_price},
                                      {"qty", position_btc},
                                      {"reason", accepted ? "" : error}});
                } else {
                    ++post_only_rejected;
                }
            }
            risk_ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - risk_start).count());

            const auto signal_start = std::chrono::steady_clock::now();
            // Feed the gate every event so its distribution comes from the
            // whole stream rather than only from signal points.
            bps_gate.observe(effective_fee_bps, capture_bps, events);
            if (static_cast<int>(events) % config.signal_every_events == 0) {
                const Signal signal = make_signal(prices, last_price, position_btc,
                                                  config.order_qty, config.limit_offset_pct,
                                                  config.regime_filter_enabled,
                                                  config.regime_window,
                                                  config.regime_min_move_bps,
                                                  config.regime_max_trend_bps);
                if (signal.regime_rejected) {
                    ++regime_filtered;
                }
                if (signal.should_trade) {
                    // Counted before any gate or post-only check so the figure
                    // reports what the strategy produced rather than what
                    // survived execution.
                    ++signals_generated;
                    const bool gate_allows =
                        !config.bps_gate_enabled ||
                        bps_gate.decide(events, last_price_event) ==
                            lowlatency::GateDecision::Allow;
                    if (!gate_allows) {
                        ++bps_blocked;
                    } else {
                        const bool ladder = config.strategy == "ladder";
                        // A ladder rests several orders per side, so cap the
                        // level count by the position headroom the risk engine
                        // would enforce anyway. This keeps a SELL ladder from
                        // resting more size than is actually held.
                        int levels = 1;
                        if (ladder) {
                            const double headroom = signal.side == "BUY"
                                                        ? config.risk.max_position_btc -
                                                              orders.position_btc()
                                                        : orders.position_btc();
                            const int affordable =
                                headroom > 0.0
                                    ? static_cast<int>(std::floor(headroom / signal.qty + 1e-9))
                                    : 0;
                            levels = std::min(config.ladder_levels, std::max(0, affordable));
                        }

                        bool entered_this_signal = false;
                        for (int level = 0; level < levels; ++level) {
                            // Level 0 of a ladder is the scalp quote; deeper
                            // levels step further away from the touch.
                            const double price =
                                ladder
                                    ? (signal.side == "BUY"
                                           ? last_price * (1.0 - config.limit_offset_pct -
                                                           level * config.ladder_step_pct)
                                           : last_price * (1.0 + config.limit_offset_pct +
                                                           level * config.ladder_step_pct))
                                    : signal.price;
                            // Post-only guard, applied to every order
                            // individually. A passive quote must sit behind the
                            // market: a BUY strictly below the last price, a
                            // SELL strictly above it. Anything that would cross
                            // is dropped rather than sent, so the strategy can
                            // never accidentally pay the taker fee.
                            const bool would_cross =
                                (signal.side == "BUY" && price >= last_price) ||
                                (signal.side == "SELL" && price <= last_price);
                            if (would_cross) {
                                ++post_only_rejected;
                                audit.append("post_only_rejected",
                                             Json{{"side", signal.side},
                                                  {"price", price},
                                                  {"last_price", last_price}});
                                continue;
                            }
                            // The gate decays size under a sustained low cost.
                            // A zero multiplier means no order at all.
                            const double size_multiplier = bps_gate.size_multiplier();
                            if (size_multiplier <= 0.0) {
                                continue;
                            }
                            const double qty = signal.qty * size_multiplier;
                            if (signal.side == "BUY" &&
                                config.max_inventory_notional_usdt > 0.0 &&
                                (position_btc + qty) * price >
                                    config.max_inventory_notional_usdt) {
                                ++inventory_capped;
                                audit.append("inventory_capped",
                                             Json{{"side", signal.side},
                                                  {"price", price},
                                                  {"qty", qty}});
                                continue;
                            }
                            meridian::OrderRequest request;
                            request.client_order_id = "CLI-" + std::to_string(++next_order_id);
                            request.symbol = config.symbol;
                            request.side = signal.side;
                            request.type = "LIMIT";
                            request.price = price;
                            request.qty = qty;
                            request.created_ms = last_ts_ms;
                            const bool accepted = orders.submit(request, error);
                            if (accepted) {
                                ++accepted_orders;
                                entered_this_signal = true;
                            } else {
                                ++risk_rejected;
                            }
                            audit.append(accepted ? "signal_accepted" : "signal_rejected",
                                         Json{{"side", signal.side},
                                              {"price", price},
                                              {"reason", accepted ? "" : error}});
                        }
                        // One signal is one gate entry, even when a ladder
                        // rests several orders for it.
                        if (entered_this_signal) {
                            bps_gate.on_entry(events);
                        }
                    }
                }
            }
            signal_ns = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - signal_start).count());

            const auto t1 = std::chrono::steady_clock::now();
            latency.record(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
            market_samples.push_back(market_ns);
            risk_samples.push_back(risk_ns);
            signal_samples.push_back(signal_ns);
            ++events;
            continue;
        }
        if (done.load(std::memory_order_acquire) && ring.empty()) {
            break;
        }
        std::this_thread::yield();
    }

    stop.store(true, std::memory_order_release);
    producer.join();
    if (runtime_failed == false) {
        if (config.flatten_at_end && last_price > 0.0 && orders.position_btc() > 1e-12) {
            // Resting orders would compete with the close for the same
            // inventory, so cancel them before sending the MARKET sell.
            std::string cancel_error;
            for (const meridian::OrderRecord& open : orders.open_orders()) {
                if (orders.cancel(open.request.client_order_id, cancel_error) == false) {
                    audit.append("end_of_run_cancel_failed",
                                 Json{{"client_order_id", open.request.client_order_id},
                                      {"reason", cancel_error}});
                }
            }
            const double close_qty = orders.position_btc();
            meridian::OrderRequest request;
            request.client_order_id = "CLI-" + std::to_string(++next_order_id);
            request.symbol = config.symbol;
            request.side = "SELL";
            request.type = "MARKET";
            request.price = last_price;
            request.qty = close_qty;
            request.created_ms = last_ts_ms;
            const bool accepted = orders.submit(request, error);
            ++end_of_run_flatten;
            if (accepted) {
                ++accepted_orders;
                audit.append("end_of_run_flatten",
                             Json{{"client_order_id", request.client_order_id},
                                  {"qty", close_qty},
                                  {"price", last_price}});
            } else {
                // Risk or the exchange refused the close. The position stays
                // open and the published PnL keeps its unrealised component.
                end_of_run_flatten_error = error;
                audit.append("end_of_run_flatten_failed",
                             Json{{"client_order_id", request.client_order_id},
                                  {"qty", close_qty},
                                  {"reason", error}});
            }
        }
        orders.apply_updates(exchange.poll_updates());
        reconciler.reconcile(orders, exchange, risk, audit);
        audit.set_clock(last_ts_ms > 0 ? last_ts_ms : system_ms());
        audit.append("run_finished", Json{{"events", events},
                                          {"orders", accepted_orders},
                                          {"halted", risk.halted()},
                                          {"runtime_failed", false}});
    } else {
        audit.append("run_failed", Json{{"reason", runtime_error}});
    }
    const double position_at_end = orders.position_btc();

    const auto stats = latency.stats();
    const double ending_cash = [&]() {
        for (const meridian::Balance& balance : exchange.balances()) {
            if (balance.asset == "USDT") {
                return balance.free;
            }
        }
        return config.starting_cash_usdt;
    }();

    Json metrics;
    metrics["schema_version"] = 2;
    metrics["generated_ms"] = system_ms();
    metrics["mode"] = config.mode;
    metrics["symbol"] = config.symbol;
    metrics["events_processed"] = events;
    metrics["malformed_rows"] = parse_result.malformed_rows;
    metrics["signals_generated"] = signals_generated;
    // Duplicates return success for idempotency but are not new submissions.
    // Reporting them as submitted overstated activity on any rerun, including
    // reruns where trading was halted.
    const std::uint64_t duplicates = orders.duplicates_suppressed();
    metrics["orders_submitted"] = accepted_orders >= duplicates
                                      ? accepted_orders - duplicates
                                      : 0;
    metrics["duplicates_suppressed"] = duplicates;
    metrics["risk_rejected"] = risk_rejected;
    metrics["post_only_rejected"] = post_only_rejected;
    metrics["regime_filtered"] = regime_filtered;
    metrics["inventory_capped"] = inventory_capped;
    metrics["forced_flatten"] = forced_flatten;
    metrics["end_of_run_flatten"] = end_of_run_flatten;
    metrics["end_of_run_flatten_error"] = end_of_run_flatten_error;
    metrics["fills_this_run"] = orders.fills_this_run();
    metrics["latency_ns"] = Json{{"median", stats.median_ns}, {"p99", stats.p99_ns}};
    metrics["position_btc"] = position_at_end;
    metrics["position_btc_at_end"] = position_at_end;
    // OrderManager tracks realized PnL from fill prices only, so it is gross
    // of fees. Attribute every fee actually paid to realized PnL, which keeps
    // the published identity Realized + Unrealized = Total exact while making
    // Total a genuinely net figure. Gross is published alongside it so the
    // fee drag stays visible instead of disappearing.
    const double gross_realized = orders.realized_pnl_usdt();
    const double unrealized = orders.unrealized_pnl_usdt(last_price);
    const double fees = exchange.fees_paid();
    metrics["realized_pnl_usdt"] = gross_realized - fees;
    metrics["unrealized_pnl_usdt"] = unrealized;
    metrics["total_pnl_usdt"] = gross_realized - fees + unrealized;
    metrics["fee_bps"] = effective_fee_bps;
    metrics["fees_usdt"] = fees;
    metrics["gross_pnl_usdt"] = gross_realized + unrealized;
    // Fee stack provenance and cost-floor gate telemetry. Publishing the
    // breakdown makes it auditable which discounts were composed.
    metrics["fee_profile"] = config.fee_profile;
    metrics["data_source"] = data_source;
    metrics["fee_venue_counterfactual"] = fee_venue_counterfactual;
    metrics["fee_venue_note"] = lowlatency::fee_venue_note(
        config.fee_profile, data_source, fee_venue_counterfactual);
    metrics["strategy"] = config.strategy;
    metrics["ladder_levels"] = config.ladder_levels;
    metrics["fee_stack"] = fee_stack.breakdown();
    metrics["fee_stacked"] = fee_stack.stacked();
    metrics["fee_unverified_layer"] = fee_stack.has_unverified_layer();
    metrics["bps_gate_enabled"] = config.bps_gate_enabled;
    metrics["bps_current"] = bps_gate.current_cost_bps();
    metrics["bps_min_observed"] = bps_gate.min_observed_bps();
    metrics["bps_p50"] = bps_gate.p50_bps();
    metrics["bps_gate_allowed"] = bps_gate.allowed();
    metrics["bps_gate_blocked"] = bps_blocked;
    metrics["bps_below_floor_observations"] = bps_gate.below_floor_observations();
    metrics["regime_filter_enabled"] = config.regime_filter_enabled;
    metrics["regime_min_move_bps"] = config.regime_min_move_bps;
    metrics["regime_max_trend_bps"] = config.regime_max_trend_bps;
    metrics["max_inventory_notional_usdt"] = config.max_inventory_notional_usdt;
    metrics["starting_cash_usdt"] = config.starting_cash_usdt;
    metrics["ending_cash_usdt"] = ending_cash;
    metrics["last_price"] = last_price;
    metrics["last_event_ms"] = last_ts_ms;
    metrics["trading_halted"] = risk.halted();
    metrics["runtime_error"] = runtime_error;

    const auto stage_stats = [](const std::vector<std::uint64_t>& values) {
        std::uint64_t total = 0;
        std::uint64_t peak = 0;
        for (const std::uint64_t value : values) {
            total += value;
            peak = std::max(peak, value);
        }
        return Json{{"total_ns", total}, {"max_ns", peak},
                    {"mean_ns", values.empty() ? 0.0
                        : static_cast<double>(total) / static_cast<double>(values.size())}};
    };
    metrics["stage_timing_ns"] = Json{
        {"market_update", stage_stats(market_samples)},
        {"risk_checks", stage_stats(risk_samples)},
        {"signal_path", stage_stats(signal_samples)}};

    const auto& all_samples = latency.samples();
    std::vector<std::size_t> spike_indices(all_samples.size());
    for (std::size_t i = 0; i < spike_indices.size(); ++i) {
        spike_indices[i] = i;
    }
    std::partial_sort(spike_indices.begin(),
                      spike_indices.begin() + std::min<std::size_t>(8, spike_indices.size()),
                      spike_indices.end(),
                      [&all_samples](std::size_t a, std::size_t b) {
                          return all_samples[a] > all_samples[b];
                      });
    Json spikes = Json::array();
    for (std::size_t i = 0; i < std::min<std::size_t>(8, spike_indices.size()); ++i) {
        const std::size_t index = spike_indices[i];
        if (index >= market_samples.size() || index >= risk_samples.size()
            || index >= signal_samples.size()) {
            continue;
        }
        spikes.push_back(Json{{"sample_index", index},
                              {"total_ns", all_samples[index]},
                              {"market_update_ns", market_samples[index]},
                              {"risk_checks_ns", risk_samples[index]},
                              {"signal_path_ns", signal_samples[index]}});
    }
    metrics["spike_attribution"] = spikes;

    std::string audit_error;
    metrics["audit_valid"] = runtime_failed ? false : audit.verify(audit_error);
    metrics["audit_error"] = audit_error;

    // The chart previously showed only evenly spaced samples, which hid or
    // overstated the tail on long runs. Include the largest observations so
    // the tail is visible; metrics.json p99 still uses every sample.
    const auto sampled = lowlatency::stride_plus_top_samples(latency.samples());
    metrics["latency_sample_count"] = static_cast<std::uint64_t>(sampled.values.size());
    metrics["latency_sampling"] = "stride_plus_top20";
    Json latency_json = Json::array();
    for (std::uint64_t value : sampled.values) {
        latency_json.push_back(value);
    }

    const std::filesystem::path dashboard(config.dashboard_dir);
    bool write_ok = true;
    write_ok &= write_json_atomic(dashboard / "metrics.json", metrics, error);
    if (write_ok == false) std::cerr << "dashboard write error: " << error << "\n";
    write_ok &= write_json_atomic(dashboard / "orders.json", storage.orders(), error);
    write_ok &= write_json_atomic(dashboard / "fills.json", storage.fills(), error);
    write_ok &= write_json_atomic(dashboard / "audit.json", audit.entries(), error);
    write_ok &= write_json_atomic(dashboard / "latency.json", latency_json, error);
    write_ok &= write_json_atomic(config.root / "results" / "meridian_summary.json", metrics, error);

    std::ostringstream summary;
    summary << std::fixed << std::setprecision(2);
    summary << "events_processed: " << events << "\n"
            << "malformed_rows: " << parse_result.malformed_rows << "\n"
            << "signals_generated: " << signals_generated << "\n"
            << "orders_submitted: " << accepted_orders << "\n"
            << "risk_rejected: " << risk_rejected << "\n"
            << "regime_filtered: " << regime_filtered << "\n"
            << "inventory_capped: " << inventory_capped << "\n"
            << "forced_flatten: " << forced_flatten << "\n"
            << "end_of_run_flatten: " << end_of_run_flatten << "\n"
            << "fills: " << orders.fills_this_run() << "\n"
            << "latency_median_ns: " << stats.median_ns << "\n"
            << "latency_p99_ns: " << stats.p99_ns << "\n"
            << "position_btc: " << position_at_end << "\n"
            << "position_btc_at_end: " << position_at_end << "\n"
            << "total_pnl_usdt: " << metrics["total_pnl_usdt"].get<double>() << "\n"
            << "trading_halted: " << (risk.halted() ? "true" : "false") << "\n"
            << "audit_valid: " << (metrics["audit_valid"].get<bool>() ? "true" : "false") << "\n";
    std::cout << summary.str();

    if (runtime_failed || write_ok == false || metrics["audit_valid"].get<bool>() == false) {
        if (runtime_error.empty() == false) {
            std::cerr << runtime_error << "\n";
        }
        return 3;
    }
    return 0;
}
