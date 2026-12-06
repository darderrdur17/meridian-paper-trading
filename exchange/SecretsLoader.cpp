#include "exchange/SecretsLoader.hpp"

#include <cstdlib>

namespace meridian {

ExchangeSecrets SecretsLoader::load(const std::string& source, std::string& error) {
    ExchangeSecrets secrets;
    if (source != "env") {
        error = "secrets_source must be env";
        return secrets;
    }
    const char* key = std::getenv("BINANCE_API_KEY");
    const char* secret = std::getenv("BINANCE_API_SECRET");
    if (key == nullptr || secret == nullptr || *key == 0 || *secret == 0) {
        error = "BINANCE_API_KEY and BINANCE_API_SECRET must be set in the environment";
        return secrets;
    }
    secrets.api_key = key;
    secrets.api_secret = secret;
    return secrets;
}

}  // namespace meridian
