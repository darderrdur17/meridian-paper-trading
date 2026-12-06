#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include <lowlatency/json.hpp>

namespace meridian {
using Json = nlohmann::json;

namespace ops {

enum class HealthState { Healthy, Degraded, Halted };

const char* to_string(HealthState state);

class HealthMonitor {
public:
    using Clock = std::function<std::int64_t()>;

    HealthMonitor(std::string path, Clock clock);

    void heartbeat(HealthState state, const std::string& detail);
    void record_reconnect();
    void record_stale();
    HealthState state() const { return state_; }
    int reconnects() const { return reconnects_; }
    int stale_events() const { return stale_events_; }
    Json snapshot() const;

private:
    std::string path_;
    Clock clock_;
    HealthState state_{HealthState::Healthy};
    int reconnects_{0};
    int stale_events_{0};
    std::int64_t last_heartbeat_ms_{0};
};

}  // namespace ops
}  // namespace meridian
