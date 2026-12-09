#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "exchange/IExchange.hpp"

namespace meridian {

class SimulatedExchange final : public IExchange {
public:
    explicit SimulatedExchange(double starting_cash_usdt = 10000.0);

    std::string name() const override;
    bool place_order(const OrderRequest& request, std::string& error) override;
    bool cancel_order(const std::string& client_order_id, std::string& error) override;
    std::vector<OrderUpdate> poll_updates() override;
    std::vector<OrderUpdate> open_orders() const override;
    std::vector<Balance> balances() const override;
    double last_price() const override { return last_price_; }
    void on_market_price(double price, std::int64_t timestamp_ms) override;

    void reset(double starting_cash_usdt);

    // Fee charged on the notional of every fill, in basis points. Set from
    // config so the simulator cannot silently report a fee-free profit.
    void set_fee_bps(double fee_bps) { fee_bps_ = fee_bps; }
    double fee_bps() const { return fee_bps_; }
    double fees_paid() const { return fees_paid_; }

private:
    struct Pending {
        OrderRequest request;
        std::string exchange_id;
        OrderStatus status{OrderStatus::New};
        double filled_qty{0.0};
        double avg_price{0.0};
        std::int64_t updated_ms{0};
    };

    bool is_active(OrderStatus status) const;
    void push_update(const Pending& pending, const std::string& reason);
    void try_fill(Pending& pending, double price, std::int64_t timestamp_ms);

    std::map<std::string, Pending> orders_;
    // Active LIMIT ids only, ordered like orders_ so that same-event fills
    // keep the exact previous tie break when cash or inventory is scarce.
    std::set<std::string> active_order_ids_;
    std::vector<OrderUpdate> updates_;
    double last_price_{0.0};
    std::int64_t last_ts_ms_{0};
    double cash_{10000.0};
    double btc_{0.0};
    double fee_bps_{0.0};
    double fees_paid_{0.0};
    std::uint64_t exchange_id_counter_{0};
};

}  // namespace meridian
