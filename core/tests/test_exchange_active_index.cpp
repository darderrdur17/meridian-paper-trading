#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

#include "exchange/IExchange.hpp"
#include "exchange/SimulatedExchange.hpp"

namespace {

using meridian::OrderRequest;
using meridian::OrderStatus;
using meridian::OrderUpdate;
using meridian::SimulatedExchange;

OrderRequest buy_limit(const std::string& id, double price, double qty) {
    OrderRequest request;
    request.client_order_id = id;
    request.side = "BUY";
    request.type = "LIMIT";
    request.price = price;
    request.qty = qty;
    return request;
}

std::string summarize(const std::vector<OrderUpdate>& updates) {
    std::ostringstream out;
    for (const OrderUpdate& update : updates) {
        out << update.client_order_id << ':' << static_cast<int>(update.status) << ':'
            << update.filled_qty << ':' << update.avg_price << ':' << update.timestamp_ms << ':'
            << update.reason << '\n';
    }
    return out.str();
}

struct ReplayResult {
    std::string updates;
    double cash{0.0};
    double btc{0.0};
    double fees{0.0};
};

ReplayResult replay() {
    SimulatedExchange exchange(1000.0);
    exchange.set_fee_bps(0.6);
    std::string error;
    exchange.on_market_price(101.0, 1);
    EXPECT_TRUE(exchange.place_order(buy_limit("b", 100.0, 0.5), error));
    EXPECT_TRUE(exchange.place_order(buy_limit("a", 99.0, 0.5), error));
    EXPECT_TRUE(exchange.place_order(buy_limit("c", 95.0, 0.5), error));
    std::vector<OrderUpdate> all;
    const double prices[] = {100.0, 99.0, 98.0, 96.0, 95.0, 94.0, 93.0};
    for (std::size_t i = 0; i < sizeof(prices) / sizeof(prices[0]); ++i) {
        exchange.on_market_price(prices[i], static_cast<std::int64_t>(i + 2));
        for (const OrderUpdate& update : exchange.poll_updates()) {
            all.push_back(update);
        }
    }
    ReplayResult result;
    result.updates = summarize(all);
    result.cash = exchange.balances()[0].free;
    result.btc = exchange.balances()[1].free;
    result.fees = exchange.fees_paid();
    return result;
}

}  // namespace

TEST(SimulatedExchangeActiveIndex, FilledOrderIsNotRescanned) {
    SimulatedExchange exchange(10000.0);
    std::string error;
    exchange.on_market_price(101.0, 1);
    ASSERT_TRUE(exchange.place_order(buy_limit("filled", 100.0, 1.0), error));

    exchange.on_market_price(99.0, 2);
    const auto first = exchange.poll_updates();
    ASSERT_EQ(first.size(), 1U);
    EXPECT_EQ(first[0].status, OrderStatus::Filled);

    // Many further crossings must not produce a second fill or fee charge.
    for (int i = 0; i < 20; ++i) {
        exchange.on_market_price(98.0 - i, 3 + i);
    }
    EXPECT_TRUE(exchange.poll_updates().empty());
    EXPECT_DOUBLE_EQ(exchange.balances()[0].free, 9900.0);
    EXPECT_DOUBLE_EQ(exchange.balances()[1].free, 1.0);
    EXPECT_TRUE(exchange.open_orders().empty());
}

TEST(SimulatedExchangeActiveIndex, CancelledOrderIsNotRescanned) {
    SimulatedExchange exchange(10000.0);
    std::string error;
    exchange.on_market_price(101.0, 1);
    ASSERT_TRUE(exchange.place_order(buy_limit("cancelled", 100.0, 1.0), error));
    ASSERT_TRUE(exchange.cancel_order("cancelled", error));

    const auto cancelled = exchange.poll_updates();
    ASSERT_EQ(cancelled.size(), 1U);
    EXPECT_EQ(cancelled[0].status, OrderStatus::Cancelled);

    for (int i = 0; i < 20; ++i) {
        exchange.on_market_price(98.0 - i, 2 + i);
    }
    EXPECT_TRUE(exchange.poll_updates().empty());
    EXPECT_DOUBLE_EQ(exchange.balances()[0].free, 10000.0);
    EXPECT_DOUBLE_EQ(exchange.balances()[1].free, 0.0);
}

TEST(SimulatedExchangeActiveIndex, UnfilledOrderStaysIndexedUntilItCrosses) {
    SimulatedExchange exchange(10000.0);
    std::string error;
    exchange.on_market_price(101.0, 1);
    ASSERT_TRUE(exchange.place_order(buy_limit("resting", 100.0, 1.0), error));

    exchange.on_market_price(100.5, 2);
    EXPECT_EQ(exchange.open_orders().size(), 1U);
    EXPECT_TRUE(exchange.poll_updates().empty());

    exchange.on_market_price(100.0, 3);
    const auto filled = exchange.poll_updates();
    ASSERT_EQ(filled.size(), 1U);
    EXPECT_EQ(filled[0].client_order_id, "resting");
    EXPECT_EQ(filled[0].status, OrderStatus::Filled);
    EXPECT_TRUE(exchange.open_orders().empty());
}

TEST(SimulatedExchangeActiveIndex, SameEventTieBreakKeepsMapOrder) {
    // Only one of two resting BUYs can pay for a fill. The previous map scan
    // processed them in client id order, so "a" must win over "z".
    SimulatedExchange exchange(100.0);
    exchange.set_fee_bps(0.0);
    std::string error;
    exchange.on_market_price(101.0, 1);
    ASSERT_TRUE(exchange.place_order(buy_limit("z", 100.0, 1.0), error));
    ASSERT_TRUE(exchange.place_order(buy_limit("a", 100.0, 1.0), error));

    exchange.on_market_price(100.0, 2);
    const auto updates = exchange.poll_updates();
    ASSERT_EQ(updates.size(), 2U);
    EXPECT_EQ(updates[0].client_order_id, "a");
    EXPECT_EQ(updates[0].status, OrderStatus::Filled);
    EXPECT_EQ(updates[1].client_order_id, "z");
    EXPECT_EQ(updates[1].status, OrderStatus::Rejected);
}

TEST(SimulatedExchangeActiveIndex, ReplayedInputsProduceIdenticalFills) {
    const ReplayResult first = replay();
    const ReplayResult second = replay();
    EXPECT_EQ(first.updates, second.updates);
    EXPECT_DOUBLE_EQ(first.cash, second.cash);
    EXPECT_DOUBLE_EQ(first.btc, second.btc);
    EXPECT_DOUBLE_EQ(first.fees, second.fees);
    EXPECT_FALSE(first.updates.empty());
}
