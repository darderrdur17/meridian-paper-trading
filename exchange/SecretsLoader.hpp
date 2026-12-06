#pragma once

#include <string>

namespace meridian {

struct ExchangeSecrets {
    std::string api_key;
    std::string api_secret;
};

class SecretsLoader {
public:
    static ExchangeSecrets load(const std::string& source, std::string& error);
};

}  // namespace meridian
