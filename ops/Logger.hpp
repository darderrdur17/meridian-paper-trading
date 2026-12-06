#pragma once

#include <lowlatency/json.hpp>
#include <string>

namespace meridian {
using Json = nlohmann::json;

namespace ops {

class Logger {
public:
    static bool init(const std::string& path, std::string& error);
    static void log(const std::string& level,
                    const std::string& event,
                    const Json& fields = Json::object());
};

}  // namespace ops
}  // namespace meridian
