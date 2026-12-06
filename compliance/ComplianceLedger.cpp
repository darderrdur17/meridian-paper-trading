#include "compliance/ComplianceLedger.hpp"

namespace meridian {

ComplianceLedger::ComplianceLedger(Storage& storage) : storage_(storage) {}

bool ComplianceLedger::record_tax_lot(const std::string& client_order_id,
                                      const std::string& symbol,
                                      double qty,
                                      double price,
                                      double fee,
                                      std::int64_t timestamp_ms,
                                      std::string& error) {
    Json payload = Json::object();
    payload["client_order_id"] = client_order_id;
    payload["symbol"] = symbol;
    payload["qty"] = qty;
    payload["price"] = price;
    payload["fee_usdt"] = fee;
    payload["cost_basis_usdt"] = qty * price + fee;
    return storage_.add_compliance_record("tax_lot", payload, timestamp_ms, error);
}

bool ComplianceLedger::record_fee(const std::string& client_order_id,
                                  double fee_usdt,
                                  std::int64_t timestamp_ms,
                                  std::string& error) {
    Json payload = Json::object();
    payload["client_order_id"] = client_order_id;
    payload["fee_usdt"] = fee_usdt;
    return storage_.add_compliance_record("fee", payload, timestamp_ms, error);
}

bool ComplianceLedger::check_order(const std::string& client_order_id,
                                   const std::string& jurisdiction,
                                   bool restricted,
                                   bool self_trade,
                                   std::int64_t timestamp_ms,
                                   std::string& error) {
    Json payload = Json::object();
    payload["client_order_id"] = client_order_id;
    payload["jurisdiction"] = jurisdiction;
    payload["restricted"] = restricted;
    payload["self_trade"] = self_trade;
    payload["allowed"] = restricted == false && self_trade == false;
    if (storage_.add_compliance_record("order_check", payload, timestamp_ms, error) == false) {
        return false;
    }
    if (payload["allowed"].get<bool>() == false) {
        error = "compliance check rejected the order";
        return false;
    }
    return true;
}

std::vector<Json> ComplianceLedger::records(const std::string& kind) const {
    return storage_.compliance_records(kind);
}

}  // namespace meridian
