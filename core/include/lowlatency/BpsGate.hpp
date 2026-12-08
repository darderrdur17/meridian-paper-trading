#pragma once

// Cost-floor gate: admit trades only when all-in cost in basis points is inside
// a viable band, sized down when it is not.
//
// This is the implementation of docs/STRATEGY_BPS_GATE.md including revision 3
// (stacking permitted). Design constraints, all deliberate:
//   - the clock is the event index, never wall time
//   - no allocation after construction
//   - integer tick arithmetic is the caller's job; this class works in bps
//   - thresholds are strict inequalities, stated once, never re-derived
//   - precedence is kill switch, then exit, then entry

#include <cstddef>
#include <cstdint>
#include <vector>

namespace lowlatency {

enum class BpsRegime { Low, Mid, High };

enum class GateDecision {
    Allow,
    BlockStale,
    BlockWarmup,
    BlockOutOfBand,
    BlockUnstable,
    BlockRate,
    BlockNoEdge,
    BlockNoCapture
};

struct BpsGateConfig {
    // Cost is fee plus, for a taker, the spread paid. In maker mode the caller
    // passes the fee only and reports the half spread separately as capture.
    double fee_bps = 7.5;

    // The measured gross edge of the underlying signal. A trade whose cost
    // reaches this value has no expected margin and is refused.
    double edge_bps = 3.0;

    // Viable band. The ceiling gates entries. The floor is reported and, when
    // admit_below_floor is true, does not gate: with stacking a user can reach
    // 0.9 bps or a negative rebate, and refusing those would refuse the best
    // available economics.
    double band_floor_bps = 1.0;
    double band_ceil_bps = 3.0;
    bool admit_below_floor = true;

    // Minimum half-spread the strategy must be able to capture.
    double min_capture_bps = 0.5;

    std::size_t window = 5000;
    std::size_t warmup = 500;
    std::size_t stability_samples = 20;
    std::uint64_t max_hold_events = 2000;
    std::uint64_t staleness_events = 500;
    int max_entries_per_hour = 60;
    std::uint64_t events_per_hour = 3600;

    // Sustained-low decay: after this many windows in Low, size decays.
    std::size_t decay_after_windows = 4;
    double decay_factor = 0.75;
    double decay_floor = 0.25;
};

class BpsGate {
public:
    explicit BpsGate(BpsGateConfig cfg);

    // Called once per event with the current cost and the capture available.
    void observe(double cost_bps, double capture_bps, std::uint64_t event_index);

    GateDecision decide(std::uint64_t event_index, std::uint64_t last_book_update) const;

    // Call after a permitted entry and after the matching exit so holding time
    // and rate limiting stay correct.
    void on_entry(std::uint64_t event_index);
    void on_exit();

    bool should_exit(double capture_bps, std::uint64_t event_index, bool kill_switch) const;

    double size_multiplier() const noexcept;
    BpsRegime regime() const noexcept { return regime_; }

    double current_cost_bps() const noexcept { return current_cost_bps_; }
    double min_observed_bps() const noexcept { return min_observed_bps_; }
    double p10_bps() const noexcept { return p10_bps_; }
    double p50_bps() const noexcept { return p50_bps_; }

    std::size_t observations() const noexcept { return count_; }
    std::size_t allowed() const noexcept { return allowed_; }
    std::size_t blocked_out_of_band() const noexcept { return blocked_out_of_band_; }
    std::size_t blocked_no_edge() const noexcept { return blocked_no_edge_; }
    std::size_t blocked_unstable() const noexcept { return blocked_unstable_; }
    std::size_t blocked_rate() const noexcept { return blocked_rate_; }
    std::size_t blocked_warmup() const noexcept { return blocked_warmup_; }
    std::size_t blocked_stale() const noexcept { return blocked_stale_; }
    std::size_t blocked_no_capture() const noexcept { return blocked_no_capture_; }
    std::size_t below_floor_observations() const noexcept { return below_floor_; }

private:
    // Percentiles are refreshed on a fixed observation count, never on wall
    // time, so a given input sequence always produces the same outputs. The
    // first `warmup` observations refresh every time so classification is
    // available as early as possible; after that the order statistics are
    // rebuilt once per interval instead of once per event.
    static constexpr std::uint64_t kPercentileInterval = 64;

    void recompute_percentiles();
    void rescan_min();
    static double percentile(std::vector<double>& scratch, std::size_t n, double q);

    BpsGateConfig cfg_;
    std::vector<double> buffer_;   // ring of recent costs
    std::vector<double> scratch_;  // order-statistic scratch, sized once
    std::size_t head_ = 0;
    std::size_t count_ = 0;
    std::uint64_t observations_ = 0;  // total observations, never saturates

    double current_cost_bps_ = 0.0;
    double last_capture_bps_ = 0.0;
    std::uint64_t last_event_index_ = 0;
    double min_observed_bps_ = 0.0;
    double p10_bps_ = 0.0;
    double p50_bps_ = 0.0;
    BpsRegime regime_ = BpsRegime::High;

    std::size_t consecutive_low_ = 0;
    std::uint64_t low_streak_start_ = 0;
    std::size_t below_floor_ = 0;

    std::uint64_t entries_this_window_ = 0;
    std::uint64_t window_start_event_ = 0;

    std::uint64_t entry_event_ = 0;
    bool in_position_ = false;

    std::size_t allowed_ = 0;
    std::size_t blocked_out_of_band_ = 0;
    std::size_t blocked_no_edge_ = 0;
    std::size_t blocked_unstable_ = 0;
    std::size_t blocked_rate_ = 0;
    std::size_t blocked_warmup_ = 0;
    std::size_t blocked_stale_ = 0;
    std::size_t blocked_no_capture_ = 0;
};

}  // namespace lowlatency
