#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/MarketMakingStrategy.hpp>
#include <lowlatency/MatchingEngine.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TradeEvent make_event(std::uint64_t id, double price, double qty, bool buyer_maker) {
    TradeEvent event;
    event.trade_id = id;
    event.price = price;
    event.qty = qty;
    event.quote_qty = price * qty;
    event.timestamp_ms = 1704067200000LL + static_cast<std::int64_t>(id);
    event.is_buyer_maker = buyer_maker;
    event.is_best_match = true;
    return event;
}

MarketMakingConfig test_config() {
    MarketMakingConfig cfg;
    cfg.alpha = 0.02;
    cfg.gamma = 0.10;
    cfg.half_spread_ticks = 1.0;
    cfg.inventory_skew_ticks = 0.50;
    cfg.max_inventory = 0.50;
    cfg.fee_bps = 0.50;
    return cfg;
}

MarketMakingStrategy run_sequence(bool reversed_flow) {
    MarketMakingStrategy strategy(test_config());
    LiquidityConfig model_cfg;
    model_cfg.seed = 42;
    model_cfg.levels_per_side = 5;
    const LiquidityModel model(model_cfg);
    OrderBook book(5);
    model.initialize(book, 4200000, 100000000);
    MatchingEngine<MarketMakingStrategy> engine(book, model, strategy);
    const std::vector<TradeEvent> events = {
        make_event(1, 42000.00, 0.10, false),
        make_event(2, 42000.00, 0.10, true),
        make_event(3, 42000.00, 0.10, false),
        make_event(4, 42000.00, 0.10, true),
    };
    if (reversed_flow) {
        for (auto it = events.rbegin(); it != events.rend(); ++it) {
            engine.apply(*it);
        }
    } else {
        for (const auto& event : events) {
            engine.apply(event);
        }
    }
    return engine.strategy();
}

TEST(MarketMakingTest, DeterministicMetrics) {
    const auto a = run_sequence(false);
    const auto b = run_sequence(false);
    const auto ma = a.metrics();
    const auto mb = b.metrics();
    EXPECT_EQ(ma.fills, mb.fills);
    EXPECT_EQ(ma.buy_fills, mb.buy_fills);
    EXPECT_EQ(ma.sell_fills, mb.sell_fills);
    EXPECT_DOUBLE_EQ(ma.net_pnl, mb.net_pnl);
    EXPECT_DOUBLE_EQ(ma.max_drawdown, mb.max_drawdown);
    EXPECT_DOUBLE_EQ(ma.sharpe_event_scaled, mb.sharpe_event_scaled);
}

TEST(MarketMakingTest, FillsBothSidesAndRespectsInventoryCap) {
    const auto strategy = run_sequence(false);
    const auto m = strategy.metrics();
    EXPECT_GE(m.fills, 2U);
    EXPECT_GT(m.buy_fills, 0U);
    EXPECT_GT(m.sell_fills, 0U);
    EXPECT_LE(m.max_abs_inventory, test_config().max_inventory + 1e-9);
    EXPECT_GT(m.fees, 0.0);
    EXPECT_GT(m.on_trade_calls, 0U);
    EXPECT_GT(m.on_trade_total_ns, 0.0);
}

TEST(MarketMakingTest, ResetClearsState) {
    MarketMakingStrategy strategy = run_sequence(false);
    EXPECT_GT(strategy.metrics().fills, 0U);
    strategy.reset();
    const auto m = strategy.metrics();
    EXPECT_EQ(m.fills, 0U);
    EXPECT_DOUBLE_EQ(m.net_pnl, 0.0);
    EXPECT_DOUBLE_EQ(m.final_inventory, 0.0);
    EXPECT_EQ(m.on_trade_calls, 0U);
}

TEST(MarketMakingTest, SnapshotMatchesState) {
    const auto strategy = run_sequence(false);
    const auto snap = strategy.snapshot(99);
    EXPECT_EQ(snap.event_index, 99U);
    EXPECT_GT(snap.fair_value, 0.0);
    EXPECT_LT(snap.bid_quote, snap.ask_quote);
    EXPECT_DOUBLE_EQ(snap.equity, strategy.metrics().net_pnl);
}

TEST(OrderBookConsumeTest, ConsumesBestLevelsFirst) {
    OrderBook book(3);
    book.set_ask(100, 10);
    book.set_ask(101, 20);
    book.canonicalize();
    const std::int64_t remaining = book.consume_ask(101, 15);
    EXPECT_EQ(remaining, 0);
    ASSERT_EQ(book.asks().size(), 2U);
    EXPECT_EQ(book.asks()[0].size_scaled, 0);
    EXPECT_EQ(book.asks()[1].size_scaled, 15);
}

}  // namespace
}  // namespace lowlatency
