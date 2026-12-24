#include "http_client.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef __3DS__
#include <3ds.h>
#include <malloc.h>
#endif

#if !defined(TRANSLATE_NO_TLS)
#include "root_cas.hpp"
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mbedtls/version.h>
#include <mbedtls/x509_crt.h>
#endif

namespace tr {

namespace {

constexpr size_t kMaxResponseBytes = 256 * 1024;  // 256 KiB cap for safety on Old 3DS

#ifdef __3DS__
static u32 *g_socBuf = nullptr;
static u32 g_socBufSize = 0;
static bool g_socReserved = false;
static bool g_socUp = false;
static constexpr u32 kSocReserveSize = 0x20000;  // 128 KiB page-aligned
static inline int closeFd(int fd) { return closesocket(fd); }
static inline uint64_t nowMs() { return osGetTime(); }
#else
static bool g_socUp = true;
static inline int closeFd(int fd) { return close(fd); }
static inline uint64_t nowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec / 1000000ULL);
}
#endif

std::string toLowerCopy(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool waitSocket(int fd, short events, uint64_t deadlineMs, const std::function<bool()> &cancelCheck, std::string &err) {
    while (true) {
        if (cancelCheck && cancelCheck()) {
            err = "Cancelled";
            return false;
        }
        uint64_t cur = nowMs();
        if (cur >= deadlineMs) {
            err = "Network timeout";
            return false;
        }
        int step = static_cast<int>(deadlineMs - cur);
        if (step > 100) step = 100;

        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        int rc = poll(&pfd, 1, step);
        if (rc > 0) {
            if (pfd.revents & (POLLERR | POLLNVAL)) {
                err = "Socket error";
                return false;
            }
            return true;
        }
        if (rc < 0 && errno != EINTR) {
            err = "Poll error";
            return false;
        }
    }
}

int connectTcp(const std::string &host, int port, uint64_t deadlineMs,
               const std::function<bool()> &cancelCheck, std::string &err) {
    struct sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        struct hostent *he = gethostbyname(host.c_str());
        if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
            err = "DNS lookup failed for " + host;
            return -1;
        }
        std::memcpy(&addr.sin_addr, he->h_addr_list[0], sizeof(addr.sin_addr));
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        err = "Failed to open TCP socket";
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    int rc = connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
    if (rc < 0) {
        if (errno != EINPROGRESS && errno != EWOULDBLOCK) {
            err = "TCP connect failed";
            closeFd(fd);
            return -1;
        }
        if (!waitSocket(fd, POLLOUT, deadlineMs, cancelCheck, err)) {
            closeFd(fd);
            return -1;
        }
        int soErr = 0;
        socklen_t len = sizeof(soErr);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len) < 0 || soErr != 0) {
            err = "Connection refused or unreachable";
            closeFd(fd);
            return -1;
        }
    }
    return fd;
}

bool sendAllPlain(int fd, const uint8_t *data, size_t len, uint64_t deadlineMs,
                  const std::function<bool()> &cancelCheck, std::string &err) {
    size_t sent = 0;
    while (sent < len) {
        if (!waitSocket(fd, POLLOUT, deadlineMs, cancelCheck, err)) return false;
        ssize_t n = send(fd, reinterpret_cast<const char *>(data + sent), len - sent, 0);
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            continue;
        } else {
            err = "Socket write failed";
            return false;
        }
    }
    return true;
}

bool recvAllPlain(int fd, std::string &raw, uint64_t deadlineMs,
                  const std::function<bool()> &cancelCheck, std::string &err) {
    raw.clear();
    char buf[4096];
    while (raw.size() < kMaxResponseBytes) {
        if (!waitSocket(fd, POLLIN, deadlineMs, cancelCheck, err)) {
            if (!raw.empty() && err == "Socket error") break;
            return false;
        }
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n > 0) {
            size_t take = static_cast<size_t>(n);
            if (raw.size() + take > kMaxResponseBytes) take = kMaxResponseBytes - raw.size();
            raw.append(buf, take);
        } else if (n == 0) {
            break;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            continue;
        } else {
            if (!raw.empty()) break;
            err = "Socket read failed";
            return false;
        }
    }
    return !raw.empty();
}

#if !defined(TRANSLATE_NO_TLS)
struct TlsBioCtx {
    int fd = -1;
    uint64_t deadlineMs = 0;
    const std::function<bool()> *cancelCheck = nullptr;
    std::string *err = nullptr;
};

int tlsBioSend(void *ctxPtr, const unsigned char *buf, size_t len) {
    auto *ctx = static_cast<TlsBioCtx *>(ctxPtr);
    if (!waitSocket(ctx->fd, POLLOUT, ctx->deadlineMs, *ctx->cancelCheck, *ctx->err)) {
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    }
    ssize_t n = send(ctx->fd, reinterpret_cast<const char *>(buf), len, 0);
    if (n >= 0) return static_cast<int>(n);
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return -1;
}

int tlsBioRecv(void *ctxPtr, unsigned char *buf, size_t len) {
    auto *ctx = static_cast<TlsBioCtx *>(ctxPtr);
    if (!waitSocket(ctx->fd, POLLIN, ctx->deadlineMs, *ctx->cancelCheck, *ctx->err)) {
        return -1;
    }
    ssize_t n = recv(ctx->fd, reinterpret_cast<char *>(buf), len, 0);
    if (n >= 0) return static_cast<int>(n);
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return MBEDTLS_ERR_SSL_WANT_READ;
    return -1;
}

int hardwareEntropyPoll(void * /*data*/, unsigned char *output, size_t len, size_t *olen) {
#ifdef __3DS__
    bool filled = false;
    if (R_SUCCEEDED(psInit())) {
        if (R_SUCCEEDED(PS_GenerateRandomBytes(output, len))) {
            filled = true;
        }
        psExit();
    }
    if (!filled) {
        uint64_t seed = osGetTime() ^ (static_cast<uint64_t>(svcGetSystemTick()) << 17) ^ 0x9E3779B97F4A7C15ULL;
        for (size_t i = 0; i < len; i++) {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            output[i] = static_cast<unsigned char>(seed & 0xFF);
        }
    }
#else
    FILE *f = std::fopen("/dev/urandom", "rb");
    if (f) {
        size_t got = std::fread(output, 1, len, f);
        std::fclose(f);
        *olen = got;
        return got == len ? 0 : -1;
    }
    for (size_t i = 0; i < len; i++) output[i] = static_cast<unsigned char>((i * 73 + 19) & 0xFF);
#endif
    *olen = len;
    return 0;
}

bool executeHttps(int fd, const ParsedUrl &u, const std::string &reqHeader,
                  const uint8_t *body, size_t bodyLen, uint64_t deadlineMs,
                  bool tlsInsecure, const std::string &customCaPem,
                  const std::function<bool()> &cancelCheck,
                  std::string &rawOut, std::string &err) {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cacert;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;

    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&cacert);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&ctr_drbg);

    bool ok = false;
    int ret = 0;
    const char *pers = "3ds-instant-translate";

    mbedtls_entropy_add_source(&entropy, hardwareEntropyPoll, nullptr, 32, MBEDTLS_ENTROPY_SOURCE_STRONG);
    ret = mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
                                reinterpret_cast<const unsigned char *>(pers), std::strlen(pers));
    if (ret != 0) {
        err = "TLS RNG init failed";
        goto cleanup;
    }

    if (!tlsInsecure) {
        const unsigned char *caPtr = reinterpret_cast<const unsigned char *>(kRootCaPem);
        size_t caLen = std::strlen(kRootCaPem) + 1;
        mbedtls_x509_crt_parse(&cacert, caPtr, caLen);
        if (!customCaPem.empty()) {
            mbedtls_x509_crt_parse(&cacert,
                                   reinterpret_cast<const unsigned char *>(customCaPem.c_str()),
                                   customCaPem.size() + 1);
        }
    }

    ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                      MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        err = "TLS config failed";
        goto cleanup;
    }

    mbedtls_ssl_conf_authmode(&conf, tlsInsecure ? MBEDTLS_SSL_VERIFY_NONE : MBEDTLS_SSL_VERIFY_REQUIRED);
    if (!tlsInsecure) mbedtls_ssl_conf_ca_chain(&conf, &cacert, nullptr);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &ctr_drbg);

    ret = mbedtls_ssl_setup(&ssl, &conf);
    if (ret != 0) {
        err = "TLS setup failed";
        goto cleanup;
    }

    ret = mbedtls_ssl_set_hostname(&ssl, u.host.c_str());
    if (ret != 0) {
        err = "TLS SNI failed";
        goto cleanup;
    }

    {
        TlsBioCtx bio{fd, deadlineMs, &cancelCheck, &err};
        mbedtls_ssl_set_bio(&ssl, &bio, tlsBioSend, tlsBioRecv, nullptr);

        while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
            if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                if (cancelCheck && cancelCheck()) {
                    err = "Cancelled";
                    goto cleanup;
                }
                if (nowMs() >= deadlineMs) {
                    err = "TLS handshake timeout";
                    goto cleanup;
                }
                continue;
            }
            char codeBuf[96];
            std::snprintf(codeBuf, sizeof(codeBuf),
                          "TLS handshake failed (-0x%04X). Check clock/CA or set tls_insecure=1.",
                          static_cast<unsigned>(-ret));
            err = codeBuf;
            goto cleanup;
        }

        // Write HTTP headers
        size_t sent = 0;
        while (sent < reqHeader.size()) {
            ret = mbedtls_ssl_write(&ssl,
                                    reinterpret_cast<const unsigned char *>(reqHeader.data() + sent),
                                    reqHeader.size() - sent);
            if (ret > 0) sent += static_cast<size_t>(ret);
            else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            else {
                err = "TLS write header failed";
                goto cleanup;
            }
        }

        // Write HTTP body
        sent = 0;
        while (body && sent < bodyLen) {
            ret = mbedtls_ssl_write(&ssl, body + sent, bodyLen - sent);
            if (ret > 0) sent += static_cast<size_t>(ret);
            else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            else {
                err = "TLS write body failed";
                goto cleanup;
            }
        }

        // Read HTTP response until EOF
        rawOut.clear();
        unsigned char buf[4096];
        while (rawOut.size() < kMaxResponseBytes) {
            ret = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (ret > 0) {
                size_t take = static_cast<size_t>(ret);
                if (rawOut.size() + take > kMaxResponseBytes) take = kMaxResponseBytes - rawOut.size();
                rawOut.append(reinterpret_cast<const char *>(buf), take);
            } else if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
                break;
            } else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
                continue;
            } else {
                if (!rawOut.empty()) break;
                err = "TLS read failed";
                goto cleanup;
            }
        }

        mbedtls_ssl_close_notify(&ssl);
        ok = !rawOut.empty();
    }

cleanup:
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&cacert);
    mbedtls_ctr_drbg_free(&ctr_drbg);
    mbedtls_entropy_free(&entropy);
    return ok;
}
#endif

}  // namespace

ParsedUrl parseUrl(const std::string &url) {
    ParsedUrl out;
    size_t pos = 0;
    if (url.rfind("https://", 0) == 0) {
        out.isHttps = true;
        out.port = 443;
        pos = 8;
    } else if (url.rfind("http://", 0) == 0) {
        out.isHttps = false;
        out.port = 80;
        pos = 7;
    } else {
        return out;
    }

    size_t slash = url.find('/', pos);
    std::string hostPort = (slash == std::string::npos) ? url.substr(pos) : url.substr(pos, slash - pos);
    out.path = (slash == std::string::npos) ? "/" : url.substr(slash);

    size_t colon = hostPort.rfind(':');
    if (colon != std::string::npos) {
        out.host = hostPort.substr(0, colon);
        int parsedPort = std::atoi(hostPort.c_str() + colon + 1);
        if (parsedPort <= 0 || parsedPort > 65535) return ParsedUrl{};
        out.port = parsedPort;
    } else {
        out.host = hostPort;
    }

    out.valid = !out.host.empty();
    return out;
}

bool decodeChunkedBody(const std::string &raw, std::string &decoded) {
    decoded.clear();
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t lineEnd = raw.find("\r\n", pos);
        if (lineEnd == std::string::npos) return false;
        std::string sizeStr = raw.substr(pos, lineEnd - pos);
        size_t semi = sizeStr.find(';');
        if (semi != std::string::npos) sizeStr = sizeStr.substr(0, semi);
        char *endPtr = nullptr;
        unsigned long chunkLen = std::strtoul(sizeStr.c_str(), &endPtr, 16);
        if (endPtr == sizeStr.c_str()) return false;
        pos = lineEnd + 2;
        if (chunkLen == 0) return true;
        if (pos + chunkLen > raw.size()) return false;
        decoded.append(raw, pos, chunkLen);
        pos += chunkLen;
        if (pos + 2 <= raw.size() && raw[pos] == '\r' && raw[pos + 1] == '\n') {
            pos += 2;
        } else {
            return false;
        }
    }
    return true;
}

bool parseRawHttpResponse(const std::string &raw, HttpResponse &out) {
    out = HttpResponse{};
    size_t sep = raw.find("\r\n\r\n");
    size_t sepLen = 4;
    if (sep == std::string::npos) {
        sep = raw.find("\n\n");
        sepLen = 2;
    }
    if (sep == std::string::npos) {
        out.error = "Incomplete HTTP response";
        return false;
    }

    std::string headerBlock = raw.substr(0, sep);
    std::string bodyRaw = raw.substr(sep + sepLen);

    size_t firstEol = headerBlock.find('\n');
    std::string statusLine = (firstEol == std::string::npos) ? headerBlock : headerBlock.substr(0, firstEol);
    size_t sp = statusLine.find(' ');
    if (sp == std::string::npos) {
        out.error = "Malformed HTTP status line";
        return false;
    }
    out.statusCode = std::atoi(statusLine.c_str() + sp + 1);

    bool isChunked = false;
    size_t hpos = (firstEol == std::string::npos) ? headerBlock.size() : firstEol + 1;
    while (hpos < headerBlock.size()) {
        size_t nl = headerBlock.find('\n', hpos);
        std::string line = (nl == std::string::npos) ? headerBlock.substr(hpos) : headerBlock.substr(hpos, nl - hpos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = toLowerCopy(line.substr(0, colon));
            std::string val = line.substr(colon + 1);
            size_t s = 0;
            while (s < val.size() && (val[s] == ' ' || val[s] == '\t')) s++;
            val = val.substr(s);
            if (name == "transfer-encoding" && toLowerCopy(val).find("chunked") != std::string::npos) {
                isChunked = true;
            } else if (name == "location") {
                out.location = val;
            }
        }
        if (nl == std::string::npos) break;
        hpos = nl + 1;
    }

    if (isChunked) {
        if (!decodeChunkedBody(bodyRaw, out.body)) {
            out.body = bodyRaw;
        }
    } else {
        out.body = std::move(bodyRaw);
    }

    out.ok = (out.statusCode >= 200 && out.statusCode < 300);
    return true;
}

bool netReserveBuffer() {
#ifdef __3DS__
    if (g_socReserved) return true;
    g_socBuf = static_cast<u32 *>(memalign(0x1000, kSocReserveSize));
    if (!g_socBuf) return false;
    g_socBufSize = kSocReserveSize;
    g_socReserved = true;
    return true;
#else
    return true;
#endif
}

bool netEnsureStarted(std::string &error) {
#ifdef __3DS__
    if (g_socUp) return true;
    if (!g_socBuf) {
        static const u32 kSizes[] = {0x40000, 0x20000};
        for (u32 sz : kSizes) {
            g_socBuf = static_cast<u32 *>(memalign(0x1000, sz));
            if (g_socBuf) {
                g_socBufSize = sz;
                break;
            }
        }
    }
    if (!g_socBuf) {
        error = "Out of plugin memory for Wi-Fi sockets.";
        return false;
    }
    Result r = socInit(g_socBuf, g_socBufSize);
    if (R_FAILED(r)) {
        char buf[180];
        if (static_cast<u32>(r) == 0xE0A01BF5u) {
            std::snprintf(buf, sizeof(buf),
                          "Wi-Fi requires Luma3DS v13.2+ (socInit %08lX). Update Luma3DS boot.firm.",
                          static_cast<unsigned long>(r));
        } else {
            std::snprintf(buf, sizeof(buf), "Wi-Fi unavailable in this game (socInit %08lX).",
                          static_cast<unsigned long>(r));
        }
        error = buf;
        return false;
    }
    g_socUp = true;
#else
    (void)error;
#endif
    return true;
}

void netShutdown() {
#ifdef __3DS__
    if (g_socUp) {
        socExit();
        g_socUp = false;
    }
#endif
}

bool netIsStarted() { return g_socUp; }

HttpResponse httpExecute(const HttpRequest &req) {
    HttpResponse out;
    std::string netErr;
    if (!netEnsureStarted(netErr)) {
        out.error = netErr;
        return out;
    }

    std::string currentUrl = req.url;
    const uint64_t deadlineMs = nowMs() + req.timeoutMs;

    for (int hop = 0; hop < 4; hop++) {
        ParsedUrl u = parseUrl(currentUrl);
        if (!u.valid) {
            out.error = "Invalid URL: " + currentUrl;
            return out;
        }

#if defined(TRANSLATE_NO_TLS)
        if (u.isHttps) {
            out.error = "This build has TLS disabled; use http:// relay URL or rebuild with 3ds-mbedtls.";
            return out;
        }
#endif

        std::string connErr;
        int fd = connectTcp(u.host, u.port, deadlineMs, req.cancelCheck, connErr);
        if (fd < 0) {
            out.error = connErr;
            return out;
        }

        // Build HTTP/1.1 request headers
        std::string hdr;
        hdr.reserve(512);
        hdr += req.method + " " + u.path + " HTTP/1.1\r\n";
        bool defaultPort = (!u.isHttps && u.port == 80) || (u.isHttps && u.port == 443);
        hdr += "Host: " + u.host + (defaultPort ? "" : ":" + std::to_string(u.port)) + "\r\n";
        hdr += "User-Agent: 3DS-Instant-Translate/1.0\r\n";
        hdr += "Connection: close\r\n";
        for (const auto &kv : req.headers) {
            hdr += kv.first + ": " + kv.second + "\r\n";
        }
        if (req.body && req.bodyLen > 0) {
            hdr += "Content-Length: " + std::to_string(req.bodyLen) + "\r\n";
        }
        hdr += "\r\n";

        std::string raw;
        bool ioOk = false;
        std::string ioErr;

        if (u.isHttps) {
#if !defined(TRANSLATE_NO_TLS)
            ioOk = executeHttps(fd, u, hdr, req.body, req.bodyLen, deadlineMs,
                                req.tlsInsecure, req.customCaPem, req.cancelCheck, raw, ioErr);
#endif
        } else {
            ioOk = sendAllPlain(fd, reinterpret_cast<const uint8_t *>(hdr.data()), hdr.size(),
                                deadlineMs, req.cancelCheck, ioErr);
            if (ioOk && req.body && req.bodyLen > 0) {
                ioOk = sendAllPlain(fd, req.body, req.bodyLen, deadlineMs, req.cancelCheck, ioErr);
            }
            if (ioOk) {
                ioOk = recvAllPlain(fd, raw, deadlineMs, req.cancelCheck, ioErr);
            }
        }

        closeFd(fd);

        if (!ioOk) {
            out.error = ioErr.empty() ? "Network request failed" : ioErr;
            return out;
        }

        if (!parseRawHttpResponse(raw, out)) {
            return out;
        }

        if ((out.statusCode == 301 || out.statusCode == 302 || out.statusCode == 307 || out.statusCode == 308) &&
            !out.location.empty() && hop < 3) {
            if (out.location.rfind("http://", 0) == 0 || out.location.rfind("https://", 0) == 0) {
                currentUrl = out.location;
            } else if (out.location[0] == '/') {
                currentUrl = (u.isHttps ? "https://" : "http://") + u.host +
                             (defaultPort ? "" : ":" + std::to_string(u.port)) + out.location;
            }
            continue;
        }

        if (!out.ok && out.error.empty()) {
            out.error = "HTTP " + std::to_string(out.statusCode);
        }
        return out;
    }

    out.error = "Too many HTTP redirects";
    return out;
}

}  // namespace tr
