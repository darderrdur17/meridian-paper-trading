#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include <lowlatency/LiquidityModel.hpp>
#include <lowlatency/OrderBook.hpp>
#include <lowlatency/types.hpp>

namespace lowlatency {
namespace {

OrderBook make_book(const LiquidityModel& model) {
    OrderBook book(5);
    model.initialize(book, 4200000, 100000000);
    return book;
}

TEST(LiquidityModelTest, DeterministicInitialization) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 5;
    const LiquidityModel a(cfg);
    const LiquidityModel b(cfg);
    const OrderBook book_a = make_book(a);
    const OrderBook book_b = make_book(b);
    EXPECT_EQ(book_a.hash(42, 0), book_b.hash(42, 0));
    ASSERT_EQ(book_a.bids().size(), 5U);
    ASSERT_EQ(book_a.asks().size(), 5U);
    EXPECT_EQ(book_a.best_bid_ticks(), 4199999);
    EXPECT_EQ(book_a.best_ask_ticks(), 4200001);
}

TEST(LiquidityModelTest, DifferentSeedsDiffer) {
    LiquidityConfig cfg_a;
    cfg_a.seed = 1;
    cfg_a.levels_per_side = 5;
    LiquidityConfig cfg_b = cfg_a;
    cfg_b.seed = 2;
    const LiquidityModel a(cfg_a);
    const LiquidityModel b(cfg_b);
    EXPECT_NE(make_book(a).hash(1, 0), make_book(b).hash(2, 0));
}

TEST(LiquidityModelTest, DeterministicTradeSequence) {
    LiquidityConfig cfg;
    cfg.seed = 7;
    cfg.levels_per_side = 5;
    const LiquidityModel a(cfg);
    const LiquidityModel b(cfg);
    OrderBook book_a(5);
    OrderBook book_b(5);
    a.initialize(book_a, 4200000, 100000000);
    b.initialize(book_b, 4200000, 100000000);
    for (int i = 0; i < 20; ++i) {
        TradeEvent event;
        event.price = 42000.0 + (i % 3) * 0.01;
        event.qty = 0.01 + static_cast<double>(i) * 0.001;
        event.is_buyer_maker = (i % 2 == 0);
        a.on_trade(book_a, event);
        b.on_trade(book_b, event);
    }
    EXPECT_EQ(book_a.hash(7, 20), book_b.hash(7, 20));
}

TEST(LiquidityModelTest, ExactLayerSizes) {
    LiquidityConfig cfg;
    cfg.seed = 42;
    cfg.levels_per_side = 2;
    const LiquidityModel model(cfg);
    OrderBook book(2);
    model.initialize(book, 10000, 10000);
    ASSERT_EQ(book.bids().size(), 2U);
    std::mt19937_64 rng(42);
    const auto factor = [&rng]() { return 80 + static_cast<std::int64_t>(rng() % 41); };
    const std::int64_t f0 = factor();
    const std::int64_t f1 = factor();
    EXPECT_EQ(book.bids()[0].price_ticks, 9999);
    EXPECT_EQ(book.bids()[1].price_ticks, 9998);
    EXPECT_EQ(book.bids()[0].size_scaled, std::max<std::int64_t>(1, 10000 * 100 * f0 / 10000));
    EXPECT_EQ(book.bids()[1].size_scaled, std::max<std::int64_t>(1, 10000 * 125 * f1 / 10000));
}

}  // namespace
}  // namespace lowlatency
