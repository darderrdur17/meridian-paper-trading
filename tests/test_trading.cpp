#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include "audit/AuditLog.hpp"
#include "compliance/ComplianceLedger.hpp"
#include "exchange/SimulatedExchange.hpp"
#include "execution/OrderManager.hpp"
#include "ops/HealthMonitor.hpp"
#include "reconcile/Reconciler.hpp"
#include "risk/RiskEngine.hpp"
#include "storage/Storage.hpp"

namespace {

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::filesystem::path temp_path(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("meridian_test_" + name);
}

meridian::OrderRequest request(const std::string& id,
                               const std::string& side,
                               const std::string& type,
                               double price,
                               double qty) {
    meridian::OrderRequest r;
    r.client_order_id = id;
    r.symbol = "BTCUSDT";
    r.side = side;
    r.type = type;
    r.price = price;
    r.qty = qty;
    r.created_ms = now_ms();
    return r;
}

}  // namespace

TEST(SimulatedExchange, MarketOrderFillsAndUpdatesBalances) {
    meridian::SimulatedExchange exchange(10000.0);
    exchange.on_market_price(50000.0, now_ms());
    std::string error;
    ASSERT_TRUE(exchange.place_order(request("m1", "BUY", "MARKET", 0.0, 0.01), error));
    auto updates = exchange.poll_updates();
    ASSERT_EQ(updates.size(), 1u);
    EXPECT_EQ(updates[0].status, meridian::OrderStatus::Filled);
    EXPECT_NEAR(updates[0].avg_price, 50000.0, 1e-9);
    const auto balances = exchange.balances();
    EXPECT_NEAR(balances[0].free, 9500.0, 1e-9);
    EXPECT_NEAR(balances[1].free, 0.01, 1e-9);
}

TEST(SimulatedExchange, LimitBuyFillsWhenPriceCrosses) {
    meridian::SimulatedExchange exchange(10000.0);
    exchange.on_market_price(50000.0, now_ms());
    std::string error;
    ASSERT_TRUE(exchange.place_order(request("l1", "BUY", "LIMIT", 49000.0, 0.01), error));
    EXPECT_TRUE(exchange.poll_updates().empty());
    exchange.on_market_price(48900.0, now_ms());
    auto updates = exchange.poll_updates();
    ASSERT_EQ(updates.size(), 1u);
    EXPECT_EQ(updates[0].status, meridian::OrderStatus::Filled);
    EXPECT_NEAR(updates[0].avg_price, 49000.0, 1e-9);
}

TEST(RiskEngine, RejectsOversizedOrderAndHonoursHalt) {
    meridian::RiskEngine risk(meridian::RiskEngine::defaults());
    meridian::RiskContext context;
    context.last_price = 50000.0;
    std::string error;
    EXPECT_FALSE(risk.check(request("r1", "BUY", "LIMIT", 50000.0, 1.0), context, error));
    EXPECT_EQ(error, "order notional exceeds limit");
    risk.set_halted(true);
    EXPECT_FALSE(risk.check(request("r2", "BUY", "LIMIT", 50000.0, 0.001), context, error));
    EXPECT_EQ(error, "trading is halted");
}

TEST(RiskEngine, RejectsPriceAtCollarBoundary) {
    meridian::RiskEngine risk(meridian::RiskEngine::defaults());
    meridian::RiskContext context;
    context.last_price = 50000.0;
    std::string error;
    EXPECT_FALSE(risk.check(request("collar", "BUY", "LIMIT", 51000.0, 0.001), context, error));
    EXPECT_EQ(error, "price collar exceeded");
}

TEST(AuditLog, ChainVerifiesAndDetectsTampering) {
    const auto path = temp_path("audit.jsonl");
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".head");
    meridian::AuditLog audit(path);
    audit.append("first", meridian::Json{{"value", 1}});
    audit.append("second", meridian::Json{{"value", 2}});
    std::string error;
    EXPECT_TRUE(audit.verify(error));

    std::ifstream input(path);
    std::string line;
    std::getline(input, line);
    std::getline(input, line);
    input.close();
    auto json = meridian::Json::parse(line);
    json["payload"]["value"] = 99;
    std::ofstream output(path, std::ios::trunc);
    output << meridian::Json({{"seq", 1}, {"ts_ms", 1}, {"event", "first"},
                              {"payload", {{"value", 1}}}, {"prev_hash", "0"},
                              {"hash", "x"}}).dump() << "\n";
    output << json.dump() << "\n";
    output.close();
    EXPECT_FALSE(audit.verify(error));
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".head");
}

TEST(OrderManager, IdempotencyAndPositionTracking) {
    const auto db_path = temp_path("orders.db");
    const auto audit_path = temp_path("orders_audit.jsonl");
    std::filesystem::remove(db_path);
    std::filesystem::remove(audit_path);
    std::filesystem::remove(audit_path.string() + ".head");

    meridian::SimulatedExchange exchange(10000.0);
    exchange.on_market_price(50000.0, now_ms());
    meridian::RiskEngine risk(meridian::RiskEngine::defaults());
    meridian::AuditLog audit(audit_path);
    meridian::Storage storage(db_path);
    std::string error;
    ASSERT_TRUE(storage.open(error));
    ASSERT_TRUE(storage.init_schema(error));
    meridian::OrderManager manager(exchange, risk, audit, storage);

    ASSERT_TRUE(manager.submit(request("o1", "BUY", "MARKET", 0.0, 0.001), error));
    ASSERT_TRUE(manager.submit(request("o1", "BUY", "MARKET", 0.0, 0.001), error));
    EXPECT_EQ(manager.orders().size(), 1u);
    manager.apply_updates(exchange.poll_updates());
    EXPECT_NEAR(manager.position_btc(), 0.001, 1e-12);
    EXPECT_NEAR(manager.unrealized_pnl_usdt(51000.0), 1.0, 1e-9);
    std::filesystem::remove(db_path);
    std::filesystem::remove(audit_path);
    std::filesystem::remove(audit_path.string() + ".head");
}

TEST(ComplianceLedger, RecordsLotsAndRejectsRestrictedOrders) {
    const auto db_path = temp_path("compliance.db");
    std::filesystem::remove(db_path);
    meridian::Storage storage(db_path);
    std::string error;
    ASSERT_TRUE(storage.open(error));
    ASSERT_TRUE(storage.init_schema(error));
    meridian::ComplianceLedger ledger(storage);

    EXPECT_TRUE(ledger.check_order("c1", "SG", false, false, 100, error));
    EXPECT_FALSE(ledger.check_order("c2", "SG", true, false, 101, error));
    EXPECT_TRUE(ledger.record_tax_lot("c1", "BTCUSDT", 0.001, 50000.0, 0.05, 102, error));
    EXPECT_TRUE(ledger.record_fee("c1", 0.05, 103, error));
    EXPECT_EQ(ledger.records("order_check").size(), 2u);
    EXPECT_EQ(ledger.records("tax_lot").size(), 1u);
    EXPECT_EQ(ledger.records("fee").size(), 1u);
    std::filesystem::remove(db_path);
}

TEST(HealthMonitor, WritesHeartbeatAndTracksStaleState) {
    const auto path = temp_path("heartbeat.json");
    std::filesystem::remove(path);
    std::int64_t clock = 1000;
    meridian::ops::HealthMonitor monitor(path.string(), [&clock]() { return clock; });
    monitor.heartbeat(meridian::ops::HealthState::Healthy, "ok");
    EXPECT_EQ(monitor.state(), meridian::ops::HealthState::Healthy);
    monitor.record_reconnect();
    EXPECT_EQ(monitor.state(), meridian::ops::HealthState::Degraded);
    monitor.record_stale();
    EXPECT_EQ(monitor.state(), meridian::ops::HealthState::Halted);
    EXPECT_TRUE(std::filesystem::exists(path));
    std::filesystem::remove(path);
}
