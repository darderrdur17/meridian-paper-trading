#include "exchange/BinanceSpotExchange.hpp"

#include <chrono>
#include <thread>

#include "common/Signing.hpp"

namespace meridian {
namespace {

constexpr std::int64_t kMinRequestSpacingMs = 60;

std::string ws_host_for(const std::string& base_url) {
    if (base_url.find("testnet.binance.vision") != std::string::npos) {
        return "wss://stream.testnet.binance.vision";
    }
    return "wss://stream.binance.com";
}


double number_value(const Json& value, const char* key, double fallback) {
    if (value.contains(key) == false) {
        return fallback;
    }
    const Json& item = value.at(key);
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

std::string string_value(const Json& value, const char* key, const char* fallback) {
    if (value.contains(key) == false || value.at(key).is_string() == false) {
        return fallback;
    }
    return value.at(key).get<std::string>();
}

std::string error_from_json(const std::string& body) {
    try {
        const Json value = Json::parse(body);
        if (value.contains("msg")) {
            return value["msg"].get<std::string>();
        }
    } catch (const std::exception&) {
    }
    return "exchange request failed";
}

}  // namespace

BinanceSpotExchange::BinanceSpotExchange(std::string base_url,
                                         ExchangeSecrets secrets,
                                         std::shared_ptr<net::HttpTransport> http,
                                         std::shared_ptr<net::WsTransport> ws,
                                         Clock clock)
    : base_url_(std::move(base_url)),
      secrets_(std::move(secrets)),
      http_(std::move(http)),
      ws_(std::move(ws)),
      clock_(std::move(clock)) {}

std::string BinanceSpotExchange::name() const {
    return "binance-spot";
}

bool BinanceSpotExchange::throttle(std::string& error) const {
    const std::int64_t now = clock_ ? clock_() : 0;
    const std::int64_t wait = kMinRequestSpacingMs - (now - last_request_ms_);
    if (wait > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(wait));
    }
    last_request_ms_ = clock_ ? clock_() : now;
    if (http_ == nullptr) {
        error = "HTTP transport is not configured";
        return false;
    }
    return true;
}

net::HttpResponse BinanceSpotExchange::request(const std::string& method,
                                               const std::string& path,
                                               std::map<std::string, std::string> params,
                                               bool signed_request,
                                               std::string& error) const {
    if (throttle(error) == false) {
        return {};
    }
    if (signed_request) {
        params["timestamp"] = std::to_string(clock_ ? clock_() : 0);
        params["recvWindow"] = "5000";
    }
    const std::string query = signing::query_string(params);
    std::string url = base_url_ + path;
    if (query.empty() == false) {
        url += "?" + query;
    }
    std::map<std::string, std::string> headers;
    if (signed_request) {
        headers["X-MBX-APIKEY"] = secrets_.api_key;
        const std::string signature = signing::hmac_sha256_hex(secrets_.api_secret, query);
        url += "&signature=" + signature;
    }
    net::HttpResponse response = http_->request(method, url, headers, "", error);
    if (error.empty() == false) {
        return response;
    }
    if (response.status < 200 || response.status >= 300) {
        error = error_from_json(response.body);
    }
    return response;
}

OrderStatus BinanceSpotExchange::parse_status(const std::string& value) {
    if (value == "NEW") return OrderStatus::New;
    if (value == "PARTIALLY_FILLED") return OrderStatus::PartiallyFilled;
    if (value == "FILLED") return OrderStatus::Filled;
    if (value == "CANCELED" || value == "EXPIRED") return OrderStatus::Cancelled;
    return OrderStatus::Rejected;
}

OrderUpdate BinanceSpotExchange::parse_order(const Json& value) {
    OrderUpdate update;
    update.client_order_id = value.contains("clientOrderId")
                                 ? string_value(value, "clientOrderId", "")
                                 : string_value(value, "c", "");
    update.exchange_order_id = std::to_string(
        static_cast<std::uint64_t>(number_value(value, value.contains("orderId") ? "orderId" : "i", 0.0)));
    update.status = parse_status(value.contains("status")
                                     ? string_value(value, "status", "")
                                     : string_value(value, "X", ""));
    update.filled_qty = number_value(value, value.contains("executedQty") ? "executedQty" : "z", 0.0);
    const double quote = number_value(
        value, value.contains("cummulativeQuoteQty") ? "cummulativeQuoteQty" : "Z", 0.0);
    update.avg_price = update.filled_qty > 0.0 ? quote / update.filled_qty : 0.0;
    update.timestamp_ms = static_cast<std::int64_t>(
        number_value(value, value.contains("time") ? "time" : "T", 0.0));
    return update;
}

bool BinanceSpotExchange::place_order(const OrderRequest& order, std::string& error) {
    std::map<std::string, std::string> params{
        {"symbol", order.symbol},
        {"side", order.side},
        {"type", order.type},
        {"quantity", std::to_string(order.qty)},
        {"newClientOrderId", order.client_order_id},
    };
    if (order.type == "LIMIT") {
        params["price"] = std::to_string(order.price);
        params["timeInForce"] = "GTC";
    }
    const net::HttpResponse response = request("POST", "/api/v3/order", params, true, error);
    if (error.empty() == false) {
        if (order_exists(order.client_order_id, error) == false) {
            return false;
        }
        error.clear();
        return true;
    }
    try {
        const Json value = Json::parse(response.body);
        const OrderUpdate update = parse_order(value);
        {
            std::lock_guard<std::mutex> lock(update_mutex_);
            pending_updates_.push_back(update);
        }
        return true;
    } catch (const std::exception& ex) {
        error = std::string("invalid order response: ") + ex.what();
        return false;
    }
}

bool BinanceSpotExchange::order_exists(const std::string& client_order_id, std::string& error) const {
    const std::map<std::string, std::string> params{
        {"symbol", "BTCUSDT"},
        {"origClientOrderId", client_order_id},
    };
    std::string query_error;
    const net::HttpResponse response = request("GET", "/api/v3/order", params, true, query_error);
    if (query_error.empty() == false || response.status < 200 || response.status >= 300) {
        error = "order was not accepted and could not be recovered";
        return false;
    }
    error.clear();
    return true;
}

bool BinanceSpotExchange::cancel_order(const std::string& client_order_id, std::string& error) {
    const std::map<std::string, std::string> params{
        {"symbol", "BTCUSDT"},
        {"origClientOrderId", client_order_id},
    };
    const net::HttpResponse response = request("DELETE", "/api/v3/order", params, true, error);
    return error.empty() && response.status >= 200 && response.status < 300;
}

std::vector<OrderUpdate> BinanceSpotExchange::poll_updates() {
    std::vector<OrderUpdate> result;
    {
        std::lock_guard<std::mutex> lock(update_mutex_);
        result.swap(pending_updates_);
    }
    if (ws_ == nullptr || listen_key_.empty()) {
        return result;
    }
    std::string message;
    std::string error;
    while (ws_->next_message(message, error)) {
        try {
            const Json value = Json::parse(message);
            if (value.value("e", std::string{}) != "executionReport") {
                continue;
            }
            result.push_back(parse_order(value));
        } catch (const std::exception&) {
            continue;
        }
    }
    return result;
}

std::vector<OrderUpdate> BinanceSpotExchange::open_orders() const {
    std::vector<OrderUpdate> result;
    const std::map<std::string, std::string> params{{"symbol", "BTCUSDT"}};
    std::string error;
    const net::HttpResponse response = request("GET", "/api/v3/openOrders", params, true, error);
    if (error.empty() == false) {
        last_error_ = error;
        return result;
    }
    try {
        for (const Json& value : Json::parse(response.body)) {
            result.push_back(parse_order(value));
        }
    } catch (const std::exception& ex) {
        last_error_ = std::string("invalid open orders response: ") + ex.what();
    }
    return result;
}

std::vector<Balance> BinanceSpotExchange::balances() const {
    std::vector<Balance> result;
    std::string error;
    const net::HttpResponse response = request("GET", "/api/v3/account", {}, true, error);
    if (error.empty() == false) {
        last_error_ = error;
        return result;
    }
    try {
        for (const Json& item : Json::parse(response.body)["balances"]) {
            Balance balance;
            balance.asset = item.value("asset", std::string{});
            balance.free = item.value("free", 0.0);
            balance.locked = item.value("locked", 0.0);
            result.push_back(balance);
        }
    } catch (const std::exception& ex) {
        last_error_ = std::string("invalid account response: ") + ex.what();
    }
    return result;
}

double BinanceSpotExchange::last_price() const {
    std::string error;
    const net::HttpResponse response =
        request("GET", "/api/v3/ticker/price", {{"symbol", "BTCUSDT"}}, false, error);
    if (error.empty() == false) {
        last_error_ = error;
        return last_price_;
    }
    try {
        last_price_ = Json::parse(response.body).value("price", 0.0);
        last_price_ms_ = clock_ ? clock_() : 0;
    } catch (const std::exception& ex) {
        last_error_ = std::string("invalid ticker response: ") + ex.what();
    }
    return last_price_;
}

void BinanceSpotExchange::on_market_price(double price, std::int64_t timestamp_ms) {
    if (price > 0.0) {
        last_price_ = price;
        last_price_ms_ = timestamp_ms;
    }
}

bool BinanceSpotExchange::start_user_stream(std::string& error) {
    if (ws_ == nullptr) {
        error = "WebSocket transport is not configured";
        return false;
    }
    const net::HttpResponse response = request("POST", "/api/v3/userDataStream", {}, false, error);
    if (error.empty() == false) {
        return false;
    }
    try {
        listen_key_ = Json::parse(response.body).value("listenKey", std::string{});
    } catch (const std::exception& ex) {
        error = std::string("invalid listen key response: ") + ex.what();
        return false;
    }
    if (listen_key_.empty()) {
        error = "empty listen key";
        return false;
    }
    const std::string url = ws_host_for(base_url_) + "/ws/" + listen_key_;
    return ws_->connect(url, error);
}

bool BinanceSpotExchange::keepalive_user_stream(std::string& error) {
    if (listen_key_.empty()) {
        error = "user stream is not started";
        return false;
    }
    const net::HttpResponse response = request("PUT", "/api/v3/userDataStream", {}, false, error);
    return error.empty() && response.status >= 200 && response.status < 300;
}

}  // namespace meridian
