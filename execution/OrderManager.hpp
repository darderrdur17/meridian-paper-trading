#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "audit/AuditLog.hpp"
#include "exchange/IExchange.hpp"
#include "risk/RiskEngine.hpp"
#include "storage/Storage.hpp"

namespace meridian {

struct OrderRecord {
    OrderRequest request;
    OrderStatus status{OrderStatus::New};
    double filled_qty{0.0};
    double avg_price{0.0};
    std::int64_t created_ms{0};
    std::int64_t updated_ms{0};
};

class OrderManager {
public:
    OrderManager(IExchange& exchange,
                 RiskEngine& risk,
                 AuditLog& audit,
                 Storage& storage);

    bool submit(OrderRequest request, std::string& error);
    bool cancel(const std::string& client_order_id, std::string& error);
    void apply_updates(const std::vector<OrderUpdate>& updates);

    std::vector<OrderRecord> orders() const;
    std::vector<OrderRecord> open_orders() const;
    double position_btc() const;
    double realized_pnl_usdt() const;
    double unrealized_pnl_usdt(double last_price) const;
    double average_cost() const;
    std::uint64_t fills_this_run() const { return fills_this_run_; }
    // Duplicates are suppressed before the risk check, because idempotency is
    // a property of the order id rather than of trading state. They still
    // return success, so callers must subtract this from their accepted count
    // to report how many orders were genuinely submitted.
    std::uint64_t duplicates_suppressed() const { return duplicates_suppressed_; }
    void set_clock(std::int64_t timestamp_ms);
    void reset_daily_pnl();

private:
    struct Fill {
        std::string side;
        double qty{0.0};
        double price{0.0};
        std::int64_t ts_ms{0};
    };

    int orders_last_minute(std::int64_t now);
    void record_fill(const OrderRecord& order, double fill_qty, double fill_price, std::int64_t ts_ms);

    IExchange& exchange_;
    RiskEngine& risk_;
    AuditLog& audit_;
    Storage& storage_;
    std::map<std::string, OrderRecord> orders_;
    std::vector<Fill> fills_;
    std::deque<std::int64_t> recent_order_times_;
    std::set<std::string> known_client_ids_;
    std::int64_t clock_ms_{0};
    std::uint64_t fills_this_run_{0};
    std::uint64_t duplicates_suppressed_{0};
    double position_btc_{0.0};
    double cost_basis_total_{0.0};
    double realized_pnl_usdt_{0.0};
};

}  // namespace meridian
