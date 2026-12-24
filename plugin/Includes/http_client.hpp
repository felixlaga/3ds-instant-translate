#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace tr {

struct ParsedUrl {
    bool valid = false;
    bool isHttps = false;
    std::string host;
    int port = 80;
    std::string path = "/";
};

struct HttpRequest {
    std::string method = "POST";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    const uint8_t *body = nullptr;
    size_t bodyLen = 0;
    uint32_t timeoutMs = 15000;
    bool tlsInsecure = false;
    std::string customCaPem;
    std::function<bool()> cancelCheck;  // Return true to abort (e.g., B pressed or lid closed)
};

struct HttpResponse {
    bool ok = false;
    int statusCode = 0;
    std::string location;
    std::string body;
    std::string error;
};

ParsedUrl parseUrl(const std::string &url);

// Decode HTTP/1.1 Transfer-Encoding: chunked body.
bool decodeChunkedBody(const std::string &raw, std::string &decoded);

// Parse raw HTTP response header + body (handles Content-Length & chunked).
bool parseRawHttpResponse(const std::string &raw, HttpResponse &out);

// 3DS networking lifecycle (reserves page-aligned 128 KB soc:u buffer early).
bool netReserveBuffer();
bool netEnsureStarted(std::string &error);
void netShutdown();
bool netIsStarted();

// Execute an HTTP or HTTPS (mbedTLS TLS 1.2) request with redirect support (max 3 hops).
HttpResponse httpExecute(const HttpRequest &req);

}  // namespace tr
