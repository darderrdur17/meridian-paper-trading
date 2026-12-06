#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <queue>
#include <string>
#include <vector>

#include "common/Signing.hpp"
#include "common/TlsClient.hpp"
#include "exchange/BinanceSpotExchange.hpp"
#include "exchange/MarketDataFeed.hpp"
#include "exchange/SecretsLoader.hpp"

namespace {

using meridian::Json;
using meridian::net::HttpResponse;

std::string path_of(const std::string& url) {
    const std::size_t scheme = url.find("://");
    const std::size_t start = scheme == std::string::npos ? 0 : scheme + 3;
    const std::size_t slash = url.find('/', start);
    if (slash == std::string::npos) return "/";
    const std::size_t query = url.find('?', slash);
    return query == std::string::npos ? url.substr(slash) : url.substr(slash, query - slash);
}

class MockHttpTransport final : public meridian::net::HttpTransport {
public:
    std::map<std::string, HttpResponse> responses;
    std::vector<std::string> urls;
    std::vector<std::string> api_keys;

    HttpResponse request(const std::string& method,
                         const std::string& url,
                         const std::map<std::string, std::string>& headers,
                         const std::string& body,
                         std::string& error) override {
        urls.push_back(url);
        api_keys.push_back(headers.count("X-MBX-APIKEY") ? headers.at("X-MBX-APIKEY") : "");
        (void)body;
        const std::string key = method + " " + path_of(url);
        auto it = responses.find(key);
        if (it == responses.end()) {
            error = "no mock response for " + key;
            return {};
        }
        return it->second;
    }
};

class MockWsTransport final : public meridian::net::WsTransport {
public:
    std::queue<std::string> messages;
    std::string url;

    bool connect(const std::string& target, std::string& error) override {
        url = target;
        (void)error;
        return true;
    }
    bool next_message(std::string& message, std::string& error) override {
        (void)error;
        if (messages.empty()) return false;
        message = messages.front();
        messages.pop();
        return true;
    }
    void close() override {}
};

std::shared_ptr<meridian::BinanceSpotExchange> make_exchange(
    const std::shared_ptr<MockHttpTransport>& http,
    const std::shared_ptr<MockWsTransport>& ws,
    std::int64_t& clock_value) {
    return std::make_shared<meridian::BinanceSpotExchange>(
        std::string{"https://testnet.binance.vision"},
        meridian::ExchangeSecrets{"key", "secret"},
        http,
        ws,
        [&clock_value]() { return clock_value += 1000; });
}

TEST(Signing, IsDeterministicAndKeyDependent) {
    using meridian::signing::hmac_sha256_hex;
    const std::string first = hmac_sha256_hex("secret", "symbol=BTCUSDT");
    EXPECT_EQ(first, hmac_sha256_hex("secret", "symbol=BTCUSDT"));
    EXPECT_NE(first, hmac_sha256_hex("other", "symbol=BTCUSDT"));
    EXPECT_EQ(first.size(), 64u);
}

TEST(SecretsLoader, RejectsUnsupportedSource) {
    std::string error;
    const auto secrets = meridian::SecretsLoader::load("file", error);
    EXPECT_TRUE(secrets.api_key.empty());
    EXPECT_EQ(error, "secrets_source must be env");
}

TEST(TlsClient, RejectsHostOutsideAllowlist) {
    meridian::net::OpenSslHttpTransport transport({"api.binance.com"});
    std::string error;
    transport.request("GET", "https://evil.example/api", {}, "", error);
    EXPECT_NE(error.find("not allowlisted"), std::string::npos);
}

TEST(BinanceSpotExchange, SignsAndSubmitsOrder) {
    auto http = std::make_shared<MockHttpTransport>();
    auto ws = std::make_shared<MockWsTransport>();
    std::int64_t clock_value = 0;
    auto exchange = make_exchange(http, ws, clock_value);
    http->responses["POST /api/v3/order"] = HttpResponse{
        200, R"({"orderId":1,"clientOrderId":"CLI-1","status":"NEW","executedQty":"0","cummulativeQuoteQty":"0","time":100})"};

    meridian::OrderRequest request;
    request.client_order_id = "CLI-1";
    request.side = "BUY";
    request.type = "LIMIT";
    request.price = 50000.0;
    request.qty = 0.001;
    std::string error;
    EXPECT_TRUE(exchange->place_order(request, error));
    EXPECT_TRUE(error.empty());
    ASSERT_FALSE(http->urls.empty());
    EXPECT_NE(http->urls[0].find("signature="), std::string::npos);
    EXPECT_EQ(http->api_keys[0], "key");
}

TEST(BinanceSpotExchange, RecoversDuplicateClientOrderId) {
    auto http = std::make_shared<MockHttpTransport>();
    auto ws = std::make_shared<MockWsTransport>();
    std::int64_t clock_value = 0;
    auto exchange = make_exchange(http, ws, clock_value);
    http->responses["POST /api/v3/order"] = HttpResponse{400, R"({"code":-2010,"msg":"Unknown order sent"})"};
    http->responses["GET /api/v3/order"] = HttpResponse{
        200, R"({"orderId":2,"clientOrderId":"CLI-2","status":"NEW","executedQty":"0","cummulativeQuoteQty":"0","time":100})"};

    meridian::OrderRequest request;
    request.client_order_id = "CLI-2";
    request.side = "BUY";
    request.type = "LIMIT";
    request.price = 50000.0;
    request.qty = 0.001;
    std::string error;
    EXPECT_TRUE(exchange->place_order(request, error));
    EXPECT_TRUE(error.empty());
}

TEST(BinanceSpotExchange, ParsesUserStreamExecutionReport) {
    auto http = std::make_shared<MockHttpTransport>();
    auto ws = std::make_shared<MockWsTransport>();
    std::int64_t clock_value = 0;
    auto exchange = make_exchange(http, ws, clock_value);
    http->responses["POST /api/v3/userDataStream"] = HttpResponse{200, R"({"listenKey":"abc"})"};
    ws->messages.push(R"({"e":"executionReport","c":"CLI-3","i":7,"X":"FILLED","z":"0.001","Z":"50","T":123})");

    std::string error;
    ASSERT_TRUE(exchange->start_user_stream(error));
    EXPECT_NE(ws->url.find("/ws/abc"), std::string::npos);
    const auto updates = exchange->poll_updates();
    ASSERT_EQ(updates.size(), 1u);
    EXPECT_EQ(updates[0].client_order_id, "CLI-3");
    EXPECT_EQ(updates[0].status, meridian::OrderStatus::Filled);
    EXPECT_NEAR(updates[0].avg_price, 50000.0, 1e-9);
}

TEST(BinanceMarketData, ParsesTradeAndDetectsStale) {
    auto ws = std::make_shared<MockWsTransport>();
    std::int64_t clock_value = 1000;
    meridian::BinanceMarketData feed(
        "wss://stream.testnet.binance.vision/ws/btcusdt@aggTrade", ws, 5000,
        [&clock_value]() { return clock_value; });
    std::string error;
    ASSERT_TRUE(feed.connect(error));
    ws->messages.push(R"({"e":"aggTrade","a":42,"p":"50000","q":"0.002","T":900,"m":false,"M":true})");
    lowlatency::TradeEvent event;
    ASSERT_TRUE(feed.next(event, error));
    EXPECT_EQ(event.trade_id, 42u);
    EXPECT_NEAR(event.price, 50000.0, 1e-9);
    EXPECT_FALSE(feed.is_stale());
    clock_value += 5000;
    EXPECT_TRUE(feed.is_stale());
}

}  // namespace
