#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <lowlatency/json.hpp>

namespace meridian {

using Json = nlohmann::json;

class AuditLog {
public:
    explicit AuditLog(std::filesystem::path path);

    std::uint64_t append(const std::string& event, const Json& payload);
    bool verify(std::string& error) const;
    std::vector<Json> entries() const;
    const std::filesystem::path& path() const { return path_; }

    void set_clock(std::int64_t timestamp_ms) { clock_ms_ = timestamp_ms; }
    bool write_failed() const { return write_failed_; }
    bool chain_error() const { return chain_error_; }
    std::string last_error() const { return last_error_; }

    static std::string hash_of(const std::string& input);

private:
    bool write_head(std::uint64_t seq, const std::string& hash);
    bool check_head();

    std::filesystem::path path_;
    std::filesystem::path head_path_;
    std::uint64_t next_seq_{1};
    std::string last_hash_{"0"};
    std::int64_t clock_ms_{0};
    bool write_failed_{false};
    bool chain_error_{false};
    std::string last_error_;
};

}  // namespace meridian
