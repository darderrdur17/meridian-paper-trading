#include "exchange/MarketDataFeed.hpp"

#include <lowlatency/json.hpp>

namespace meridian {

double number_value(const nlohmann::json& value, const char* key, double fallback) {
    if (value.contains(key) == false) {
        return fallback;
    }
    const nlohmann::json& item = value.at(key);
    if (item.is_number()) {
        return item.get<double>();
    }
    if (item.is_string()) {
        try {
            return std::stod(item.get<std::string>());
        } catch (const std::exception&) {
            return fallback;
        }
    }
    return fallback;
}


BinanceMarketData::BinanceMarketData(std::string url,
                                     std::shared_ptr<net::WsTransport> transport,
                                     std::int64_t staleness_ms,
                                     Clock clock)
    : url_(std::move(url)),
      transport_(std::move(transport)),
      staleness_ms_(staleness_ms),
      clock_(std::move(clock)) {}

bool BinanceMarketData::connect(std::string& error) {
    if (transport_ == nullptr) {
        error = "market data transport is not configured";
        return false;
    }
    return transport_->connect(url_, error);
}

bool BinanceMarketData::next(lowlatency::TradeEvent& event, std::string& error) {
    if (transport_ == nullptr) {
        error = "market data transport is not configured";
        return false;
    }
    std::string message;
    if (transport_->next_message(message, error) == false) {
        return false;
    }
    nlohmann::json value;
    try {
        value = nlohmann::json::parse(message);
    } catch (const std::exception&) {
        return false;
    }
    if (value.value("e", std::string{}) != "aggTrade") {
        return false;
    }
    const double price = number_value(value, "p", 0.0);
    const double qty = number_value(value, "q", 0.0);
    if (price <= 0.0 || qty <= 0.0) {
        return false;
    }
    event.trade_id = static_cast<std::uint64_t>(number_value(value, "a", 0.0));
    event.price = price;
    event.qty = qty;
    event.quote_qty = price * qty;
    event.timestamp_ms = static_cast<std::int64_t>(number_value(value, "T", 0.0));
    event.is_buyer_maker = value.value("m", false);
    event.is_best_match = value.value("M", false);
    last_event_ms_ = clock_ ? clock_() : event.timestamp_ms;
    return true;
}

bool BinanceMarketData::is_stale() const {
    if (staleness_ms_ <= 0) {
        return false;
    }
    const std::int64_t last = last_event_ms();
    return last <= 0 || (clock_ ? clock_() : last) - last >= staleness_ms_;
}

std::int64_t BinanceMarketData::last_event_ms() const {
    return last_event_ms_;
}

}  // namespace meridian
