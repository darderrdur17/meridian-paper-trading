#include "audit/AuditLog.hpp"

#include <chrono>
#include <fstream>
#include <sstream>
#include <utility>

namespace meridian {
namespace {

std::int64_t system_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string canonical(const Json& value) {
    return value.dump(2, ' ', false, Json::error_handler_t::replace);
}

bool atomic_write(const std::filesystem::path& path, const std::string& content) {
    const std::filesystem::path temp = path.string() + ".tmp";
    {
        std::ofstream output(temp, std::ios::trunc);
        output << content;
        output.flush();
        if (output.good() == false) {
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    return ec.value() == 0;
}

}  // namespace

AuditLog::AuditLog(std::filesystem::path path) : path_(std::move(path)) {
    if (path_.empty()) {
        return;
    }
    head_path_ = path_.string() + ".head";
    if (path_.parent_path().empty() == false) {
        std::filesystem::create_directories(path_.parent_path());
    }
    std::ifstream input(path_);
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        Json entry = Json::parse(line, nullptr, false);
        if (entry.is_discarded()) {
            chain_error_ = true;
            last_error_ = "audit log contains invalid JSON";
            continue;
        }
        next_seq_ = entry.value("seq", 0) + 1;
        last_hash_ = entry.value("hash", std::string{"0"});
    }
    check_head();
}

bool AuditLog::check_head() {
    if (head_path_.empty() || std::filesystem::exists(head_path_) == false) {
        if (next_seq_ > 1) {
            chain_error_ = true;
            last_error_ = "audit head manifest missing";
        }
        return !chain_error_;
    }
    std::ifstream input(head_path_);
    Json head;
    try {
        input >> head;
    } catch (const std::exception&) {
        chain_error_ = true;
        last_error_ = "audit head manifest invalid";
        return false;
    }
    if (head.value("seq", 0ULL) + 1 != next_seq_ ||
        head.value("hash", std::string{}) != last_hash_) {
        chain_error_ = true;
        last_error_ = "audit trailing entries removed or head mismatch";
        return false;
    }
    return true;
}

bool AuditLog::write_head(std::uint64_t seq, const std::string& hash) {
    if (head_path_.empty()) {
        return true;
    }
    Json head;
    head["seq"] = seq;
    head["hash"] = hash;
    return atomic_write(head_path_, head.dump());
}

std::string AuditLog::hash_of(const std::string& input) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (unsigned char c : input) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    std::ostringstream out;
    out << std::hex << hash;
    return out.str();
}

std::uint64_t AuditLog::append(const std::string& event, const Json& payload) {
    const std::uint64_t seq = next_seq_++;
    Json entry;
    entry["seq"] = seq;
    entry["ts_ms"] = clock_ms_ > 0 ? clock_ms_ : system_ms();
    entry["event"] = event;
    entry["payload"] = payload;
    entry["prev_hash"] = last_hash_;
    entry["hash"] = hash_of(last_hash_ + canonical(entry));

    if (path_.empty() == false) {
        std::ofstream output(path_, std::ios::app);
        output << entry.dump() << "\n";
        output.flush();
        if (output.good() == false) {
            write_failed_ = true;
            last_error_ = "failed to append audit entry";
        }
        if (write_head(seq, entry["hash"].get<std::string>()) == false) {
            write_failed_ = true;
            last_error_ = "failed to update audit head manifest";
        }
    }
    last_hash_ = entry["hash"].get<std::string>();
    return seq;
}

bool AuditLog::verify(std::string& error) const {
    if (write_failed_) {
        error = last_error_;
        return false;
    }
    if (chain_error_) {
        error = last_error_;
        return false;
    }
    std::ifstream input(path_);
    std::string line;
    std::string previous{"0"};
    std::uint64_t expected_seq = 1;
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        Json entry = Json::parse(line, nullptr, false);
        if (entry.is_discarded()) {
            error = "audit log contains invalid JSON";
            return false;
        }
        if (entry.value("seq", 0ULL) != expected_seq) {
            error = "audit sequence mismatch";
            return false;
        }
        if (entry.value("prev_hash", std::string{}) != previous) {
            error = "audit hash chain mismatch";
            return false;
        }
        Json without_hash = entry;
        without_hash.erase("hash");
        const std::string computed = hash_of(previous + canonical(without_hash));
        if (entry.value("hash", std::string{}) != computed) {
            error = "audit hash mismatch";
            return false;
        }
        previous = computed;
        ++expected_seq;
    }
    return true;
}

std::vector<Json> AuditLog::entries() const {
    std::vector<Json> result;
    std::ifstream input(path_);
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        Json entry = Json::parse(line, nullptr, false);
        if (entry.is_discarded() == false) {
            result.push_back(std::move(entry));
        }
    }
    return result;
}

}  // namespace meridian
