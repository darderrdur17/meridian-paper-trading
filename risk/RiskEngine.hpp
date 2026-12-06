#pragma once

#include <string>

#include "exchange/IExchange.hpp"

namespace meridian {

struct RiskLimits {
    double max_order_notional_usdt{500.0};
    double max_position_btc{0.05};
    double max_daily_loss_usdt{200.0};
    int max_orders_per_minute{30};
    double max_price_deviation_pct{0.02};
};

struct RiskContext {
    double last_price{0.0};
    double position_btc{0.0};
    double realized_pnl_usdt{0.0};
    int orders_last_minute{0};
};

class RiskEngine {
public:
    explicit RiskEngine(RiskLimits limits);

    bool check(const OrderRequest& request,
               const RiskContext& context,
               std::string& error) const;

    void set_halted(bool halted);
    bool halted() const { return halted_; }

    const RiskLimits& limits() const { return limits_; }

    static RiskLimits defaults();

private:
    RiskLimits limits_;
    bool halted_{false};
};

}  // namespace meridian
