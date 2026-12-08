#include <cmath>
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

MarketMakingStrategy run_custom(MarketMakingConfig cfg,
                                const std::vector<TradeEvent>& events) {
    MarketMakingStrategy strategy(cfg);
    LiquidityConfig model_cfg;
    model_cfg.seed = 42;
    model_cfg.levels_per_side = 5;
    const LiquidityModel model(model_cfg);
    OrderBook book(5);
    model.initialize(book, 4200000, 100000000);
    MatchingEngine<MarketMakingStrategy> engine(book, model, strategy);
    for (const auto& event : events) {
        engine.apply(event);
    }
    return engine.strategy();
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

TEST(MarketMakingTest, SignalsEvolveWithPriceVariation) {
    std::vector<TradeEvent> events;
    for (int i = 1; i <= 30; ++i) {
        const double price = 42000.0 + (i % 2 == 0 ? 0.05 : -0.05);
        events.push_back(make_event(static_cast<std::uint64_t>(i), price, 0.01, i % 2 == 0));
    }
    const auto strategy = run_custom(test_config(), events);
    const auto snap = strategy.snapshot(29);
    EXPECT_GT(snap.sigma, 0.0);
    EXPECT_NE(snap.ofi, 0.0);
    EXPECT_TRUE(std::isfinite(snap.markout_avg));
    EXPECT_GE(snap.queue_ahead_bid, 0.0);
    EXPECT_GE(snap.queue_ahead_ask, 0.0);
}

TEST(MarketMakingTest, QueuePositionReducesFills) {
    std::vector<TradeEvent> events;
    for (int i = 1; i <= 30; ++i) {
        events.push_back(make_event(static_cast<std::uint64_t>(i), 42000.0, 0.01, i % 2 == 0));
    }
    MarketMakingConfig on = test_config();
    MarketMakingConfig off = test_config();
    on.queue_position_enabled = true;
    off.queue_position_enabled = false;
    const auto with_queue = run_custom(on, events).metrics();
    const auto without_queue = run_custom(off, events).metrics();
    EXPECT_LE(with_queue.fills, without_queue.fills);
}

TEST(MarketMakingTest, VolatilityWidensQuotes) {
    std::vector<TradeEvent> events;
    for (int i = 1; i <= 30; ++i) {
        const double price = 42000.0 + (i % 2 == 0 ? 0.10 : -0.10);
        events.push_back(make_event(static_cast<std::uint64_t>(i), price, 0.01, i % 2 == 0));
    }
    MarketMakingConfig low = test_config();
    low.gamma = 0.0;
    low.vol_weight = 0.0;
    low.vol_multiplier = 0.0;
    MarketMakingConfig high = low;
    high.vol_weight = 1.0;
    high.vol_multiplier = 10.0;
    const auto s_low = run_custom(low, events).snapshot(29);
    const auto s_high = run_custom(high, events).snapshot(29);
    EXPECT_GT(s_high.ask_quote - s_high.bid_quote, s_low.ask_quote - s_low.bid_quote);
}

TEST(MarketMakingTest, DrawdownLimitHaltsStrategy) {
    MarketMakingConfig cfg = test_config();
    cfg.drawdown_limit = 0.0001;
    const auto strategy = run_custom(cfg, {
        make_event(1, 42000.00, 0.10, false),
        make_event(2, 42000.00, 0.10, true),
        make_event(3, 42000.00, 0.10, false),
        make_event(4, 42000.00, 0.10, true),
    });
    EXPECT_TRUE(strategy.metrics().halted);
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
