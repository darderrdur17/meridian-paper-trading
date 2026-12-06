#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace meridian::net {

struct HttpResponse {
    int status{0};
    std::string body;
};

class HttpTransport {
public:
    virtual ~HttpTransport() = default;
    virtual HttpResponse request(const std::string& method,
                                 const std::string& url,
                                 const std::map<std::string, std::string>& headers,
                                 const std::string& body,
                                 std::string& error) = 0;
};

class OpenSslHttpTransport final : public HttpTransport {
public:
    explicit OpenSslHttpTransport(std::set<std::string> allowed_hosts);

    HttpResponse request(const std::string& method,
                         const std::string& url,
                         const std::map<std::string, std::string>& headers,
                         const std::string& body,
                         std::string& error) override;

private:
    std::set<std::string> allowed_hosts_;
};

class WsTransport {
public:
    virtual ~WsTransport() = default;
    virtual bool connect(const std::string& url, std::string& error) = 0;
    virtual bool next_message(std::string& message, std::string& error) = 0;
    virtual void close() = 0;
};

class OpenSslWsTransport final : public WsTransport {
public:
    explicit OpenSslWsTransport(std::set<std::string> allowed_hosts);
    ~OpenSslWsTransport() override;

    bool connect(const std::string& url, std::string& error) override;
    bool next_message(std::string& message, std::string& error) override;
    void close() override;

private:
    struct Impl;
    std::set<std::string> allowed_hosts_;
    std::unique_ptr<Impl> impl_;
};

struct UrlParts {
    std::string host;
    std::string path;
};

bool parse_https_url(const std::string& url,
                     const std::set<std::string>& allowed_hosts,
                     UrlParts& parts,
                     std::string& error);

}  // namespace meridian::net
