#pragma once

#include <filesystem>
#include <string>

namespace meridian::paths {

std::filesystem::path absolute_config(const std::string& path);

std::filesystem::path project_root(const std::filesystem::path& config_path);

std::filesystem::path resolve(const std::filesystem::path& root, const std::string& path);

std::filesystem::path find_config();

}  // namespace meridian::paths
