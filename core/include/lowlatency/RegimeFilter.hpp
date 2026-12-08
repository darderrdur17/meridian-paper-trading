#pragma once

// Tape regime check used by the paper-daemon signal builder. A signal is
// suppressed when the move over the lookback window is too small to pay for
// cost, or so large that it looks like a trend. Both the clock and the window
// are integer counts of observations and prices, never wall time, so the
// result is reproducible from the input sequence alone.

#include <cmath>
#include <cstddef>
#include <deque>

namespace lowlatency {

// Returns true when the tape is outside the tradable band. `move_bps` receives
// the signed move over the window, or zero when there is not enough history.
inline bool regime_rejects(const std::deque<double>& prices,
                           double last_price,
                           int regime_window,
                           double min_move_bps,
                           double max_trend_bps,
                           double& move_bps) {
    move_bps = 0.0;
    if (static_cast<int>(prices.size()) < regime_window + 1) {
        return true;
    }
    const std::size_t prior_index = prices.size() - 1 - static_cast<std::size_t>(regime_window);
    const double prior = prices[prior_index];
    move_bps = (last_price / prior - 1.0) * 10000.0;
    const double abs_move = std::fabs(move_bps);
    return abs_move < min_move_bps || abs_move > max_trend_bps;
}

}  // namespace lowlatency
