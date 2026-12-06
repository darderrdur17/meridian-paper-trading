#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace meridian {

enum class OrderStatus {
    New,
    Accepted,
    PartiallyFilled,
    Filled,
    Cancelled,
    Rejected,
};

struct OrderRequest {
    std::string client_order_id;
    std::string symbol{"BTCUSDT"};
    std::string side{"BUY"};
    std::string type{"LIMIT"};
    double price{0.0};
    double qty{0.0};
    std::int64_t created_ms{0};
};

struct OrderUpdate {
    std::string client_order_id;
    std::string exchange_order_id;
    OrderStatus status{OrderStatus::New};
    double filled_qty{0.0};
    double avg_price{0.0};
    std::int64_t timestamp_ms{0};
    std::string reason;
};

struct Balance {
    std::string asset;
    double free{0.0};
    double locked{0.0};
};

class IExchange {
public:
    virtual ~IExchange() = default;
    virtual std::string name() const = 0;
    virtual bool place_order(const OrderRequest& request, std::string& error) = 0;
    virtual bool cancel_order(const std::string& client_order_id, std::string& error) = 0;
    virtual std::vector<OrderUpdate> poll_updates() = 0;
    virtual std::vector<OrderUpdate> open_orders() const = 0;
    virtual std::vector<Balance> balances() const = 0;
    virtual double last_price() const = 0;
    virtual void on_market_price(double price, std::int64_t timestamp_ms) = 0;
};

const char* to_string(OrderStatus status);

}  // namespace meridian
