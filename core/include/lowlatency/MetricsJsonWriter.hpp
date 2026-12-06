#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include <lowlatency/ReplayRunner.hpp>

namespace lowlatency {

class MetricsJsonWriter {
public:
    MetricsJsonWriter(std::string metrics_path, std::string snapshots_path)
        : metrics_path_(std::move(metrics_path)), snapshots_path_(std::move(snapshots_path)) {}

    void write(const ReplayResult& result, const ReplayConfig& cfg) const;

private:
    static void append_escaped(std::string& out, std::string_view value);
    std::string metrics_path_;
    std::string snapshots_path_;
};

}  // namespace lowlatency
