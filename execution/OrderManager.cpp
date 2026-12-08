#include "execution/OrderManager.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace meridian {
namespace {

std::int64_t system_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool is_active(OrderStatus status) {
    return status == OrderStatus::New || status == OrderStatus::Accepted ||
           status == OrderStatus::PartiallyFilled;
}

}  // namespace

OrderManager::OrderManager(IExchange& exchange,
                           RiskEngine& risk,
                           AuditLog& audit,
                           Storage& storage)
    : exchange_(exchange), risk_(risk), audit_(audit), storage_(storage) {
    for (const std::string& id : storage_.client_ids()) {
        known_client_ids_.insert(id);
    }
}

void OrderManager::set_clock(std::int64_t timestamp_ms) {
    clock_ms_ = timestamp_ms;
}

void OrderManager::reset_daily_pnl() {
    realized_pnl_usdt_ = 0.0;
    audit_.append("new_trading_day", Json{{"reset_realized_pnl", true}});
}

bool OrderManager::submit(OrderRequest request, std::string& error) {
    error.clear();
    if (request.client_order_id.empty()) {
        error = "client_order_id is required";
        return false;
    }
    if (orders_.find(request.client_order_id) != orders_.end() ||
        known_client_ids_.find(request.client_order_id) != known_client_ids_.end()) {
        audit_.append("duplicate_suppressed", Json{{"client_order_id", request.client_order_id}});
        ++duplicates_suppressed_;
        return true;
    }

    const std::int64_t now = clock_ms_ > 0 ? clock_ms_ : system_ms();
    RiskContext context;
    context.last_price = exchange_.last_price();
    context.position_btc = position_btc_;
    context.realized_pnl_usdt = realized_pnl_usdt_;
    context.orders_last_minute = orders_last_minute(now);

    if (risk_.check(request, context, error) == false) {
        audit_.append("order_rejected",
                      Json{{"client_order_id", request.client_order_id}, {"reason", error}});
        return false;
    }

    if (exchange_.place_order(request, error) == false) {
        audit_.append("order_rejected",
                      Json{{"client_order_id", request.client_order_id}, {"reason", error}});
        return false;
    }

    if (request.created_ms == 0) {
        request.created_ms = now;
    }
    OrderRecord record;
    record.request = request;
    record.status = OrderStatus::Accepted;
    record.created_ms = request.created_ms;
    record.updated_ms = now;
    orders_.emplace(request.client_order_id, record);
    known_client_ids_.insert(request.client_order_id);

    std::string storage_error;
    storage_.upsert_order(request.client_order_id,
                          request.symbol,
                          request.side,
                          request.type,
                          request.price,
                          request.qty,
                          to_string(record.status),
                          record.filled_qty,
                          record.avg_price,
                          record.created_ms,
                          record.updated_ms,
                          storage_error);
    if (storage_error.empty() == false) {
        audit_.append("storage_error", Json{{"detail", storage_error}});
    }

    recent_order_times_.push_back(now);
    audit_.append("order_submitted",
                  Json{{"client_order_id", request.client_order_id},
                       {"side", request.side},
                       {"type", request.type},
                       {"price", request.price},
                       {"qty", request.qty}});
    return true;
}

bool OrderManager::cancel(const std::string& client_order_id, std::string& error) {
    auto it = orders_.find(client_order_id);
    if (it == orders_.end()) {
        error = "unknown client_order_id";
        return false;
    }
    if (is_active(it->second.status) == false) {
        error = "order is not active";
        return false;
    }
    if (exchange_.cancel_order(client_order_id, error) == false) {
        audit_.append("cancel_rejected",
                      Json{{"client_order_id", client_order_id}, {"reason", error}});
        return false;
    }
    audit_.append("cancel_requested", Json{{"client_order_id", client_order_id}});
    return true;
}

void OrderManager::apply_updates(const std::vector<OrderUpdate>& updates) {
    for (const OrderUpdate& update : updates) {
        auto it = orders_.find(update.client_order_id);
        if (it == orders_.end()) {
            audit_.append("unknown_order_update",
                          Json{{"client_order_id", update.client_order_id}});
            continue;
        }
        OrderRecord& record = it->second;
        const double fill_delta = update.filled_qty - record.filled_qty;
        if (fill_delta > 1e-12) {
            record_fill(record, fill_delta, update.avg_price, record.updated_ms);
            ++fills_this_run_;
        }
        record.status = update.status;
        record.filled_qty = update.filled_qty;
        record.avg_price = update.avg_price;
        record.updated_ms = clock_ms_ > 0 ? clock_ms_ : update.timestamp_ms;

        std::string storage_error;
        storage_.upsert_order(record.request.client_order_id,
                              record.request.symbol,
                              record.request.side,
                              record.request.type,
                              record.request.price,
                              record.request.qty,
                              to_string(record.status),
                              record.filled_qty,
                              record.avg_price,
                              record.created_ms,
                              record.updated_ms,
                              storage_error);
        if (storage_error.empty() == false) {
            audit_.append("storage_error", Json{{"detail", storage_error}});
        }

        audit_.append("order_update",
                      Json{{"client_order_id", record.request.client_order_id},
                           {"status", to_string(record.status)},
                           {"filled_qty", record.filled_qty},
                           {"avg_price", record.avg_price},
                           {"reason", update.reason}});
    }
}

std::vector<OrderRecord> OrderManager::orders() const {
    std::vector<OrderRecord> result;
    result.reserve(orders_.size());
    for (const auto& entry : orders_) {
        result.push_back(entry.second);
    }
    std::sort(result.begin(), result.end(), [](const OrderRecord& left, const OrderRecord& right) {
        return left.created_ms < right.created_ms;
    });
    return result;
}

std::vector<OrderRecord> OrderManager::open_orders() const {
    std::vector<OrderRecord> result;
    for (const OrderRecord& record : orders()) {
        if (is_active(record.status)) {
            result.push_back(record);
        }
    }
    return result;
}

double OrderManager::position_btc() const {
    return position_btc_;
}

double OrderManager::realized_pnl_usdt() const {
    return realized_pnl_usdt_;
}

double OrderManager::average_cost() const {
    if (position_btc_ <= 1e-12) {
        return 0.0;
    }
    return cost_basis_total_ / position_btc_;
}

double OrderManager::unrealized_pnl_usdt(double last_price) const {
    if (position_btc_ <= 1e-12 || last_price <= 0.0) {
        return 0.0;
    }
    return (last_price - average_cost()) * position_btc_;
}

int OrderManager::orders_last_minute(std::int64_t now) {
    while (recent_order_times_.empty() == false && now - recent_order_times_.front() >= 60000) {
        recent_order_times_.pop_front();
    }
    return static_cast<int>(recent_order_times_.size());
}

void OrderManager::record_fill(const OrderRecord& order,
                               double fill_qty,
                               double fill_price,
                               std::int64_t ts_ms) {
    fills_.push_back(Fill{order.request.side, fill_qty, fill_price, ts_ms});
    if (order.request.side == "BUY") {
        cost_basis_total_ += fill_qty * fill_price;
        position_btc_ += fill_qty;
    } else {
        const double avg_cost = average_cost();
        realized_pnl_usdt_ += (fill_price - avg_cost) * fill_qty;
        cost_basis_total_ -= avg_cost * fill_qty;
        position_btc_ -= fill_qty;
        if (std::fabs(position_btc_) < 1e-12) {
            position_btc_ = 0.0;
            cost_basis_total_ = 0.0;
        }
    }

    std::string storage_error;
    storage_.add_fill(order.request.client_order_id, fill_qty, fill_price, ts_ms, storage_error);
    if (storage_error.empty() == false) {
        audit_.append("storage_error", Json{{"detail", storage_error}});
    }
    audit_.append("fill",
                  Json{{"client_order_id", order.request.client_order_id},
                       {"side", order.request.side},
                       {"qty", fill_qty},
                       {"price", fill_price},
                       {"ts_ms", ts_ms}});
}

}  // namespace meridian
