#include <cmath>
#include <cstdint>

#include <gtest/gtest.h>

#include <lowlatency/PairsStrategy.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TradeEvent make_event(std::uint64_t id, double price) {
    TradeEvent event;
    event.trade_id = id;
    event.price = price;
    event.qty = 0.001;
    event.quote_qty = price * event.qty;
    event.timestamp_ms = 1704067200000LL + static_cast<std::int64_t>(id);
    event.is_buyer_maker = false;
    event.is_best_match = true;
    return event;
}

PairsConfig test_config() {
    PairsConfig cfg;
    cfg.window = 10;
    cfg.entry_z = 1.0;
    cfg.exit_z = 0.2;
    cfg.qty = 0.001;
    return cfg;
}

void feed(PairsStrategy& strategy) {
    for (int i = 1; i <= 60; ++i) {
        const double a = 100.0 + 2.0 * std::sin(i / 3.0);
        const double b = 100.0 + 0.1 * std::cos(i / 5.0);
        strategy.on_trade("A", make_event(static_cast<std::uint64_t>(i), a));
        strategy.on_trade("B", make_event(static_cast<std::uint64_t>(1000 + i), b));
    }
}

TEST(PairsStrategyTest, DeterministicMetrics) {
    PairsStrategy a(test_config(), "A", "B");
    PairsStrategy b(test_config(), "A", "B");
    feed(a);
    feed(b);
    const auto ma = a.metrics();
    const auto mb = b.metrics();
    EXPECT_EQ(ma.fills, mb.fills);
    EXPECT_DOUBLE_EQ(ma.net_pnl, mb.net_pnl);
    EXPECT_EQ(ma.on_trade_calls, mb.on_trade_calls);
}

TEST(PairsStrategyTest, EntersAndExitsOnOscillation) {
    PairsStrategy strategy(test_config(), "A", "B");
    feed(strategy);
    const auto m = strategy.metrics();
    EXPECT_GT(m.buy_fills, 0U);
    EXPECT_GT(m.sell_fills, 0U);
    EXPECT_TRUE(std::isfinite(m.net_pnl));
}

TEST(PairsStrategyTest, IgnoresUnknownSymbols) {
    PairsStrategy strategy(test_config(), "A", "B");
    strategy.on_trade("C", make_event(1, 100.0));
    EXPECT_EQ(strategy.metrics().on_trade_calls, 0U);
}

TEST(PairsStrategyTest, ResetClearsState) {
    PairsStrategy strategy(test_config(), "A", "B");
    feed(strategy);
    EXPECT_GT(strategy.metrics().fills, 0U);
    strategy.reset();
    EXPECT_EQ(strategy.metrics().fills, 0U);
}

}  // namespace
}  // namespace lowlatency
