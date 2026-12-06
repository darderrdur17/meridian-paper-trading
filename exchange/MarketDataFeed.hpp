#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "common/TlsClient.hpp"
#include "lowlatency/types.hpp"

namespace meridian {

class MarketDataFeed {
public:
    virtual ~MarketDataFeed() = default;
    virtual bool next(lowlatency::TradeEvent& event, std::string& error) = 0;
    virtual bool is_stale() const = 0;
    virtual std::int64_t last_event_ms() const = 0;
};

class BinanceMarketData final : public MarketDataFeed {
public:
    using Clock = std::function<std::int64_t()>;

    BinanceMarketData(std::string url,
                      std::shared_ptr<net::WsTransport> transport,
                      std::int64_t staleness_ms,
                      Clock clock);

    bool connect(std::string& error);
    bool next(lowlatency::TradeEvent& event, std::string& error) override;
    bool is_stale() const override;
    std::int64_t last_event_ms() const override;

private:
    std::string url_;
    std::shared_ptr<net::WsTransport> transport_;
    std::int64_t staleness_ms_;
    Clock clock_;
    std::int64_t last_event_ms_{0};
};

}  // namespace meridian
