#include <gtest/gtest.h>

#include <deque>
#include <string>

#include <lowlatency/BpsGate.hpp>
#include <lowlatency/FeeStack.hpp>
#include <lowlatency/FeeVenue.hpp>
#include <lowlatency/RegimeFilter.hpp>

using lowlatency::BpsGate;
using lowlatency::BpsGateConfig;
using lowlatency::BpsRegime;
using lowlatency::FeeLayer;
using lowlatency::FeeStack;
using lowlatency::FeeStackConfig;
using lowlatency::GateDecision;

namespace {

BpsGateConfig base_config() {
    BpsGateConfig cfg;
    cfg.fee_bps = 7.5;
    cfg.edge_bps = 3.0;
    cfg.band_floor_bps = 1.0;
    cfg.band_ceil_bps = 3.0;
    cfg.admit_below_floor = true;
    cfg.min_capture_bps = 0.5;
    cfg.window = 100;
    cfg.warmup = 1;
    cfg.stability_samples = 1;
    cfg.max_hold_events = 10;
    cfg.staleness_events = 500;
    cfg.max_entries_per_hour = 60;
    cfg.events_per_hour = 3600;
    cfg.decay_after_windows = 4;
    return cfg;
}

}  // namespace

// --- gating -------------------------------------------------------------

TEST(BpsGate, BlocksDuringWarmup) {
    BpsGateConfig cfg = base_config();
    cfg.warmup = 10;
    BpsGate gate(cfg);
    for (int i = 0; i < 5; ++i) gate.observe(2.0, 2.0, static_cast<std::uint64_t>(i));
    EXPECT_EQ(gate.decide(5, 5), GateDecision::BlockWarmup);
}

TEST(BpsGate, AllowsInsideBand) {
    BpsGate gate(base_config());
    gate.observe(2.0, 2.0, 1);
    EXPECT_EQ(gate.decide(1, 1), GateDecision::Allow);
}

TEST(BpsGate, BlocksCostAtOrAboveEdge) {
    BpsGate gate(base_config());
    gate.observe(3.0, 2.0, 1);
    // Exactly break-even must be refused: zero margin is not a trade.
    EXPECT_EQ(gate.decide(1, 1), GateDecision::BlockNoEdge);
}

TEST(BpsGate, BlocksAboveCeilingButBelowEdge) {
    BpsGateConfig cfg = base_config();
    cfg.band_ceil_bps = 2.0;  // ceiling below edge so the band test is isolated
    BpsGate gate(cfg);
    gate.observe(2.5, 2.0, 1);
    EXPECT_EQ(gate.decide(1, 1), GateDecision::BlockOutOfBand);
}

TEST(BpsGate, BlocksTransientDip) {
    BpsGateConfig cfg = base_config();
    cfg.stability_samples = 5;
    BpsGate gate(cfg);
    gate.observe(2.0, 2.0, 1);  // one good observation only
    EXPECT_EQ(gate.decide(1, 1), GateDecision::BlockUnstable);
}

TEST(BpsGate, AdmitsAfterSustainedLow) {
    BpsGateConfig cfg = base_config();
    cfg.stability_samples = 3;
    BpsGate gate(cfg);
    for (std::uint64_t i = 1; i <= 3; ++i) gate.observe(2.0, 2.0, i);
    EXPECT_EQ(gate.decide(3, 3), GateDecision::Allow);
}

TEST(BpsGate, AdmitBelowFloorWhenStackingIsAllowed) {
    BpsGate gate(base_config());
    gate.observe(0.5, 2.0, 1);  // below the 1.0 floor, as a rebate venue would be
    EXPECT_EQ(gate.decide(1, 1), GateDecision::Allow);
    EXPECT_EQ(gate.below_floor_observations(), 1u);
}

TEST(BpsGate, RejectBelowFloorWhenExplicitlyForbidden) {
    BpsGateConfig cfg = base_config();
    cfg.admit_below_floor = false;
    BpsGate gate(cfg);
    gate.observe(0.5, 2.0, 1);
    EXPECT_EQ(gate.decide(1, 1), GateDecision::BlockOutOfBand);
}

TEST(BpsGate, NegativeCostIsAdmittedAsLowRegime) {
    BpsGate gate(base_config());
    gate.observe(-0.3, 2.0, 1);  // maker rebate
    EXPECT_EQ(gate.decide(1, 1), GateDecision::Allow);
    EXPECT_EQ(gate.regime(), BpsRegime::Low);
}

TEST(BpsGate, BlocksWhenCaptureIsTooSmall) {
    BpsGate gate(base_config());
    gate.observe(2.0, 0.1, 1);
    EXPECT_EQ(gate.decide(1, 1), GateDecision::BlockNoCapture);
}

TEST(BpsGate, BlocksOnStaleFeed) {
    BpsGate gate(base_config());
    gate.observe(2.0, 2.0, 1000);
    EXPECT_EQ(gate.decide(1000, 0), GateDecision::BlockStale);
}

TEST(BpsGate, BlocksAtRateCap) {
    BpsGateConfig cfg = base_config();
    cfg.max_entries_per_hour = 2;
    BpsGate gate(cfg);
    gate.observe(2.0, 2.0, 1);
    gate.on_entry(1);
    gate.on_exit();
    gate.on_entry(2);
    gate.on_exit();
    EXPECT_EQ(gate.decide(3, 3), GateDecision::BlockRate);
}

// --- exit ---------------------------------------------------------------

TEST(BpsGate, ExitsWhenCaptureCollapses) {
    BpsGate gate(base_config());
    gate.observe(2.0, 2.0, 1);
    gate.on_entry(1);
    EXPECT_TRUE(gate.should_exit(0.1, 2, false));
}

TEST(BpsGate, ExitsOnTimeStop) {
    BpsGate gate(base_config());
    gate.observe(2.0, 2.0, 1);
    gate.on_entry(1);
    EXPECT_FALSE(gate.should_exit(2.0, 5, false));
    EXPECT_TRUE(gate.should_exit(2.0, 11, false));
}

TEST(BpsGate, KillSwitchOverridesEverything) {
    BpsGate gate(base_config());
    gate.on_entry(1);
    EXPECT_TRUE(gate.should_exit(99.0, 2, true));
}

TEST(BpsGate, NoExitWhenFlat) {
    BpsGate gate(base_config());
    EXPECT_FALSE(gate.should_exit(0.0, 100, false));
}

// --- sizing -------------------------------------------------------------

TEST(BpsGate, SizeIsFullInLowRegime) {
    BpsGate gate(base_config());
    gate.observe(2.0, 2.0, 1);
    EXPECT_DOUBLE_EQ(gate.size_multiplier(), 1.0);
}

TEST(BpsGate, SizeDecaysOnSustainedLow) {
    BpsGateConfig cfg = base_config();
    cfg.window = 10;
    cfg.decay_after_windows = 1;  // decay after 10 events
    BpsGate gate(cfg);
    gate.observe(2.0, 2.0, 0);
    // 35 events of unbroken Low: past the 10-event grace plus two windows.
    gate.observe(2.0, 2.0, 35);
    EXPECT_LT(gate.size_multiplier(), 1.0);
    EXPECT_GE(gate.size_multiplier(), cfg.decay_floor);
}

// --- determinism --------------------------------------------------------

TEST(BpsGate, SameSequenceProducesIdenticalDecisions) {
    const double costs[] = {2.0, 2.4, 2.9, 3.1, 1.2, 0.8, 2.2, 2.5};
    BpsGate a(base_config());
    BpsGate b(base_config());
    for (int i = 0; i < 8; ++i) {
        const auto idx = static_cast<std::uint64_t>(i + 1);
        a.observe(costs[i], 2.0, idx);
        b.observe(costs[i], 2.0, idx);
        EXPECT_EQ(a.decide(idx, idx), b.decide(idx, idx));
        EXPECT_DOUBLE_EQ(a.p50_bps(), b.p50_bps());
        EXPECT_DOUBLE_EQ(a.min_observed_bps(), b.min_observed_bps());
    }
}

TEST(BpsGate, FlatDistributionReadsLowWithoutDivideByZero) {
    BpsGate gate(base_config());
    for (std::uint64_t i = 1; i <= 20; ++i) gate.observe(2.0, 2.0, i);
    EXPECT_EQ(gate.regime(), BpsRegime::Low);
    EXPECT_DOUBLE_EQ(gate.p10_bps(), 2.0);
    EXPECT_DOUBLE_EQ(gate.p50_bps(), 2.0);
    EXPECT_EQ(gate.decide(20, 20), GateDecision::Allow);
}

// --- fee stacking -------------------------------------------------------

TEST(FeeStack, BaseOnly) {
    FeeStackConfig cfg;
    cfg.base_maker_bps = 7.5;
    FeeStack stack(cfg);
    EXPECT_DOUBLE_EQ(stack.effective_bps(), 7.5);
    EXPECT_FALSE(stack.stacked());
}

TEST(FeeStack, TokenDiscountMultiplies) {
    FeeStackConfig cfg;
    cfg.base_maker_bps = 10.0;
    cfg.layers.push_back(FeeLayer{"bnb_25pct", 0.75, 0.0, "binance 2026-12-08", true});
    FeeStack stack(cfg);
    EXPECT_DOUBLE_EQ(stack.effective_bps(), 7.5);
}

TEST(FeeStack, StakingAndRebateStack) {
    FeeStackConfig cfg;
    cfg.base_maker_bps = 1.5;
    cfg.layers.push_back(FeeLayer{"hype_stake_40pct", 0.60, 0.0, "hyperliquid docs", true});
    cfg.layers.push_back(FeeLayer{"maker_rebate", 1.0, -0.30, "hyperliquid docs", true});
    FeeStack stack(cfg);
    // 1.5 * 0.60 - 0.30 = 0.60
    EXPECT_NEAR(stack.effective_bps(), 0.60, 1e-9);
    EXPECT_TRUE(stack.stacked());
    EXPECT_FALSE(stack.has_unverified_layer());
}

TEST(FeeStack, StackingCanBeDisabled) {
    FeeStackConfig cfg;
    cfg.base_maker_bps = 10.0;
    cfg.allow_stacking = false;
    cfg.layers.push_back(FeeLayer{"bnb", 0.75, 0.0, "src", true});
    cfg.layers.push_back(FeeLayer{"rebate", 1.0, -0.5, "src", true});
    FeeStack stack(cfg);
    // Only the first layer applies: 10.0 * 0.75
    EXPECT_DOUBLE_EQ(stack.effective_bps(), 7.5);
    EXPECT_FALSE(stack.stacked());
}

TEST(FeeStack, ClampsAtFloor) {
    FeeStackConfig cfg;
    cfg.base_maker_bps = 0.1;
    cfg.floor_bps = -5.0;
    cfg.layers.push_back(FeeLayer{"huge_rebate", 1.0, -20.0, "src", true});
    FeeStack stack(cfg);
    EXPECT_DOUBLE_EQ(stack.effective_bps(), -5.0);
    EXPECT_TRUE(stack.clamped());
}

TEST(FeeStack, LayerOrderDoesNotChangeResult) {
    FeeStackConfig a;
    a.base_maker_bps = 2.0;
    a.layers.push_back(FeeLayer{"mult", 0.5, 0.0, "src", true});
    a.layers.push_back(FeeLayer{"add", 1.0, -0.2, "src", true});

    FeeStackConfig b;
    b.base_maker_bps = 2.0;
    b.layers.push_back(FeeLayer{"add", 1.0, -0.2, "src", true});
    b.layers.push_back(FeeLayer{"mult", 0.5, 0.0, "src", true});

    EXPECT_DOUBLE_EQ(FeeStack(a).effective_bps(), FeeStack(b).effective_bps());
}

TEST(FeeStack, FlagsUnverifiedLayers) {
    FeeStackConfig cfg;
    cfg.base_maker_bps = 2.0;
    cfg.layers.push_back(FeeLayer{"assumed_rebate", 1.0, -0.2, "assumption", false});
    FeeStack stack(cfg);
    EXPECT_TRUE(stack.has_unverified_layer());
}

// --- integration --------------------------------------------------------

TEST(FeeStackBpsGate, StackedCostFlowsThroughTheGate) {
    // A rebate venue reaches 0.6 bps, which must be admitted even though it is
    // below the nominal 1.0 floor.
    FeeStackConfig fee;
    fee.base_maker_bps = 1.5;
    fee.layers.push_back(FeeLayer{"hype_stake_40pct", 0.60, 0.0, "src", true});
    fee.layers.push_back(FeeLayer{"maker_rebate", 1.0, -0.30, "src", true});
    const double cost = FeeStack(fee).effective_bps();

    BpsGate gate(base_config());
    gate.observe(cost, 2.0, 1);
    EXPECT_EQ(gate.decide(1, 1), GateDecision::Allow);
    EXPECT_EQ(gate.regime(), BpsRegime::Low);
}

TEST(FeeStackBpsGate, SpotCostIsBlockedEndToEnd) {
    FeeStackConfig fee;
    fee.base_maker_bps = 10.0;
    fee.layers.push_back(FeeLayer{"bnb_25pct", 0.75, 0.0, "src", true});
    const double cost = FeeStack(fee).effective_bps();  // 7.5

    BpsGate gate(base_config());
    gate.observe(cost, 2.0, 1);
    EXPECT_EQ(gate.decide(1, 1), GateDecision::BlockNoEdge);
}

// --- gate lifecycle -----------------------------------------------------

TEST(BpsGateLifecycle, RateCapAfterMaxEntries) {
    BpsGateConfig cfg = base_config();
    cfg.max_entries_per_hour = 2;
    BpsGate gate(cfg);
    for (std::uint64_t i = 1; i <= 2; ++i) {
        gate.observe(2.0, 2.0, i);
        EXPECT_EQ(gate.decide(i, i), GateDecision::Allow);
        gate.on_entry(i);
    }
    gate.observe(2.0, 2.0, 3);
    EXPECT_EQ(gate.decide(3, 3), GateDecision::BlockRate);
    EXPECT_EQ(gate.allowed(), 2u);
}

TEST(BpsGateLifecycle, HoldingTimeExit) {
    BpsGateConfig cfg = base_config();
    cfg.max_hold_events = 10;
    BpsGate gate(cfg);
    gate.observe(2.0, 2.0, 1);
    gate.on_entry(1);
    EXPECT_FALSE(gate.should_exit(2.0, 10, false));
    EXPECT_TRUE(gate.should_exit(2.0, 11, false));
}

TEST(BpsGateLifecycle, ExitStaysTrueEveryEventUntilOnExit) {
    BpsGateConfig cfg = base_config();
    cfg.max_hold_events = 10;
    BpsGate gate(cfg);
    gate.observe(2.0, 2.0, 1);
    gate.on_entry(1);
    // The exit side stays true on every later event until on_exit, which is
    // why the daemon's flatten_pending flag is required: one accepted SELL
    // must suppress duplicate flattens while it rests.
    for (std::uint64_t event = 11; event <= 20; ++event) {
        gate.observe(2.0, 2.0, event);
        EXPECT_TRUE(gate.should_exit(2.0, event, false));
    }
    gate.on_exit();
    EXPECT_FALSE(gate.should_exit(2.0, 21, false));
}

TEST(BpsGateLifecycle, OnExitResetsHoldingState) {
    BpsGateConfig cfg = base_config();
    cfg.max_hold_events = 10;
    BpsGate gate(cfg);
    gate.observe(2.0, 2.0, 1);
    gate.on_entry(1);
    EXPECT_TRUE(gate.should_exit(2.0, 12, false));
    gate.on_exit();
    EXPECT_FALSE(gate.should_exit(2.0, 50, false));
    gate.on_entry(50);
    EXPECT_FALSE(gate.should_exit(2.0, 59, false));
    EXPECT_TRUE(gate.should_exit(2.0, 60, false));
}

// --- regime filter ------------------------------------------------------

namespace {

constexpr int kRegimeWindow = 20;
constexpr double kMinMoveBps = 8.0;
constexpr double kMaxTrendBps = 15.0;

std::deque<double> regime_tape(double prior, double last) {
    std::deque<double> prices;
    for (int i = 0; i < kRegimeWindow; ++i) {
        prices.push_back(prior);
    }
    prices.push_back(last);
    return prices;
}

}  // namespace

TEST(RegimeFilter, RejectsIncompleteWindow) {
    std::deque<double> prices = regime_tape(100.0, 100.1);
    prices.pop_front();  // one short of window + 1
    double move_bps = 1.0;
    EXPECT_TRUE(lowlatency::regime_rejects(prices, 100.1, kRegimeWindow, kMinMoveBps,
                                           kMaxTrendBps, move_bps));
    EXPECT_DOUBLE_EQ(move_bps, 0.0);
}

TEST(RegimeFilter, RejectsMoveBelowMinimum) {
    const auto prices = regime_tape(100.0, 100.01);  // 1 bps
    double move_bps = 0.0;
    EXPECT_TRUE(lowlatency::regime_rejects(prices, prices.back(), kRegimeWindow, kMinMoveBps,
                                           kMaxTrendBps, move_bps));
    EXPECT_NEAR(move_bps, 1.0, 1e-6);
}

TEST(RegimeFilter, RejectsMoveAboveTrendCeiling) {
    const auto prices = regime_tape(100.0, 101.0);  // 100 bps
    double move_bps = 0.0;
    EXPECT_TRUE(lowlatency::regime_rejects(prices, prices.back(), kRegimeWindow, kMinMoveBps,
                                           kMaxTrendBps, move_bps));
    EXPECT_NEAR(move_bps, 100.0, 1e-6);
}

TEST(RegimeFilter, AcceptsMoveInsideBand) {
    const auto prices = regime_tape(100.0, 100.1);  // 10 bps
    double move_bps = 0.0;
    EXPECT_FALSE(lowlatency::regime_rejects(prices, prices.back(), kRegimeWindow, kMinMoveBps,
                                            kMaxTrendBps, move_bps));
    EXPECT_NEAR(move_bps, 10.0, 1e-6);
}

TEST(RegimeFilter, AcceptsNegativeMoveInsideBand) {
    const auto prices = regime_tape(100.0, 99.9);  // -10 bps
    double move_bps = 0.0;
    EXPECT_FALSE(lowlatency::regime_rejects(prices, prices.back(), kRegimeWindow, kMinMoveBps,
                                            kMaxTrendBps, move_bps));
    EXPECT_NEAR(move_bps, -10.0, 1e-6);
}

TEST(RegimeFilter, SameInputProducesSameDecision) {
    const auto prices = regime_tape(100.0, 100.12);
    double first = 0.0;
    double second = 0.0;
    const bool a = lowlatency::regime_rejects(prices, prices.back(), kRegimeWindow, kMinMoveBps,
                                              kMaxTrendBps, first);
    const bool b = lowlatency::regime_rejects(prices, prices.back(), kRegimeWindow, kMinMoveBps,
                                              kMaxTrendBps, second);
    EXPECT_EQ(a, b);
    EXPECT_DOUBLE_EQ(first, second);
}

// --- fee venue labelling ------------------------------------------------

TEST(FeeVenue, HlProfileOnBinanceTapeIsCounterfactual) {
    EXPECT_EQ(lowlatency::data_source_from_path("/data/btcusdt_2026-12-08_full.csv"),
              "binance");
    EXPECT_TRUE(lowlatency::fee_venue_counterfactual("hl_rebate", "binance", true));
    EXPECT_TRUE(lowlatency::fee_venue_counterfactual("hl_staked", "unknown", true));
    const std::string note = lowlatency::fee_venue_note("hl_rebate", "binance", true);
    EXPECT_NE(note.find("counterfactual simulation"), std::string::npos);
    EXPECT_NE(note.find("not live validated"), std::string::npos);
}

TEST(FeeVenue, SpotProfileOnBinanceTapeIsNotCounterfactual) {
    EXPECT_FALSE(lowlatency::fee_venue_counterfactual("spot_vip0", "binance", true));
    EXPECT_FALSE(lowlatency::fee_venue_counterfactual("futures_vip0", "binance", true));
}

TEST(FeeVenue, HlProfileOnHyperliquidTapeIsNotCounterfactual) {
    EXPECT_EQ(lowlatency::data_source_from_path("data/hyperliquid_btcusdt.csv"),
              "hyperliquid");
    EXPECT_FALSE(lowlatency::fee_venue_counterfactual("hl_rebate", "hyperliquid", true));
}

TEST(FeeVenue, LiveStartRefusedForCounterfactualProfile) {
    // This is the predicate main() uses before constructing any exchange or
    // storage object. Live mode is refused even on a Hyperliquid-sourced tape
    // because no live venue validation exists in this build.
    EXPECT_TRUE(lowlatency::live_start_forbidden("hl_rebate", "binance", "live"));
    EXPECT_TRUE(lowlatency::live_start_forbidden("hl_rebate", "hyperliquid", "live"));
    EXPECT_FALSE(lowlatency::live_start_forbidden("hl_rebate", "binance", "paper"));
    EXPECT_FALSE(lowlatency::live_start_forbidden("spot_vip0", "binance", "live"));
}
