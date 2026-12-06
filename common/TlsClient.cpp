#include "common/TlsClient.hpp"

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>

#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <random>
#include <sstream>

namespace meridian::net {
namespace {

constexpr int kTimeoutSeconds = 10;

std::string last_ssl_error(const char* context) {
    const unsigned long code = ERR_get_error();
    if (code == 0) {
        return std::string(context) + " failed";
    }
    char buffer[256] = {};
    ERR_error_string_n(code, buffer, sizeof(buffer));
    return std::string(context) + ": " + buffer;
}

bool parse_secure_url(const std::string& url,
                      const std::string& scheme,
                      const std::set<std::string>& allowed_hosts,
                      UrlParts& parts,
                      std::string& error) {
    if (url.rfind(scheme, 0) != 0) {
        error = "unsupported URL scheme";
        return false;
    }
    const std::size_t start = scheme.size();
    const std::size_t slash = url.find('/', start);
    std::string authority = slash == std::string::npos ? url.substr(start) : url.substr(start, slash - start);
    const std::size_t colon = authority.rfind(':');
    if (colon != std::string::npos && authority.find(']') == std::string::npos) {
        authority = authority.substr(0, colon);
    }
    if (allowed_hosts.count(authority) == 0) {
        error = "host is not allowlisted: " + authority;
        return false;
    }
    parts.host = authority;
    parts.path = slash == std::string::npos ? "/" : url.substr(slash);
    return true;
}

bool write_all(BIO* bio, const std::string& data, std::string& error) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const int written = BIO_write(bio, data.data() + offset,
                                      static_cast<int>(data.size() - offset));
        if (written <= 0) {
            error = last_ssl_error("write");
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

std::string read_all(BIO* bio) {
    std::string result;
    std::array<char, 8192> buffer{};
    while (true) {
        const int count = BIO_read(bio, buffer.data(), static_cast<int>(buffer.size()));
        if (count > 0) {
            result.append(buffer.data(), static_cast<std::size_t>(count));
            continue;
        }
        break;
    }
    return result;
}

bool set_socket_timeout(BIO* bio, std::string& error) {
    int fd = -1;
    if (BIO_get_fd(bio, &fd) != 1 || fd < 0) {
        error = "cannot access socket";
        return false;
    }
    timeval timeout{};
    timeout.tv_sec = kTimeoutSeconds;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0) {
        error = "cannot set socket timeout";
        return false;
    }
    return true;
}

std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> make_context(std::string& error) {
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> ctx(SSL_CTX_new(TLS_client_method()),
                                                          SSL_CTX_free);
    if (ctx == nullptr) {
        error = last_ssl_error("SSL_CTX_new");
        return ctx;
    }
    SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER, nullptr);
    SSL_CTX_set_min_proto_version(ctx.get(), TLS1_2_VERSION);
    if (SSL_CTX_set_default_verify_paths(ctx.get()) != 1) {
        error = last_ssl_error("SSL_CTX_set_default_verify_paths");
        return ctx;
    }
    return ctx;
}

HttpResponse parse_http_response(const std::string& raw) {
    HttpResponse response;
    const std::size_t split = raw.find("\r\n\r\n");
    if (split == std::string::npos) {
        return response;
    }
    std::istringstream first(raw.substr(0, split));
    std::string version;
    first >> version >> response.status;
    response.body = raw.substr(split + 4);
    return response;
}

std::string base64_encode(const std::string& input) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    for (std::size_t i = 0; i < input.size(); i += 3) {
        const unsigned int a = static_cast<unsigned char>(input[i]);
        const unsigned int b = i + 1 < input.size() ? static_cast<unsigned char>(input[i + 1]) : 0;
        const unsigned int c = i + 2 < input.size() ? static_cast<unsigned char>(input[i + 2]) : 0;
        const unsigned int value = (a << 16) | (b << 8) | c;
        result.push_back(kAlphabet[(value >> 18) & 63]);
        result.push_back(kAlphabet[(value >> 12) & 63]);
        result.push_back(i + 1 < input.size() ? kAlphabet[(value >> 6) & 63] : '=');
        result.push_back(i + 2 < input.size() ? kAlphabet[value & 63] : '=');
    }
    return result;
}

std::string random_bytes(std::size_t count) {
    std::random_device device;
    std::uniform_int_distribution<int> distribution(0, 255);
    std::string result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        result.push_back(static_cast<char>(distribution(device)));
    }
    return result;
}

}  // namespace

bool parse_https_url(const std::string& url,
                     const std::set<std::string>& allowed_hosts,
                     UrlParts& parts,
                     std::string& error) {
    return parse_secure_url(url, "https://", allowed_hosts, parts, error);
}

OpenSslHttpTransport::OpenSslHttpTransport(std::set<std::string> allowed_hosts)
    : allowed_hosts_(std::move(allowed_hosts)) {}

HttpResponse OpenSslHttpTransport::request(const std::string& method,
                                           const std::string& url,
                                           const std::map<std::string, std::string>& headers,
                                           const std::string& body,
                                           std::string& error) {
    HttpResponse response;
    UrlParts parts;
    if (parse_https_url(url, allowed_hosts_, parts, error) == false) {
        return response;
    }
    if (method != "GET" && method != "POST" && method != "DELETE") {
        error = "unsupported HTTP method";
        return response;
    }

    auto ctx = make_context(error);
    if (ctx == nullptr || error.empty() == false) {
        return response;
    }
    BIO* bio = BIO_new_ssl_connect(ctx.get());
    if (bio == nullptr) {
        error = last_ssl_error("BIO_new_ssl_connect");
        return response;
    }
    SSL* ssl = nullptr;
    BIO_get_ssl(bio, &ssl);
    if (ssl == nullptr || SSL_set_tlsext_host_name(ssl, parts.host.c_str()) != 1) {
        error = last_ssl_error("SNI");
        BIO_free_all(bio);
        return response;
    }
    const std::string address = parts.host + ":443";
    if (BIO_set_conn_hostname(bio, address.c_str()) != 1 ||
        BIO_do_connect(bio) <= 0 || BIO_do_handshake(bio) <= 0) {
        error = last_ssl_error("TLS connect");
        BIO_free_all(bio);
        return response;
    }
    if (SSL_get_verify_result(ssl) != X509_V_OK) {
        error = "certificate verification failed";
        BIO_free_all(bio);
        return response;
    }
    if (set_socket_timeout(bio, error) == false) {
        BIO_free_all(bio);
        return response;
    }

    std::string request = method + " " + parts.path + " HTTP/1.1\r\n";
    request += "Host: " + parts.host + "\r\n";
    for (const auto& [key, value] : headers) {
        request += key + ": " + value + "\r\n";
    }
    request += "Connection: close\r\n";
    request += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    request += body;

    if (write_all(bio, request, error) == false) {
        BIO_free_all(bio);
        return response;
    }
    response = parse_http_response(read_all(bio));
    BIO_free_all(bio);
    return response;
}

struct OpenSslWsTransport::Impl {
    BIO* bio{nullptr};
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> ctx{nullptr, SSL_CTX_free};
    std::string fragment;

    ~Impl() {
        if (bio != nullptr) {
            BIO_free_all(bio);
            bio = nullptr;
        }
    }
};

OpenSslWsTransport::OpenSslWsTransport(std::set<std::string> allowed_hosts)
    : allowed_hosts_(std::move(allowed_hosts)), impl_(std::make_unique<Impl>()) {}

OpenSslWsTransport::~OpenSslWsTransport() = default;

bool OpenSslWsTransport::connect(const std::string& url, std::string& error) {
    UrlParts parts;
    if (parse_secure_url(url, "wss://", allowed_hosts_, parts, error) == false) {
        return false;
    }
    impl_->ctx = make_context(error);
    if (impl_->ctx == nullptr || error.empty() == false) {
        return false;
    }
    impl_->bio = BIO_new_ssl_connect(impl_->ctx.get());
    if (impl_->bio == nullptr) {
        error = last_ssl_error("BIO_new_ssl_connect");
        return false;
    }
    SSL* ssl = nullptr;
    BIO_get_ssl(impl_->bio, &ssl);
    if (ssl == nullptr || SSL_set_tlsext_host_name(ssl, parts.host.c_str()) != 1) {
        error = last_ssl_error("SNI");
        close();
        return false;
    }
    const std::string address = parts.host + ":443";
    if (BIO_set_conn_hostname(impl_->bio, address.c_str()) != 1 ||
        BIO_do_connect(impl_->bio) <= 0 || BIO_do_handshake(impl_->bio) <= 0) {
        error = last_ssl_error("TLS connect");
        close();
        return false;
    }
    if (SSL_get_verify_result(ssl) != X509_V_OK) {
        error = "certificate verification failed";
        close();
        return false;
    }
    if (set_socket_timeout(impl_->bio, error) == false) {
        close();
        return false;
    }

    const std::string key = base64_encode(random_bytes(16));
    std::string request = "GET " + parts.path + " HTTP/1.1\r\n";
    request += "Host: " + parts.host + "\r\n";
    request += "Upgrade: websocket\r\n";
    request += "Connection: Upgrade\r\n";
    request += "Sec-WebSocket-Key: " + key + "\r\n";
    request += "Sec-WebSocket-Version: 13\r\n\r\n";
    if (write_all(impl_->bio, request, error) == false) {
        close();
        return false;
    }
    const std::string response = read_all(impl_->bio);
    if (response.find(" 101 ") == std::string::npos) {
        error = "websocket upgrade rejected";
        close();
        return false;
    }
    return true;
}

bool OpenSslWsTransport::next_message(std::string& message, std::string& error) {
    if (impl_->bio == nullptr) {
        error = "websocket is not connected";
        return false;
    }
    while (true) {
        std::array<unsigned char, 2> head{};
        int count = BIO_read(impl_->bio, head.data(), 2);
        if (count <= 0) {
            error = "websocket read failed";
            return false;
        }
        int offset = 0;
        while (count < 2) {
            const int more = BIO_read(impl_->bio, head.data() + count, 2 - count);
            if (more <= 0) {
                error = "websocket read failed";
                return false;
            }
            count += more;
        }
        const bool fin = (head[0] & 0x80) != 0;
        const int opcode = head[0] & 0x0f;
        const bool masked = (head[1] & 0x80) != 0;
        std::uint64_t length = head[1] & 0x7f;
        if (length == 126) {
            std::array<unsigned char, 2> extra{};
            offset = 0;
            while (offset < 2) {
                const int more = BIO_read(impl_->bio, extra.data() + offset, 2 - offset);
                if (more <= 0) {
                    error = "websocket length read failed";
                    return false;
                }
                offset += more;
            }
            length = (static_cast<std::uint64_t>(extra[0]) << 8) | extra[1];
        } else if (length == 127) {
            std::array<unsigned char, 8> extra{};
            offset = 0;
            while (offset < 8) {
                const int more = BIO_read(impl_->bio, extra.data() + offset, 8 - offset);
                if (more <= 0) {
                    error = "websocket length read failed";
                    return false;
                }
                offset += more;
            }
            for (unsigned char byte : extra) {
                length = (length << 8) | byte;
            }
        }
        if (length > 8 * 1024 * 1024) {
            error = "websocket frame too large";
            return false;
        }
        std::array<unsigned char, 4> mask{};
        if (masked) {
            offset = 0;
            while (offset < 4) {
                const int more = BIO_read(impl_->bio, mask.data() + offset, 4 - offset);
                if (more <= 0) {
                    error = "websocket mask read failed";
                    return false;
                }
                offset += more;
            }
        }
        std::string payload(static_cast<std::size_t>(length), '\0');
        offset = 0;
        while (offset < static_cast<int>(payload.size())) {
            const int more = BIO_read(impl_->bio, payload.data() + offset,
                                      static_cast<int>(payload.size()) - offset);
            if (more <= 0) {
                error = "websocket payload read failed";
                return false;
            }
            offset += more;
        }
        if (masked) {
            for (std::size_t i = 0; i < payload.size(); ++i) {
                payload[i] = static_cast<char>(payload[i] ^ mask[i % 4]);
            }
        }
        if (opcode == 0x9) {
            std::string frame(1, static_cast<char>(0x8a));
            frame.push_back(static_cast<char>(0x80 | payload.size()));
            const std::string mask_key = random_bytes(4);
            frame.append(mask_key);
            for (std::size_t i = 0; i < payload.size(); ++i) {
                frame.push_back(static_cast<char>(payload[i] ^ mask_key[i % 4]));
            }
            if (write_all(impl_->bio, frame, error) == false) {
                return false;
            }
            continue;
        }
        if (opcode == 0x8) {
            error = "websocket closed by peer";
            return false;
        }
        if (opcode == 0xa) {
            continue;
        }
        if (opcode != 0x1 && opcode != 0x2 && opcode != 0x0) {
            error = "unsupported websocket opcode";
            return false;
        }
        impl_->fragment += payload;
        if (fin) {
            message.swap(impl_->fragment);
            impl_->fragment.clear();
            return true;
        }
    }
}

void OpenSslWsTransport::close() {
    if (impl_ != nullptr && impl_->bio != nullptr) {
        BIO_free_all(impl_->bio);
        impl_->bio = nullptr;
    }
}

}  // namespace meridian::net
