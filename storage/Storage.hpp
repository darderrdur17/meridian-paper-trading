#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <lowlatency/json.hpp>

struct sqlite3;

namespace meridian {

using Json = nlohmann::json;

class Storage {
public:
    explicit Storage(std::filesystem::path path);
    ~Storage();

    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;

    bool open(std::string& error);
    bool init_schema(std::string& error);
    bool health(std::string& error);
    std::vector<std::string> client_ids() const;

    bool upsert_order(const std::string& client_id,
                      const std::string& symbol,
                      const std::string& side,
                      const std::string& type,
                      double price,
                      double qty,
                      const std::string& status,
                      double filled_qty,
                      double avg_price,
                      std::int64_t created_ms,
                      std::int64_t updated_ms,
                      std::string& error);

    bool add_fill(const std::string& client_id,
                  double qty,
                  double price,
                  std::int64_t timestamp_ms,
                  std::string& error);

    bool log_event(const std::string& event,
                   const std::string& detail,
                   std::int64_t timestamp_ms,
                   std::string& error);
    bool add_compliance_record(const std::string& kind,
                               const Json& payload,
                               std::int64_t timestamp_ms,
                               std::string& error);
    std::vector<Json> compliance_records(const std::string& kind) const;

    bool set_meta(const std::string& key, const std::string& value, std::string& error);
    std::string get_meta(const std::string& key) const;

    std::vector<Json> orders() const;
    std::vector<Json> fills() const;
    std::vector<Json> events() const;

private:
    bool exec(const std::string& sql, std::string& error) const;
    std::vector<Json> query(const std::string& sql) const;

    std::filesystem::path path_;
    sqlite3* db_{nullptr};
};

}  // namespace meridian
