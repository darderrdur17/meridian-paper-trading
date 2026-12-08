#include <cmath>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/MomentumStrategy.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TradeEvent make_event(std::uint64_t id, double price) {
    TradeEvent event;
    event.trade_id = id;
    event.price = price;
    event.qty = 0.01;
    event.quote_qty = price * event.qty;
    event.timestamp_ms = 1704067200000LL + static_cast<std::int64_t>(id);
    event.is_buyer_maker = false;
    event.is_best_match = true;
    return event;
}

MomentumStrategy run_series(const std::vector<double>& prices) {
    MomentumConfig cfg;
    cfg.window = 4;
    cfg.qty = 0.05;
    cfg.fee_bps = 1.0;
    MomentumStrategy strategy(cfg);
    OrderBook book(1);
    for (std::size_t i = 0; i < prices.size(); ++i) {
        strategy.on_trade(make_event(static_cast<std::uint64_t>(i + 1), prices[i]), book);
    }
    return strategy;
}

TEST(MomentumStrategyTest, ProducesFillsAndPaysTakerFee) {
    std::vector<double> prices;
    for (int i = 0; i < 30; ++i) {
        prices.push_back(100.0 + 2.0 * std::sin(i / 3.0));
    }
    const auto strategy = run_series(prices);
    const auto m = strategy.metrics();
    EXPECT_GT(m.fills, 0U);
    EXPECT_GT(m.buy_fills, 0U);
    EXPECT_GT(m.sell_fills, 0U);
    EXPECT_GT(m.fees, 0.0);
    EXPECT_DOUBLE_EQ(m.maker_fees, 0.0);
    EXPECT_DOUBLE_EQ(m.taker_fees, m.fees);
    EXPECT_TRUE(std::isfinite(m.net_pnl));
}

TEST(MomentumStrategyTest, EndOfRunFlattensInventory) {
    std::vector<double> prices;
    for (int i = 0; i < 30; ++i) {
        prices.push_back(100.0 + 2.0 * std::sin(i / 3.0));
    }
    auto strategy = run_series(prices);
    ASSERT_NE(strategy.metrics().final_inventory, 0.0);
    strategy.on_end(prices.back());
    const auto m = strategy.metrics();
    EXPECT_DOUBLE_EQ(m.final_inventory, 0.0);
    EXPECT_DOUBLE_EQ(m.net_pnl, m.gross_pnl - m.fees);
}

TEST(MomentumStrategyTest, DeterministicAndResettable) {
    std::vector<double> prices;
    for (int i = 0; i < 20; ++i) {
        prices.push_back(100.0 + i * 0.1);
    }
    const auto a = run_series(prices);
    const auto b = run_series(prices);
    EXPECT_DOUBLE_EQ(a.metrics().net_pnl, b.metrics().net_pnl);
    EXPECT_EQ(a.metrics().fills, b.metrics().fills);
    auto copy = a;
    copy.reset();
    EXPECT_EQ(copy.metrics().fills, 0U);
    EXPECT_DOUBLE_EQ(copy.metrics().net_pnl, 0.0);
}

TEST(MomentumStrategyTest, SnapshotIsFinite) {
    const auto strategy = run_series({100.0, 101.0, 102.0, 103.0, 104.0, 105.0});
    const auto snap = strategy.snapshot(6);
    EXPECT_GT(snap.fair_value, 0.0);
    EXPECT_TRUE(std::isfinite(snap.equity));
    EXPECT_DOUBLE_EQ(snap.inventory, strategy.metrics().final_inventory);
}

}  // namespace
}  // namespace lowlatency
