#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/MatchingEngine.hpp>
#include <lowlatency/MomentumStrategy.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

TradeEvent make_event(double price, double qty, bool buyer_maker) {
    TradeEvent event;
    event.trade_id = 1;
    event.price = price;
    event.qty = qty;
    event.quote_qty = price * qty;
    event.timestamp_ms = 1704067200000LL;
    event.is_buyer_maker = buyer_maker;
    event.is_best_match = true;
    return event;
}

TEST(MatchingEngineTest, BuyerLiftsAsks) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 3;
    LiquidityModel model(cfg);
    OrderBook book(3);
    model.initialize(book, 4200000, 100000000);
    MatchingEngine<NullStrategy> engine(book, model);
    const auto before = book.asks();
    engine.apply(make_event(42000.01, 0.5, false));
    const auto after = book.asks();
    EXPECT_FALSE(after.empty());
    EXPECT_NE(after[0].size_scaled, before[0].size_scaled);
}

TEST(MatchingEngineTest, SellerLiftsBids) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 3;
    LiquidityModel model(cfg);
    OrderBook book(3);
    model.initialize(book, 4200000, 100000000);
    MatchingEngine<NullStrategy> engine(book, model);
    const auto before = book.bids();
    engine.apply(make_event(41999.99, 0.5, true));
    const auto after = book.bids();
    EXPECT_FALSE(after.empty());
    EXPECT_NE(after[0].size_scaled, before[0].size_scaled);
}

TEST(MatchingEngineTest, CanonicalizesLevels) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 3;
    LiquidityModel model(cfg);
    OrderBook book(3);
    model.initialize(book, 4200000, 100000000);
    MatchingEngine<NullStrategy> engine(book, model);
    for (int i = 0; i < 30; ++i) {
        engine.apply(make_event(42000.0 + (i % 5) * 0.01, 0.1, i % 2 == 0));
        EXPECT_LE(book.bids().size(), 3U);
        EXPECT_LE(book.asks().size(), 3U);
    }
    for (std::size_t i = 1; i < book.bids().size(); ++i) {
        EXPECT_GT(book.bids()[i - 1].price_ticks, book.bids()[i].price_ticks);
    }
    for (std::size_t i = 1; i < book.asks().size(); ++i) {
        EXPECT_LT(book.asks()[i - 1].price_ticks, book.asks()[i].price_ticks);
    }
}

TEST(MatchingEngineTest, StrategyHookInvoked) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 3;
    LiquidityModel model(cfg);
    OrderBook book(3);
    model.initialize(book, 4200000, 100000000);
    MomentumConfig momentum_cfg;
    momentum_cfg.window = 2;
    MomentumStrategy strategy(momentum_cfg);
    MatchingEngine<MomentumStrategy> engine(book, model, strategy);
    engine.apply(make_event(100.0, 1.0, false));
    EXPECT_DOUBLE_EQ(engine.strategy().metrics().final_inventory, 0.0);
    engine.apply(make_event(101.0, 1.0, false));
    EXPECT_GT(engine.strategy().metrics().final_inventory, 0.0);
    EXPECT_EQ(engine.strategy().name(), "momentum");
}

TEST(MatchingEngineTest, BookHashBindsConfig) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 3;
    LiquidityModel model(cfg);
    OrderBook book(3);
    model.initialize(book, 4200000, 100000000);
    EXPECT_NE(book.hash(42, 0), book.hash(43, 0));
    EXPECT_NE(book.hash(42, 0), book.hash(42, 1));
    OrderBook other(5);
    EXPECT_NE(book.hash(42, 0), other.hash(42, 0));
}

}  // namespace
}  // namespace lowlatency
