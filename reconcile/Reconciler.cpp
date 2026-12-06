#include "reconcile/Reconciler.hpp"

#include <cmath>
#include <set>
#include <string>

namespace meridian {

void Reconciler::reconcile(OrderManager& orders,
                           IExchange& exchange,
                           RiskEngine& risk,
                           AuditLog& audit) {
    reconcile(orders, exchange, risk, audit, "periodic");
}

void Reconciler::reconcile(OrderManager& orders,
                           IExchange& exchange,
                           RiskEngine& risk,
                           AuditLog& audit,
                           const std::string& reason) {
    std::set<std::string> local_open;
    for (const OrderRecord& record : orders.open_orders()) {
        local_open.insert(record.request.client_order_id);
    }

    std::set<std::string> exchange_open;
    for (const OrderUpdate& update : exchange.open_orders()) {
        exchange_open.insert(update.client_order_id);
    }

    bool drift = false;
    for (const std::string& id : local_open) {
        if (exchange_open.find(id) == exchange_open.end()) {
            audit.append("reconcile_drift",
                         Json{{"client_order_id", id}, {"detail", "local open, exchange absent"}, {"reason", reason}});
            drift = true;
        }
    }
    for (const std::string& id : exchange_open) {
        if (local_open.find(id) == local_open.end()) {
            audit.append("reconcile_drift",
                         Json{{"client_order_id", id}, {"detail", "exchange open, local absent"}, {"reason", reason}});
            drift = true;
        }
    }

    double exchange_btc = 0.0;
    for (const Balance& balance : exchange.balances()) {
        if (balance.asset == "BTC") {
            exchange_btc = balance.free;
        }
    }
    if (std::fabs(exchange_btc - orders.position_btc()) > 1e-9) {
        audit.append("reconcile_drift",
                     Json{{"detail", "position mismatch"}, {"reason", reason},
                          {"local_btc", orders.position_btc()},
                          {"exchange_btc", exchange_btc}});
        drift = true;
    }

    if (drift) {
        risk.set_halted(true);
        audit.append("trading_halted", Json{{"reason", "reconciliation drift"}, {"phase", reason}});
    } else {
        audit.append("reconcile_ok", Json{{"open_orders", static_cast<int>(local_open.size())}, {"reason", reason}});
    }
}

}  // namespace meridian
