#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <lowlatency/json.hpp>

#include "common/TlsClient.hpp"
#include "exchange/IExchange.hpp"
#include "exchange/SecretsLoader.hpp"

namespace meridian {
using Json = nlohmann::json;

class BinanceSpotExchange final : public IExchange {
public:
    using Clock = std::function<std::int64_t()>;

    BinanceSpotExchange(std::string base_url,
                        ExchangeSecrets secrets,
                        std::shared_ptr<net::HttpTransport> http,
                        std::shared_ptr<net::WsTransport> ws,
                        Clock clock);

    std::string name() const override;
    bool place_order(const OrderRequest& request, std::string& error) override;
    bool cancel_order(const std::string& client_order_id, std::string& error) override;
    std::vector<OrderUpdate> poll_updates() override;
    std::vector<OrderUpdate> open_orders() const override;
    std::vector<Balance> balances() const override;
    double last_price() const override;
    void on_market_price(double price, std::int64_t timestamp_ms) override;

    bool start_user_stream(std::string& error);
    bool keepalive_user_stream(std::string& error);
    const std::string& listen_key() const { return listen_key_; }

private:
    net::HttpResponse request(const std::string& method,
                              const std::string& path,
                              std::map<std::string, std::string> params,
                              bool signed_request,
                              std::string& error) const;
    bool throttle(std::string& error) const;
    bool order_exists(const std::string& client_order_id, std::string& error) const;
    static OrderStatus parse_status(const std::string& value);
    static OrderUpdate parse_order(const Json& value);

    std::string base_url_;
    ExchangeSecrets secrets_;
    std::shared_ptr<net::HttpTransport> http_;
    std::shared_ptr<net::WsTransport> ws_;
    Clock clock_;
    std::string listen_key_;
    mutable std::int64_t last_request_ms_{0};
    mutable std::string last_error_;
    mutable double last_price_{0.0};
    mutable std::int64_t last_price_ms_{0};
    std::mutex update_mutex_;
    std::vector<OrderUpdate> pending_updates_;
};

}  // namespace meridian
