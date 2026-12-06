#include "common/paths.hpp"

#include <cstdlib>

namespace meridian::paths {

std::filesystem::path absolute_config(const std::string& path) {
    std::filesystem::path result(path);
    if (result.is_absolute()) {
        return result.lexically_normal();
    }
    return (std::filesystem::current_path() / result).lexically_normal();
}

std::filesystem::path project_root(const std::filesystem::path& config_path) {
    const std::filesystem::path absolute = absolute_config(config_path.string());
    const std::filesystem::path parent = absolute.parent_path();
    if (parent.filename() == "config") {
        return parent.parent_path().lexically_normal();
    }
    return parent.lexically_normal();
}

std::filesystem::path resolve(const std::filesystem::path& root, const std::string& path) {
    std::filesystem::path candidate(path);
    if (candidate.is_absolute()) {
        return candidate.lexically_normal();
    }
    return (root / candidate).lexically_normal();
}

std::filesystem::path find_config() {
    const char* env = std::getenv("MERIDIAN_CONFIG");
    if (env != nullptr && std::string(env).empty() == false) {
        return absolute_config(env);
    }
    std::filesystem::path dir = std::filesystem::current_path();
    for (int i = 0; i < 8; ++i) {
        const std::filesystem::path candidate = dir / "config" / "meridian.json";
        if (std::filesystem::exists(candidate)) {
            return candidate.lexically_normal();
        }
        if (dir.has_parent_path() == false || dir.parent_path() == dir) {
            break;
        }
        dir = dir.parent_path();
    }
    return absolute_config("config/meridian.json");
}

}  // namespace meridian::paths
