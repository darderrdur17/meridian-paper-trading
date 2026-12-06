#pragma once

#include <map>
#include <string>

namespace meridian::signing {

std::string url_encode(const std::string& value);
std::string query_string(const std::map<std::string, std::string>& params);
std::string hmac_sha256_hex(const std::string& key, const std::string& data);

}  // namespace meridian::signing
