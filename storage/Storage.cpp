#include "storage/Storage.hpp"

#include <sqlite3.h>

#include <sstream>
#include <utility>

namespace meridian {

Storage::Storage(std::filesystem::path path) : path_(std::move(path)) {}

Storage::~Storage() {
    if (db_ != nullptr) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool Storage::open(std::string& error) {
    if (db_ != nullptr) {
        return true;
    }
    if (path_.parent_path().empty() == false) {
        std::filesystem::create_directories(path_.parent_path());
    }
    const int rc = sqlite3_open(path_.string().c_str(), &db_);
    if (rc != SQLITE_OK) {
        error = db_ != nullptr ? sqlite3_errmsg(db_) : "sqlite3_open failed";
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return false;
    }
    return true;
}

bool Storage::exec(const std::string& sql, std::string& error) const {
    char* message = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &message);
    if (rc != SQLITE_OK) {
        error = message != nullptr ? message : "sqlite exec failed";
        sqlite3_free(message);
        return false;
    }
    return true;
}

bool Storage::init_schema(std::string& error) {
    static constexpr const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS orders (
  client_id TEXT PRIMARY KEY,
  symbol TEXT NOT NULL,
  side TEXT NOT NULL,
  type TEXT NOT NULL,
  price REAL NOT NULL,
  qty REAL NOT NULL,
  status TEXT NOT NULL,
  filled_qty REAL NOT NULL,
  avg_price REAL NOT NULL,
  created_ms INTEGER NOT NULL,
  updated_ms INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS fills (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  client_id TEXT NOT NULL,
  qty REAL NOT NULL,
  price REAL NOT NULL,
  ts_ms INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS events (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  ts_ms INTEGER NOT NULL,
  event TEXT NOT NULL,
  detail TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS meta (
  key TEXT PRIMARY KEY,
  value TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS compliance_records (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  kind TEXT NOT NULL,
  ts_ms INTEGER NOT NULL,
  payload TEXT NOT NULL
);
)SQL";
    return exec(kSchema, error);
}

bool Storage::health(std::string& error) {
    if (db_ == nullptr) {
        error = "database is not open";
        return false;
    }
    if (sqlite3_db_readonly(db_, nullptr) != 0) {
        error = "database is read-only";
        return false;
    }
    std::error_code ec;
    if (path_.empty() || std::filesystem::exists(path_, ec) == false || ec) {
        error = "database file is missing";
        return false;
    }
    const std::vector<Json> check = query("PRAGMA quick_check");
    if (check.empty() == false && check[0].contains("quick_check") &&
        check[0]["quick_check"].get<std::string>() != "ok") {
        error = "database integrity check failed";
        return false;
    }
    return true;
}

std::vector<std::string> Storage::client_ids() const {
    std::vector<std::string> result;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT client_id FROM orders";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return result;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        if (text != nullptr) {
            result.emplace_back(reinterpret_cast<const char*>(text));
        }
    }
    sqlite3_finalize(stmt);
    return result;
}

bool Storage::upsert_order(const std::string& client_id,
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
                           std::string& error) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO orders(client_id,symbol,side,type,price,qty,status,filled_qty,avg_price,"
        "created_ms,updated_ms) VALUES(?,?,?,?,?,?,?,?,?,?,?) "
        "ON CONFLICT(client_id) DO UPDATE SET status=excluded.status, "
        "filled_qty=excluded.filled_qty, avg_price=excluded.avg_price, "
        "updated_ms=excluded.updated_ms";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    sqlite3_bind_text(stmt, 1, client_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, symbol.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, side.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 5, price);
    sqlite3_bind_double(stmt, 6, qty);
    sqlite3_bind_text(stmt, 7, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 8, filled_qty);
    sqlite3_bind_double(stmt, 9, avg_price);
    sqlite3_bind_int64(stmt, 10, created_ms);
    sqlite3_bind_int64(stmt, 11, updated_ms);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool Storage::add_fill(const std::string& client_id,
                       double qty,
                       double price,
                       std::int64_t timestamp_ms,
                       std::string& error) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO fills(client_id,qty,price,ts_ms) VALUES(?,?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    sqlite3_bind_text(stmt, 1, client_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(stmt, 2, qty);
    sqlite3_bind_double(stmt, 3, price);
    sqlite3_bind_int64(stmt, 4, timestamp_ms);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool Storage::log_event(const std::string& event,
                        const std::string& detail,
                        std::int64_t timestamp_ms,
                        std::string& error) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO events(ts_ms,event,detail) VALUES(?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    sqlite3_bind_int64(stmt, 1, timestamp_ms);
    sqlite3_bind_text(stmt, 2, event.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, detail.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

bool Storage::add_compliance_record(const std::string& kind,
                                    const Json& payload,
                                    std::int64_t timestamp_ms,
                                    std::string& error) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "INSERT INTO compliance_records(kind,ts_ms,payload) VALUES(?,?,?)";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    const std::string encoded = payload.dump();
    sqlite3_bind_text(stmt, 1, kind.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, timestamp_ms);
    sqlite3_bind_text(stmt, 3, encoded.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

std::vector<Json> Storage::compliance_records(const std::string& kind) const {
    std::vector<Json> result;
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT kind,ts_ms,payload FROM compliance_records WHERE kind=? ORDER BY ts_ms,id";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return result;
    }
    sqlite3_bind_text(stmt, 1, kind.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* payload = sqlite3_column_text(stmt, 2);
        Json entry = Json::object();
        entry["kind"] = kind;
        entry["ts_ms"] = sqlite3_column_int64(stmt, 1);
        if (payload != nullptr) {
            entry["payload"] = Json::parse(reinterpret_cast<const char*>(payload), nullptr, false);
        }
        result.push_back(std::move(entry));
    }
    sqlite3_finalize(stmt);
    return result;
}

bool Storage::set_meta(const std::string& key, const std::string& value, std::string& error) {
    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "INSERT INTO meta(key,value) VALUES(?,?) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        error = sqlite3_errmsg(db_);
        return false;
    }
    return true;
}

std::string Storage::get_meta(const std::string& key) const {
    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT value FROM meta WHERE key=?";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return {};
    }
    sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
    std::string value;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* text = sqlite3_column_text(stmt, 0);
        if (text != nullptr) {
            value = reinterpret_cast<const char*>(text);
        }
    }
    sqlite3_finalize(stmt);
    return value;
}

std::vector<Json> Storage::query(const std::string& sql) const {
    std::vector<Json> result;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
        return result;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Json row = Json::object();
        const int columns = sqlite3_column_count(stmt);
        for (int i = 0; i < columns; ++i) {
            const std::string name = sqlite3_column_name(stmt, i);
            switch (sqlite3_column_type(stmt, i)) {
                case SQLITE_INTEGER:
                    row[name] = sqlite3_column_int64(stmt, i);
                    break;
                case SQLITE_FLOAT:
                    row[name] = sqlite3_column_double(stmt, i);
                    break;
                case SQLITE_TEXT: {
                    const unsigned char* text = sqlite3_column_text(stmt, i);
                    row[name] = text == nullptr ? "" : reinterpret_cast<const char*>(text);
                    break;
                }
                default:
                    row[name] = nullptr;
                    break;
            }
        }
        result.push_back(std::move(row));
    }
    sqlite3_finalize(stmt);
    return result;
}

std::vector<Json> Storage::orders() const {
    return query("SELECT * FROM orders ORDER BY created_ms, client_id");
}

std::vector<Json> Storage::fills() const {
    return query("SELECT * FROM fills ORDER BY ts_ms, id");
}

std::vector<Json> Storage::events() const {
    return query("SELECT * FROM events ORDER BY ts_ms, id");
}

}  // namespace meridian
