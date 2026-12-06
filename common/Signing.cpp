#include "common/Signing.hpp"

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <cctype>
#include <iomanip>
#include <sstream>

namespace meridian::signing {
namespace {

bool unreserved(unsigned char c) {
    return std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.' || c == '~';
}

}  // namespace

std::string url_encode(const std::string& value) {
    std::ostringstream out;
    for (unsigned char c : value) {
        if (unreserved(c)) {
            out << static_cast<char>(c);
        } else {
            out << '%' << std::uppercase << std::hex << std::setw(2)
                << std::setfill('0') << static_cast<int>(c) << std::dec;
        }
    }
    return out.str();
}

std::string query_string(const std::map<std::string, std::string>& params) {
    std::string result;
    for (const auto& [key, value] : params) {
        if (result.empty() == false) {
            result.push_back('&');
        }
        result += url_encode(key);
        result.push_back('=');
        result += url_encode(value);
    }
    return result;
}

std::string hmac_sha256_hex(const std::string& key, const std::string& data) {
    unsigned char digest[EVP_MAX_MD_SIZE] = {};
    unsigned int length = 0;
    HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(data.data()), data.size(),
         digest, &length);
    std::ostringstream out;
    for (unsigned int i = 0; i < length; ++i) {
        out << std::hex << std::setw(2) << std::setfill('0')
            << static_cast<int>(digest[i]);
    }
    return out.str();
}

}  // namespace meridian::signing
