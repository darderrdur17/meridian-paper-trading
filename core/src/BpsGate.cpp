#include <lowlatency/BpsGate.hpp>

#include <algorithm>
#include <cmath>

namespace lowlatency {
namespace {

constexpr double kEpsilon = 1e-12;

}  // namespace

BpsGate::BpsGate(BpsGateConfig cfg) : cfg_(cfg) {
    if (cfg_.window == 0) cfg_.window = 1;
    // Warmup can never exceed the window, or the gate would never open.
    if (cfg_.warmup > cfg_.window) cfg_.warmup = cfg_.window;
    if (cfg_.stability_samples > cfg_.window) cfg_.stability_samples = cfg_.window;
    if (cfg_.events_per_hour == 0) cfg_.events_per_hour = 1;
    buffer_.assign(cfg_.window, 0.0);
    scratch_.assign(cfg_.window, 0.0);
}

void BpsGate::observe(double cost_bps, double capture_bps, std::uint64_t event_index) {
    last_event_index_ = event_index;
    last_capture_bps_ = capture_bps;
    current_cost_bps_ = cost_bps;

    if (count_ < cfg_.window) {
        buffer_[count_] = cost_bps;
        ++count_;
    } else {
        buffer_[head_] = cost_bps;
        head_ = (head_ + 1) % cfg_.window;
    }
    ++observations_;

    // Minimum, kept incrementally. Scanning the window on every eviction would
    // be O(n) per event, and with a constant cost the evicted value is always
    // the current minimum, so that scan would fire on every single event.
    // Instead the running minimum only falls here and is re-derived from the
    // window on each recompute tick, so it is exact on ticks and can only
    // understate the window minimum by at most one interval between them.
    if (count_ == 1 || cost_bps < min_observed_bps_) {
        min_observed_bps_ = cost_bps;
    }

    if (observations_ <= cfg_.warmup || observations_ % kPercentileInterval == 0) {
        recompute_percentiles();
    }

    if (cost_bps < cfg_.band_floor_bps - kEpsilon) {
        ++below_floor_;
    }

    // Regime. The ceiling gates; the floor is reported and only gates when the
    // configuration explicitly forbids trading below it.
    if (cost_bps <= cfg_.band_ceil_bps + kEpsilon) {
        if (regime_ != BpsRegime::Low) {
            low_streak_start_ = event_index;
        }
        regime_ = BpsRegime::Low;
        ++consecutive_low_;
    } else {
        regime_ = (cost_bps <= p50_bps_ + kEpsilon) ? BpsRegime::Mid : BpsRegime::High;
        consecutive_low_ = 0;
    }
}

void BpsGate::rescan_min() {
    if (count_ == 0) return;
    min_observed_bps_ = buffer_[0];
    for (std::size_t i = 1; i < count_; ++i) {
        min_observed_bps_ = std::min(min_observed_bps_, buffer_[i]);
    }
}

void BpsGate::recompute_percentiles() {
    if (count_ == 0) return;
    rescan_min();
    for (std::size_t i = 0; i < count_; ++i) scratch_[i] = buffer_[i];
    p10_bps_ = percentile(scratch_, count_, 0.10);
    p50_bps_ = percentile(scratch_, count_, 0.50);
}

double BpsGate::percentile(std::vector<double>& scratch, std::size_t n, double q) {
    if (n == 0) return 0.0;
    // Nearest rank, deterministic. q=0.5 with n=1 returns the single value.
    double rank = std::ceil(q * static_cast<double>(n));
    std::size_t index = rank <= 1.0 ? 1 : static_cast<std::size_t>(rank);
    index = std::min(index, n);
    // Only the requested order statistic is needed, so nth_element is used
    // instead of a full sort. The value at that position is exactly the one a
    // full sort would place there, so results are identical and the cost drops
    // from O(n log n) to O(n).
    std::nth_element(scratch.begin(),
                     scratch.begin() + static_cast<std::ptrdiff_t>(index - 1),
                     scratch.begin() + static_cast<std::ptrdiff_t>(n));
    return scratch[index - 1];
}

GateDecision BpsGate::decide(std::uint64_t event_index, std::uint64_t last_book_update) const {
    if (event_index > last_book_update &&
        event_index - last_book_update > cfg_.staleness_events) {
        return GateDecision::BlockStale;
    }
    if (count_ < cfg_.warmup) {
        return GateDecision::BlockWarmup;
    }
    // Hard floor: a cost at or above the measured edge has no margin. Strict,
    // so exactly break-even is refused.
    if (current_cost_bps_ >= cfg_.edge_bps - kEpsilon) {
        return GateDecision::BlockNoEdge;
    }
    if (regime_ != BpsRegime::Low) {
        return GateDecision::BlockOutOfBand;
    }
    if (!cfg_.admit_below_floor && current_cost_bps_ < cfg_.band_floor_bps - kEpsilon) {
        return GateDecision::BlockOutOfBand;
    }
    if (consecutive_low_ < cfg_.stability_samples) {
        return GateDecision::BlockUnstable;
    }
    if (last_capture_bps_ < cfg_.min_capture_bps - kEpsilon) {
        return GateDecision::BlockNoCapture;
    }
    if (entries_this_window_ >= static_cast<std::uint64_t>(cfg_.max_entries_per_hour)) {
        return GateDecision::BlockRate;
    }
    return GateDecision::Allow;
}

void BpsGate::on_entry(std::uint64_t event_index) {
    if (event_index - window_start_event_ >= cfg_.events_per_hour) {
        window_start_event_ = event_index;
        entries_this_window_ = 0;
    }
    ++entries_this_window_;
    in_position_ = true;
    entry_event_ = event_index;
    ++allowed_;
}

void BpsGate::on_exit() {
    in_position_ = false;
}

bool BpsGate::should_exit(double capture_bps, std::uint64_t event_index,
                          bool kill_switch) const {
    if (kill_switch) return true;
    if (!in_position_) return false;
    // Capture, not cost, is the varying quantity in maker mode, so the
    // cost-based exit is expressed here.
    if (capture_bps < cfg_.min_capture_bps - kEpsilon) return true;
    if (event_index >= entry_event_ && event_index - entry_event_ >= cfg_.max_hold_events) {
        return true;
    }
    return false;
}

double BpsGate::size_multiplier() const noexcept {
    double base = 0.0;
    if (regime_ == BpsRegime::Low) {
        base = 1.0;
    } else if (regime_ == BpsRegime::Mid) {
        base = 0.5;
    } else {
        return 0.0;
    }

    // Sustained-low decay. A permanently compressed cost means the opportunity
    // is crowded, not free, so exposure is reduced rather than held.
    const std::uint64_t span = cfg_.window * cfg_.decay_after_windows;
    if (span > 0 && last_event_index_ > low_streak_start_) {
        const std::uint64_t elapsed = last_event_index_ - low_streak_start_;
        if (elapsed > span) {
            const double windows_over =
                static_cast<double>(elapsed - span) / static_cast<double>(cfg_.window);
            const double steps = std::floor(windows_over);
            base *= std::pow(cfg_.decay_factor, steps);
            base = std::max(base, cfg_.decay_floor);
        }
    }
    return base;
}

}  // namespace lowlatency
