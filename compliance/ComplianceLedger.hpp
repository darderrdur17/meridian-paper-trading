#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "storage/Storage.hpp"

namespace meridian {

class ComplianceLedger {
public:
    explicit ComplianceLedger(Storage& storage);

    bool record_tax_lot(const std::string& client_order_id,
                        const std::string& symbol,
                        double qty,
                        double price,
                        double fee,
                        std::int64_t timestamp_ms,
                        std::string& error);

    bool record_fee(const std::string& client_order_id,
                    double fee_usdt,
                    std::int64_t timestamp_ms,
                    std::string& error);

    bool check_order(const std::string& client_order_id,
                     const std::string& jurisdiction,
                     bool restricted,
                     bool self_trade,
                     std::int64_t timestamp_ms,
                     std::string& error);

    std::vector<Json> records(const std::string& kind) const;

private:
    Storage& storage_;
};

}  // namespace meridian
