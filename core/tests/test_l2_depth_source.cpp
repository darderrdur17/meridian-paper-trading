#include <cstdint>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include <lowlatency/L2DepthSource.hpp>
#include <lowlatency/OrderBook.hpp>

namespace lowlatency {
namespace {

const char* kPath = "/tmp/meridian_l2_test.csv";

TEST(L2DepthSourceTest, ParsesAndAppliesSnapshot) {
    {
        std::ofstream out(kPath);
        out << "1,B,100.00,1.0\n";
        out << "1,A,101.00,2.0\n";
    }
    L2DepthSource source(kPath);
    ASSERT_TRUE(source.load());
    ASSERT_EQ(source.updates().size(), 2U);
    EXPECT_EQ(source.updates()[0].side, Side::Buy);
    EXPECT_EQ(source.updates()[0].price_ticks, 10000);
    EXPECT_EQ(source.updates()[1].side, Side::Sell);

    OrderBook book(5);
    EXPECT_EQ(source.apply_up_to(book, 0), 0U);
    EXPECT_EQ(source.apply_up_to(book, 1), 2U);
    EXPECT_EQ(book.best_bid_ticks(), 10000);
    EXPECT_EQ(book.best_ask_ticks(), 10100);
    EXPECT_DOUBLE_EQ(book.mid(), 100.5);
    EXPECT_DOUBLE_EQ(book.spread(), 1.0);
}

TEST(L2DepthSourceTest, ZeroSizeRemovesLevel) {
    {
        std::ofstream out(kPath);
        out << "1,B,100.00,1.0\n";
        out << "2,B,100.00,0.0\n";
        out << "1,A,101.00,2.0\n";
    }
    L2DepthSource source(kPath);
    ASSERT_TRUE(source.load());
    OrderBook book(5);
    source.apply_up_to(book, 2);
    EXPECT_TRUE(book.bids().empty());
}

TEST(L2DepthSourceTest, AppliesTimestampedSnapshotsIndependently) {
    {
        std::ofstream out(kPath);
        out << "1,B,100.00,1.0\n";
        out << "1,A,101.00,2.0\n";
        out << "2,B,200.00,3.0\n";
        out << "2,A,201.00,4.0\n";
    }
    L2DepthSource source(kPath);
    ASSERT_TRUE(source.load());
    ASSERT_EQ(source.snapshot_timestamps().size(), 2U);
    EXPECT_EQ(source.snapshot_timestamps()[0], 1);
    EXPECT_EQ(source.snapshot_timestamps()[1], 2);

    OrderBook book(5);
    book.set_bid(50, 10);
    EXPECT_EQ(source.apply_snapshot(book, 2), 2U);
    EXPECT_TRUE(book.bids().empty() == false);
    EXPECT_EQ(book.best_bid_ticks(), 20000);
    EXPECT_EQ(book.best_ask_ticks(), 20100);
    EXPECT_EQ(source.apply_snapshot(book, 1), 2U);
    EXPECT_EQ(book.best_bid_ticks(), 10000);
    EXPECT_EQ(book.best_ask_ticks(), 10100);
}

}  // namespace
}  // namespace lowlatency
