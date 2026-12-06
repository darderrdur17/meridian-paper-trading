#include "ops/Logger.hpp"

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <filesystem>
#include <memory>
#include <mutex>

namespace meridian::ops {
namespace {

std::shared_ptr<spdlog::logger> logger;
std::mutex logger_mutex;

}  // namespace

bool Logger::init(const std::string& path, std::string& error) {
    std::lock_guard<std::mutex> lock(logger_mutex);
    if (logger != nullptr) {
        return true;
    }
    try {
        const std::filesystem::path log_path(path);
        if (log_path.parent_path().empty() == false) {
            std::filesystem::create_directories(log_path.parent_path());
        }
        logger = spdlog::basic_logger_mt("meridian_ops", path);
        logger->set_pattern("%v");
        logger->flush_on(spdlog::level::warn);
    } catch (const std::exception& ex) {
        error = std::string("cannot initialise logger: ") + ex.what();
        return false;
    }
    return true;
}

void Logger::log(const std::string& level,
                 const std::string& event,
                 const Json& fields) {
    Json record = Json::object();
    record["event"] = event;
    record["fields"] = fields;
    const std::string message = record.dump();
    std::lock_guard<std::mutex> lock(logger_mutex);
    if (logger == nullptr) {
        if (level == "error") {
            spdlog::error(message);
        } else if (level == "warn") {
            spdlog::warn(message);
        } else {
            spdlog::info(message);
        }
        return;
    }
    if (level == "error") {
        logger->error(message);
    } else if (level == "warn") {
        logger->warn(message);
    } else {
        logger->info(message);
    }
}

}  // namespace meridian::ops
