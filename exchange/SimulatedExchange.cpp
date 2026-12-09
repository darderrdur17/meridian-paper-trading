#include "exchange/SimulatedExchange.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace meridian {
namespace {

bool almost_equal(double left, double right) {
    return std::fabs(left - right) < 1e-9;
}

}  // namespace

SimulatedExchange::SimulatedExchange(double starting_cash_usdt) {
    reset(starting_cash_usdt);
}

void SimulatedExchange::reset(double starting_cash_usdt) {
    orders_.clear();
    active_order_ids_.clear();
    updates_.clear();
    last_price_ = 0.0;
    last_ts_ms_ = 0;
    cash_ = starting_cash_usdt;
    btc_ = 0.0;
    fees_paid_ = 0.0;
    exchange_id_counter_ = 0;
}

std::string SimulatedExchange::name() const {
    return "SIMULATED";
}

bool SimulatedExchange::is_active(OrderStatus status) const {
    return status == OrderStatus::New || status == OrderStatus::Accepted ||
           status == OrderStatus::PartiallyFilled;
}

void SimulatedExchange::push_update(const Pending& pending, const std::string& reason) {
    updates_.push_back(OrderUpdate{pending.request.client_order_id,
                                   pending.exchange_id,
                                   pending.status,
                                   pending.filled_qty,
                                   pending.avg_price,
                                   pending.updated_ms,
                                   reason});
}

bool SimulatedExchange::place_order(const OrderRequest& request, std::string& error) {
    if (request.client_order_id.empty()) {
        error = "client_order_id is required";
        return false;
    }
    if (orders_.find(request.client_order_id) != orders_.end()) {
        error = "client_order_id already exists";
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
    if (last_price_ <= 0.0) {
        error = "no market price available";
        return false;
    }

    Pending pending;
    pending.request = request;
    pending.exchange_id = "SIM-" + std::to_string(++exchange_id_counter_);
    pending.status = OrderStatus::Accepted;
    pending.updated_ms = request.created_ms;

    if (request.type == "MARKET") {
        try_fill(pending, last_price_, last_ts_ms_);
    } else if (request.type != "LIMIT") {
        error = "type must be LIMIT or MARKET";
        return false;
    }

    orders_.emplace(request.client_order_id, pending);
    // MARKET orders fill (or are rejected) at placement and never need a
    // scan on later market events. LIMIT orders are indexed here so the
    // scanner never has to walk the full history.
    if (request.type == "LIMIT") {
        active_order_ids_.insert(request.client_order_id);
    }
    return true;
}

bool SimulatedExchange::cancel_order(const std::string& client_order_id, std::string& error) {
    auto it = orders_.find(client_order_id);
    if (it == orders_.end()) {
        error = "unknown client_order_id";
        return false;
    }
    if (!is_active(it->second.status)) {
        error = "order is not active";
        return false;
    }
    it->second.status = OrderStatus::Cancelled;
    it->second.updated_ms = last_ts_ms_;
    active_order_ids_.erase(client_order_id);
    push_update(it->second, "cancelled by client");
    return true;
}

std::vector<OrderUpdate> SimulatedExchange::poll_updates() {
    std::vector<OrderUpdate> result;
    result.swap(updates_);
    return result;
}

std::vector<OrderUpdate> SimulatedExchange::open_orders() const {
    std::vector<OrderUpdate> result;
    for (const auto& entry : orders_) {
        const Pending& pending = entry.second;
        if (is_active(pending.status)) {
            result.push_back(OrderUpdate{pending.request.client_order_id,
                                         pending.exchange_id,
                                         pending.status,
                                         pending.filled_qty,
                                         pending.avg_price,
                                         pending.updated_ms,
                                         ""});
        }
    }
    return result;
}

std::vector<Balance> SimulatedExchange::balances() const {
    return {Balance{"USDT", cash_, 0.0}, Balance{"BTC", btc_, 0.0}};
}

void SimulatedExchange::on_market_price(double price, std::int64_t timestamp_ms) {
    if (price <= 0.0) {
        return;
    }
    last_price_ = price;
    last_ts_ms_ = timestamp_ms;
    for (auto id_it = active_order_ids_.begin(); id_it != active_order_ids_.end();) {
        auto order_it = orders_.find(*id_it);
        if (order_it == orders_.end()) {
            id_it = active_order_ids_.erase(id_it);
            continue;
        }
        Pending& pending = order_it->second;
        if (!is_active(pending.status) || pending.request.type != "LIMIT") {
            id_it = active_order_ids_.erase(id_it);
            continue;
        }
        const bool should_fill = pending.request.side == "BUY"
                                     ? price <= pending.request.price
                                     : price >= pending.request.price;
        // try_fill can erase the current id when it fills or rejects, so
        // advance first and keep the iterator independent of that erasure.
        ++id_it;
        if (should_fill) {
            try_fill(pending, pending.request.price, timestamp_ms);
        }
    }
}

void SimulatedExchange::try_fill(Pending& pending, double price, std::int64_t timestamp_ms) {
    const double remaining = pending.request.qty - pending.filled_qty;
    if (remaining <= 0.0 || almost_equal(remaining, 0.0)) {
        return;
    }

    if (pending.request.side == "BUY") {
        const double cost = remaining * price;
        const double fee = cost * fee_bps_ / 10000.0;
        if (cost + fee > cash_) {
            pending.status = OrderStatus::Rejected;
            pending.updated_ms = timestamp_ms;
            active_order_ids_.erase(pending.request.client_order_id);
            push_update(pending, "insufficient USDT");
            return;
        }
        cash_ -= cost + fee;
        fees_paid_ += fee;
        btc_ += remaining;
    } else {
        if (remaining > btc_) {
            pending.status = OrderStatus::Rejected;
            pending.updated_ms = timestamp_ms;
            active_order_ids_.erase(pending.request.client_order_id);
            push_update(pending, "insufficient BTC");
            return;
        }
        const double proceeds = remaining * price;
        const double fee = proceeds * fee_bps_ / 10000.0;
        btc_ -= remaining;
        cash_ += proceeds - fee;
        fees_paid_ += fee;
    }

    const double total_qty = pending.filled_qty + remaining;
    pending.avg_price = (pending.avg_price * pending.filled_qty + price * remaining) / total_qty;
    pending.filled_qty = total_qty;
    pending.status = OrderStatus::Filled;
    pending.updated_ms = timestamp_ms;
    active_order_ids_.erase(pending.request.client_order_id);
    push_update(pending, "filled");
}

}  // namespace meridian
