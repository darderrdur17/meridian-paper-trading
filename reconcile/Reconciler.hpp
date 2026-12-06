#pragma once

#include <string>

#include "audit/AuditLog.hpp"
#include "exchange/IExchange.hpp"
#include "execution/OrderManager.hpp"
#include "risk/RiskEngine.hpp"

namespace meridian {

class Reconciler {
public:
    void reconcile(OrderManager& orders,
                   IExchange& exchange,
                   RiskEngine& risk,
                   AuditLog& audit);
    void reconcile(OrderManager& orders,
                   IExchange& exchange,
                   RiskEngine& risk,
                   AuditLog& audit,
                   const std::string& reason);
};

}  // namespace meridian
