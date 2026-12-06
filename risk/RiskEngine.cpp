#include "risk/RiskEngine.hpp"

#include <cmath>

namespace meridian {

RiskEngine::RiskEngine(RiskLimits limits) : limits_(limits) {}

RiskLimits RiskEngine::defaults() {
    return RiskLimits{};
}

void RiskEngine::set_halted(bool halted) {
    halted_ = halted;
}

bool RiskEngine::check(const OrderRequest& request,
                       const RiskContext& context,
                       std::string& error) const {
    if (halted_) {
        error = "trading is halted";
        return false;
    }
    if (context.last_price <= 0.0) {
        error = "no usable market price";
        return false;
    }
    if (request.qty <= 0.0) {
        error = "qty must be positive";
        return false;
    }
    if (request.side != "BUY" && request.side != "SELL") {
        error = "side must be BUY or SELL";
        return false;
    }
    if (request.type != "LIMIT" && request.type != "MARKET") {
        error = "type must be LIMIT or MARKET";
        return false;
    }

    const double reference_price = request.type == "MARKET" ? context.last_price : request.price;
    if (reference_price <= 0.0) {
        error = "price must be positive";
        return false;
    }

    const double notional = reference_price * request.qty;
    if (notional > limits_.max_order_notional_usdt) {
        error = "order notional exceeds limit";
        return false;
    }
    if (context.orders_last_minute >= limits_.max_orders_per_minute) {
        error = "order rate limit exceeded";
        return false;
    }
    if (context.realized_pnl_usdt < -limits_.max_daily_loss_usdt) {
        error = "daily loss limit exceeded";
        return false;
    }

    if (request.side == "BUY") {
        if (context.position_btc + request.qty > limits_.max_position_btc) {
            error = "position limit exceeded";
            return false;
        }
    } else if (request.qty > context.position_btc + 1e-12) {
        error = "cannot sell more than current position";
        return false;
    }

    if (request.type == "LIMIT") {
        const double deviation = std::fabs(request.price - context.last_price) / context.last_price;
        if (deviation >= limits_.max_price_deviation_pct) {
            error = "price collar exceeded";
            return false;
        }
    }

    return true;
}

}  // namespace meridian
