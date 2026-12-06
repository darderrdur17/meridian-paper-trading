#include "ops/HealthMonitor.hpp"

#include <filesystem>
#include <fstream>

namespace meridian::ops {

const char* to_string(HealthState state) {
    switch (state) {
        case HealthState::Healthy: return "healthy";
        case HealthState::Degraded: return "degraded";
        case HealthState::Halted: return "halted";
    }
    return "unknown";
}

HealthMonitor::HealthMonitor(std::string path, Clock clock)
    : path_(std::move(path)), clock_(std::move(clock)) {}

Json HealthMonitor::snapshot() const {
    Json value = Json::object();
    value["state"] = to_string(state_);
    value["reconnects"] = reconnects_;
    value["stale_events"] = stale_events_;
    value["last_heartbeat_ms"] = last_heartbeat_ms_;
    return value;
}

void HealthMonitor::heartbeat(HealthState state, const std::string& detail) {
    state_ = state;
    last_heartbeat_ms_ = clock_ ? clock_() : 0;
    Json value = snapshot();
    value["detail"] = detail;
    const std::filesystem::path path(path_);
    std::error_code ec;
    if (path.parent_path().empty() == false) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::filesystem::path temp = path.string() + ".tmp";
    {
        std::ofstream output(temp, std::ios::trunc);
        output << value.dump(2) << "\n";
    }
    std::filesystem::rename(temp, path, ec);
}

void HealthMonitor::record_reconnect() {
    ++reconnects_;
    if (state_ == HealthState::Healthy) {
        state_ = HealthState::Degraded;
    }
}

void HealthMonitor::record_stale() {
    ++stale_events_;
    state_ = HealthState::Halted;
}

}  // namespace meridian::ops
