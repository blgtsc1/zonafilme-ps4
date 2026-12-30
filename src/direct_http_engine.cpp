#include "direct_http_engine.hpp"
#include "ps4_clock.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/ssl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sstream>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <zlib.h>

namespace zonafilme {

namespace {

constexpr int kMaxRedirects = 8;
constexpr size_t kIoBufBytes = 64 * 1024;
constexpr size_t kMaxHeaderBytes = 64 * 1024;
constexpr double kDnsTtlSec = 600.0;
constexpr size_t kMaxDnsEntries = 256;
constexpr const char* kDefaultUa =
    "Mozilla/5.0 (PlayStation 4 11.00) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";

#if defined(__PS4__) || defined(__ORBIS__)
// FreeBSD 9 / PS4 Orbis MSG_NOSIGNAL is 0x20000 (musl header defines Linux 0x4000)
constexpr int kMsgNoSignal = 0x20000;
#elif defined(MSG_NOSIGNAL)
constexpr int kMsgNoSignal = MSG_NOSIGNAL;
#else
constexpr int kMsgNoSignal = 0;
#endif

// mbedTLS error codes for transport callbacks (avoiding extra net_sockets.h dep)
constexpr int kBioErrRecvFailed = -0x004C;
constexpr int kBioErrSendFailed = -0x004E;

std::atomic<uint64_t> gImageGen{1};
std::atomic<uint64_t> gStreamGen{1};

std::mutex gRngMutex;
bool gRngReady = false;
mbedtls_entropy_context gEntropy;
mbedtls_ctr_drbg_context gCtrDrbg;

struct DnsCacheEntry {
    uint32_t ipv4NetOrder = 0;
    double expiresAtSec = 0.0;
};

std::mutex gDnsMutex;
std::unordered_map<std::string, DnsCacheEntry> gDnsCache;

uint64_t readGroupGen(DirectAbortGroup group) {
    if (group == DirectAbortGroup::Image) return gImageGen.load(std::memory_order_relaxed);
    if (group == DirectAbortGroup::Stream) return gStreamGen.load(std::memory_order_relaxed);
    return 0;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

int fallbackEntropyCb(void* /*data*/, unsigned char* output, size_t len, size_t* olen) {
    uint64_t state = monotonicNowUs() ^ reinterpret_cast<uintptr_t>(output) ^ 0x9E3779B97F4A7C15ULL;
    for (size_t i = 0; i < len; ++i) {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        output[i] = static_cast<unsigned char>((state * 0x2545F4914F6CDD1DULL) >> 56);
    }
    *olen = len;
    return 0;
}

void ensureRngInit() {
    std::lock_guard<std::mutex> lock(gRngMutex);
    if (gRngReady) return;
    mbedtls_entropy_init(&gEntropy);
    mbedtls_ctr_drbg_init(&gCtrDrbg);
    const unsigned char pers[] = "zonafilme-ps4-direct-http";
    int rc = mbedtls_ctr_drbg_seed(&gCtrDrbg, mbedtls_entropy_func, &gEntropy, pers, sizeof(pers) - 1);
    if (rc != 0) {
        mbedtls_ctr_drbg_free(&gCtrDrbg);
        mbedtls_ctr_drbg_init(&gCtrDrbg);
        (void)mbedtls_entropy_add_source(&gEntropy, fallbackEntropyCb, nullptr, 16, MBEDTLS_ENTROPY_SOURCE_STRONG);
        (void)mbedtls_ctr_drbg_seed(&gCtrDrbg, mbedtls_entropy_func, &gEntropy, pers, sizeof(pers) - 1);
    }
    (void)mbedtls_ssl_list_ciphersuites();
    gRngReady = true;
}

int sharedRngCb(void* /*ctx*/, unsigned char* buf, size_t len) {
    std::lock_guard<std::mutex> lock(gRngMutex);
    if (!gRngReady) return -1;
    return mbedtls_ctr_drbg_random(&gCtrDrbg, buf, len);
}

struct ParsedUrl {
    bool ok = false;
    bool isHttps = false;
    std::string host;
    uint16_t port = 80;
    std::string pathAndQuery;
};

ParsedUrl parseHttpUrl(const std::string& url) {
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

    size_t frag = url.find('#', pos);
    std::string clean = (frag != std::string::npos) ? url.substr(0, frag) : url;

    size_t pathStart = clean.find_first_of("/?", pos);
    std::string authority = (pathStart != std::string::npos) ? clean.substr(pos, pathStart - pos) : clean.substr(pos);
    if (pathStart != std::string::npos) {
        if (clean[pathStart] == '?') {
            out.pathAndQuery = "/" + clean.substr(pathStart);
        } else {
            out.pathAndQuery = clean.substr(pathStart);
        }
    } else {
        out.pathAndQuery = "/";
    }

    if (authority.empty()) return out;
    // Strip optional userinfo@
    size_t atPos = authority.rfind('@');
    if (atPos != std::string::npos) authority = authority.substr(atPos + 1);

    size_t colon = authority.rfind(':');
    if (colon != std::string::npos && colon + 1 < authority.size()) {
        int p = std::atoi(authority.c_str() + colon + 1);
        if (p <= 0 || p > 65535) return out;
        out.port = static_cast<uint16_t>(p);
        out.host = authority.substr(0, colon);
    } else {
        out.host = authority;
    }

    if (out.host.empty()) return out;
    out.ok = true;
    return out;
}

std::string resolveRedirectUrl(const std::string& baseUrl, const std::string& rawLoc) {
    std::string loc = trimAscii(rawLoc);
    if (loc.empty()) return loc;
    if (loc.rfind("http://", 0) == 0 || loc.rfind("https://", 0) == 0) {
        return loc;
    }
    size_t schemeEnd = baseUrl.find("://");
    if (schemeEnd == std::string::npos) return loc;
    std::string scheme = baseUrl.substr(0, schemeEnd);
    size_t hostStart = schemeEnd + 3;
    size_t pathStart = baseUrl.find('/', hostStart);
    std::string origin = (pathStart != std::string::npos) ? baseUrl.substr(0, pathStart) : baseUrl;

    if (loc.rfind("//", 0) == 0) return scheme + ":" + loc;
    if (loc[0] == '/') return origin + loc;

    std::string cleanBase = baseUrl;
    size_t q = cleanBase.find_first_of("?#");
    if (q != std::string::npos) cleanBase.resize(q);
    size_t lastSlash = cleanBase.find_last_of('/');
    if (lastSlash == std::string::npos || lastSlash < hostStart) {
        return origin + "/" + loc;
    }
    return cleanBase.substr(0, lastSlash + 1) + loc;
}

bool resolveIpv4Cached(const std::string& host, uint32_t& outNetOrder) {
    struct in_addr directAddr{};
    if (::inet_pton(AF_INET, host.c_str(), &directAddr) == 1) {
        outNetOrder = directAddr.s_addr;
        return true;
    }

    const std::string key = toLowerAscii(host);
    const double nowSec = monotonicNowSec();
    {
        std::lock_guard<std::mutex> lock(gDnsMutex);
        auto it = gDnsCache.find(key);
        if (it != gDnsCache.end() && nowSec < it->second.expiresAtSec) {
            outNetOrder = it->second.ipv4NetOrder;
            return true;
        }
    }

    struct addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    int gai = ::getaddrinfo(host.c_str(), nullptr, &hints, &res);
    if (gai != 0 || !res) {
        if (res) ::freeaddrinfo(res);
        return false;
    }

    uint32_t ip = reinterpret_cast<struct sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
    ::freeaddrinfo(res);

    {
        std::lock_guard<std::mutex> lock(gDnsMutex);
        if (gDnsCache.size() >= kMaxDnsEntries) {
            gDnsCache.clear();
        }
        gDnsCache[key] = DnsCacheEntry{ip, nowSec + kDnsTtlSec};
    }
    outNetOrder = ip;
    return true;
}

struct IoCtx {
    int fd = -1;
    DirectAbortGroup group = DirectAbortGroup::None;
    uint64_t expectedGen = 0;
    const std::atomic<bool>* cancelFlag = nullptr;
    double deadlineSec = 0.0;
    bool aborted = false;
    bool timedOut = false;

    bool checkAbortOrTimeout() {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            aborted = true;
            return true;
        }
        if (group != DirectAbortGroup::None && readGroupGen(group) != expectedGen) {
            aborted = true;
            return true;
        }
        if (deadlineSec > 0.0 && monotonicNowSec() > deadlineSec) {
            timedOut = true;
            return true;
        }
        return false;
    }

    int waitEvents(short events) {
        while (true) {
            if (checkAbortOrTimeout()) return -1;
            struct pollfd pfd{};
            pfd.fd = fd;
            pfd.events = events;
            int pr = ::poll(&pfd, 1, 100);
            if (pr > 0) {
                if (pfd.revents & (POLLNVAL | POLLERR)) return -2;
                return 1;
            }
            if (pr == 0) {
                continue;
            }
            if (errno == EINTR) continue;
            return -2;
        }
    }
};

int rawSendSlice(IoCtx& io, const unsigned char* buf, size_t len) {
    while (true) {
        if (io.checkAbortOrTimeout()) return kBioErrSendFailed;
        ssize_t n = ::send(io.fd, buf, len, kMsgNoSignal);
        if (n > 0) return static_cast<int>(n);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            int w = io.waitEvents(POLLOUT);
            if (w > 0) continue;
            return kBioErrSendFailed;
        }
        return kBioErrSendFailed;
    }
}

int rawRecvSlice(IoCtx& io, unsigned char* buf, size_t len) {
    while (true) {
        if (io.checkAbortOrTimeout()) return kBioErrRecvFailed;
        ssize_t n = ::recv(io.fd, buf, len, 0);
        if (n >= 0) return static_cast<int>(n);
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            int w = io.waitEvents(POLLIN);
            if (w > 0) continue;
            return kBioErrRecvFailed;
        }
        return kBioErrRecvFailed;
    }
}

int tlsBioSend(void* ctx, const unsigned char* buf, size_t len) {
    return rawSendSlice(*static_cast<IoCtx*>(ctx), buf, len);
}

int tlsBioRecv(void* ctx, unsigned char* buf, size_t len) {
    return rawRecvSlice(*static_cast<IoCtx*>(ctx), buf, len);
}

bool sendAllBytes(IoCtx& io, bool isHttps, mbedtls_ssl_context* ssl, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        if (io.checkAbortOrTimeout()) return false;
        int n = isHttps
            ? mbedtls_ssl_write(ssl, reinterpret_cast<const unsigned char*>(data + sent), len - sent)
            : rawSendSlice(io, reinterpret_cast<const unsigned char*>(data + sent), len - sent);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        return false;
    }
    return true;
}

int recvSomeBytes(IoCtx& io, bool isHttps, mbedtls_ssl_context* ssl, char* buf, size_t maxLen) {
    while (true) {
        if (io.checkAbortOrTimeout()) return -1;
        int n = isHttps
            ? mbedtls_ssl_read(ssl, reinterpret_cast<unsigned char*>(buf), maxLen)
            : rawRecvSlice(io, reinterpret_cast<unsigned char*>(buf), maxLen);
        if (n > 0) return n;
        if (n == 0 || n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        return -1;
    }
}

std::string formatTlsErr(int rc) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "tls_-%04x", static_cast<unsigned int>(-rc));
    return std::string(buf);
}

int connectNonBlocking(uint32_t ipv4NetOrder, uint16_t port, IoCtx& io, std::string& outErr) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        outErr = "sock_e" + std::to_string(errno);
        return -1;
    }

    int one = 1;
    // CRITICAL PS4 ABI FIX: Never set TCP_KEEPIDLE (Linux 4 == FreeBSD TCP_NOPUSH)!
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    int rcvBuf = 256 * 1024;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof(rcvBuf));

    int fl = ::fcntl(fd, F_GETFL, 0);
    if (fl >= 0) {
        ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = ipv4NetOrder;

    io.fd = fd;
    int cr = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    if (cr == 0) {
        return fd;
    }
    if (errno != EINPROGRESS) {
        outErr = "conn_e" + std::to_string(errno);
        ::close(fd);
        io.fd = -1;
        return -1;
    }

    int w = io.waitEvents(POLLOUT);
    if (w <= 0) {
        outErr = io.aborted ? "aborted" : (io.timedOut ? "conn_to" : "conn_poll");
        ::close(fd);
        io.fd = -1;
        return -1;
    }

    int soErr = 0;
    socklen_t soLen = sizeof(soErr);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &soLen) != 0 || soErr != 0) {
        outErr = "conn_e" + std::to_string(soErr ? soErr : errno);
        ::close(fd);
        io.fd = -1;
        return -1;
    }
    return fd;
}

bool decompressBody(const std::string& input, const std::string& encodingLower, size_t maxBytes, std::string& output) {
    int wbits = 0;
    if (encodingLower.find("gzip") != std::string::npos) {
        wbits = 16 + MAX_WBITS;
    } else if (encodingLower.find("deflate") != std::string::npos) {
        wbits = MAX_WBITS;
    } else {
        return false;
    }

    z_stream zs{};
    if (inflateInit2(&zs, wbits) != Z_OK) {
        return false;
    }
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(input.data()));
    zs.avail_in = static_cast<uInt>(input.size());

    output.clear();
    char tmp[16384];
    int ret = Z_OK;
    do {
        zs.next_out = reinterpret_cast<Bytef*>(tmp);
        zs.avail_out = sizeof(tmp);
        ret = inflate(&zs, 0);
        size_t produced = sizeof(tmp) - zs.avail_out;
        if (produced > 0) {
            if (maxBytes > 0 && output.size() + produced > maxBytes) {
                inflateEnd(&zs);
                output.clear();
                return false;
            }
            output.append(tmp, produced);
        }
    } while (ret == Z_OK);

    inflateEnd(&zs);
    if (ret == Z_STREAM_END) {
        return true;
    }
    output.clear();
    return false;
}

struct ChunkDecoder {
    enum class State { SizeLine, Data, DataCrlf, Done, Error };
    State state = State::SizeLine;
    std::string buf;
    size_t chunkRemaining = 0;

    bool feed(const char* data, size_t len, const std::function<bool(const char*, size_t)>& emit) {
        buf.append(data, len);
        size_t pos = 0;
        while (pos < buf.size() && state != State::Done && state != State::Error) {
            if (state == State::SizeLine) {
                size_t nl = buf.find('\n', pos);
                if (nl == std::string::npos) break;
                std::string line = buf.substr(pos, nl - pos);
                pos = nl + 1;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                size_t semi = line.find(';');
                if (semi != std::string::npos) line.resize(semi);
                line = trimAscii(line);
                if (line.empty()) continue;
                char* endp = nullptr;
                unsigned long long sz = std::strtoull(line.c_str(), &endp, 16);
                if (endp == line.c_str()) {
                    state = State::Error;
                    return false;
                }
                if (sz == 0) {
                    state = State::Done;
                    break;
                }
                chunkRemaining = static_cast<size_t>(sz);
                state = State::Data;
            } else if (state == State::Data) {
                size_t avail = buf.size() - pos;
                size_t take = std::min(avail, chunkRemaining);
                if (take > 0) {
                    if (!emit(buf.data() + pos, take)) {
                        state = State::Error;
                        return false;
                    }
                    pos += take;
                    chunkRemaining -= take;
                }
                if (chunkRemaining == 0) {
                    state = State::DataCrlf;
                }
            } else if (state == State::DataCrlf) {
                if (buf[pos] == '\r') {
                    if (pos + 1 >= buf.size()) break;
                    if (buf[pos + 1] == '\n') {
                        pos += 2;
                        state = State::SizeLine;
                    } else {
                        state = State::Error;
                        return false;
                    }
                } else if (buf[pos] == '\n') {
                    pos += 1;
                    state = State::SizeLine;
                } else {
                    state = State::Error;
                    return false;
                }
            }
        }
        if (pos > 0) {
            buf.erase(0, pos);
        }
        return state != State::Error;
    }
};

struct ScopedSocketTls {
    int fd = -1;
    bool tlsActive = false;
    mbedtls_ssl_context ssl{};
    mbedtls_ssl_config conf{};

    ~ScopedSocketTls() {
        if (tlsActive) {
            mbedtls_ssl_free(&ssl);
            mbedtls_ssl_config_free(&conf);
            tlsActive = false;
        }
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
};

DirectHttpResult executeDirectTransfer(
    const std::string& initialMethod,
    const std::string& initialUrl,
    const std::vector<DirectHttpHeader>& headers,
    const std::string& initialPostBody,
    int connectTimeoutSec,
    int recvTimeoutSec,
    bool allowGzip,
    size_t maxBytes,
    DirectAbortGroup abortGroup,
    const std::atomic<bool>* cancelFlag,
    bool streamingMode,
    const std::function<bool(const DirectStreamMeta&)>& onHeaders,
    const std::function<bool(const char*, size_t)>& onData
) {
    ensureRngInit();

    DirectHttpResult res;
    res.effectiveUrl = initialUrl;

    const uint64_t expectedGen = readGroupGen(abortGroup);
    std::string currentUrl = initialUrl;
    std::string currentMethod = initialMethod;
    std::string currentPost = initialPostBody;

    std::string ua = kDefaultUa;
    for (const auto& h : headers) {
        if (toLowerAscii(h.name) == "user-agent" && !h.value.empty()) {
            ua = h.value;
            break;
        }
    }

    std::vector<char> ioBuf(kIoBufBytes);

    for (int hop = 0; hop <= kMaxRedirects; ++hop) {
        if (cancelFlag && cancelFlag->load(std::memory_order_relaxed)) {
            res.aborted = true;
            res.error = "aborted";
            return res;
        }
        if (abortGroup != DirectAbortGroup::None && readGroupGen(abortGroup) != expectedGen) {
            res.aborted = true;
            res.error = "aborted";
            return res;
        }

        res.effectiveUrl = currentUrl;
        ParsedUrl pu = parseHttpUrl(currentUrl);
        if (!pu.ok) {
            res.error = "bad_url";
            return res;
        }

        uint32_t ipv4Net = 0;
        if (!resolveIpv4Cached(pu.host, ipv4Net)) {
            res.error = "dns";
            return res;
        }

        IoCtx io;
        io.group = abortGroup;
        io.expectedGen = expectedGen;
        io.cancelFlag = cancelFlag;
        io.deadlineSec = monotonicNowSec() + static_cast<double>(std::max(1, connectTimeoutSec));

        ScopedSocketTls conn;
        std::string connErr;
        conn.fd = connectNonBlocking(ipv4Net, pu.port, io, connErr);
        if (conn.fd < 0) {
            res.aborted = io.aborted;
            res.error = connErr;
            return res;
        }

        if (pu.isHttps) {
            mbedtls_ssl_init(&conn.ssl);
            mbedtls_ssl_config_init(&conn.conf);
            conn.tlsActive = true;

            int cfgRc = mbedtls_ssl_config_defaults(
                &conn.conf,
                MBEDTLS_SSL_IS_CLIENT,
                MBEDTLS_SSL_TRANSPORT_STREAM,
                MBEDTLS_SSL_PRESET_DEFAULT
            );
            if (cfgRc != 0) {
                res.error = formatTlsErr(cfgRc);
                return res;
            }
            mbedtls_ssl_conf_authmode(&conn.conf, MBEDTLS_SSL_VERIFY_NONE);
            mbedtls_ssl_conf_rng(&conn.conf, sharedRngCb, nullptr);

            int setupRc = mbedtls_ssl_setup(&conn.ssl, &conn.conf);
            if (setupRc != 0) {
                res.error = formatTlsErr(setupRc);
                return res;
            }
            (void)mbedtls_ssl_set_hostname(&conn.ssl, pu.host.c_str());
            mbedtls_ssl_set_bio(&conn.ssl, &io, tlsBioSend, tlsBioRecv, nullptr);

            int hsRc = 0;
            while ((hsRc = mbedtls_ssl_handshake(&conn.ssl)) != 0) {
                if (hsRc == MBEDTLS_ERR_SSL_WANT_READ || hsRc == MBEDTLS_ERR_SSL_WANT_WRITE) {
                    if (io.checkAbortOrTimeout()) break;
                    continue;
                }
                break;
            }
            if (hsRc != 0) {
                if (io.aborted) {
                    res.aborted = true;
                    res.error = "aborted";
                } else if (io.timedOut) {
                    res.error = "tls_to";
                } else {
                    res.error = formatTlsErr(hsRc);
                }
                return res;
            }
        }

        // Build HTTP/1.1 request
        const bool isHead = (toLowerAscii(currentMethod) == "head");
        const bool isPost = (toLowerAscii(currentMethod) == "post");
        std::string reqStr;
        reqStr.reserve(512 + currentPost.size());
        reqStr += currentMethod + " " + pu.pathAndQuery + " HTTP/1.1\r\n";
        reqStr += "Host: " + pu.host;
        if ((!pu.isHttps && pu.port != 80) || (pu.isHttps && pu.port != 443)) {
            reqStr += ":" + std::to_string(pu.port);
        }
        reqStr += "\r\nUser-Agent: " + ua + "\r\n";
        if (allowGzip) {
            reqStr += "Accept-Encoding: gzip, deflate\r\n";
        } else {
            reqStr += "Accept-Encoding: identity\r\n";
        }
        for (const auto& h : headers) {
            std::string kl = toLowerAscii(h.name);
            if (kl.empty() || kl == "user-agent" || kl == "host" || kl == "connection" ||
                kl == "accept-encoding" || kl == "content-length") {
                continue;
            }
            reqStr += h.name + ": " + h.value + "\r\n";
        }
        if (isPost) {
            reqStr += "Content-Length: " + std::to_string(currentPost.size()) + "\r\n";
        }
        reqStr += "Connection: close\r\n\r\n";
        if (isPost && !currentPost.empty()) {
            reqStr.append(currentPost);
        }

        io.deadlineSec = monotonicNowSec() + static_cast<double>(std::max(1, connectTimeoutSec));
        if (!sendAllBytes(io, pu.isHttps, &conn.ssl, reqStr.data(), reqStr.size())) {
            res.aborted = io.aborted;
            res.error = io.aborted ? "aborted" : (io.timedOut ? "send_to" : "send_err");
            return res;
        }

        // Read response headers
        io.deadlineSec = monotonicNowSec() + static_cast<double>(std::max(1, recvTimeoutSec));
        std::string hdrRaw;
        hdrRaw.reserve(2048);
        size_t hdrEnd = std::string::npos;
        while ((hdrEnd = hdrRaw.find("\r\n\r\n")) == std::string::npos) {
            if (hdrRaw.size() >= kMaxHeaderBytes) {
                res.error = "hdr_big";
                return res;
            }
            int got = recvSomeBytes(io, pu.isHttps, &conn.ssl, ioBuf.data(), ioBuf.size());
            if (got <= 0) {
                res.aborted = io.aborted;
                res.error = io.aborted ? "aborted" : (io.timedOut ? "recv_to" : "hdr_err");
                return res;
            }
            hdrRaw.append(ioBuf.data(), static_cast<size_t>(got));
        }

        const std::string headerPart = hdrRaw.substr(0, hdrEnd);
        std::string bodyPrefix = hdrRaw.substr(hdrEnd + 4);

        size_t firstLineEnd = headerPart.find("\r\n");
        std::string statusLine = (firstLineEnd != std::string::npos) ? headerPart.substr(0, firstLineEnd) : headerPart;
        size_t sp = statusLine.find(' ');
        if (sp == std::string::npos) {
            res.error = "hdr_err";
            return res;
        }
        long statusCode = std::strtol(statusLine.c_str() + sp + 1, nullptr, 10);
        if (statusCode <= 0) {
            res.error = "hdr_err";
            return res;
        }

        DirectStreamMeta meta;
        meta.statusCode = statusCode;
        meta.effectiveUrl = currentUrl;
        bool isChunked = false;
        std::string location;

        if (firstLineEnd != std::string::npos) {
            std::istringstream iss(headerPart.substr(firstLineEnd + 2));
            std::string line;
            while (std::getline(iss, line)) {
                std::string tr = trimAscii(line);
                if (tr.empty()) continue;
                size_t c = tr.find(':');
                if (c == std::string::npos) continue;
                std::string key = toLowerAscii(trimAscii(tr.substr(0, c)));
                std::string val = trimAscii(tr.substr(c + 1));
                if (key == "content-type") meta.contentType = val;
                else if (key == "content-length") meta.contentLength = std::atoll(val.c_str());
                else if (key == "content-range") meta.contentRange = val;
                else if (key == "accept-ranges") meta.acceptRanges = val;
                else if (key == "content-encoding") meta.contentEncoding = val;
                else if (key == "location") location = val;
                else if (key == "transfer-encoding") {
                    if (toLowerAscii(val).find("chunked") != std::string::npos) {
                        isChunked = true;
                        meta.contentLength = -1;
                    }
                }
            }
        }

        if ((statusCode == 301 || statusCode == 302 || statusCode == 303 ||
             statusCode == 307 || statusCode == 308) && !location.empty()) {
            if (hop == kMaxRedirects) {
                res.statusCode = statusCode;
                res.error = "too_many_redirs";
                return res;
            }
            currentUrl = resolveRedirectUrl(currentUrl, location);
            if (currentUrl.rfind("http://", 0) != 0 && currentUrl.rfind("https://", 0) != 0) {
                res.error = "bad_redir";
                return res;
            }
            if (statusCode == 303 || ((statusCode == 301 || statusCode == 302) && isPost)) {
                currentMethod = "GET";
                currentPost.clear();
            }
            continue;
        }

        res.statusCode = statusCode;
        res.effectiveUrl = currentUrl;

        if (streamingMode && onHeaders) {
            if (!onHeaders(meta)) {
                res.aborted = io.aborted || io.checkAbortOrTimeout();
                return res;
            }
        }

        if (isHead || statusCode == 204 || statusCode == 304) {
            res.ok = (statusCode >= 200 && statusCode < 300);
            if (!res.ok) res.error = "h" + std::to_string(statusCode);
            return res;
        }

        bool bodyTooBig = false;
        bool callbackStopped = false;
        auto emitChunk = [&](const char* data, size_t len) -> bool {
            if (len == 0) return true;
            if (streamingMode) {
                if (onData && !onData(data, len)) {
                    callbackStopped = true;
                    return false;
                }
                return true;
            }
            if (maxBytes > 0 && res.body.size() + len > maxBytes) {
                bodyTooBig = true;
                return false;
            }
            res.body.append(data, len);
            return true;
        };

        ChunkDecoder chunkDec;
        int64_t remainingCl = (!isChunked && meta.contentLength >= 0) ? meta.contentLength : -1;
        bool bodyComplete = false;

        auto consumeRaw = [&](const char* data, size_t len) -> bool {
            if (len == 0) return true;
            if (isChunked) {
                if (!chunkDec.feed(data, len, emitChunk)) {
                    return false;
                }
                if (chunkDec.state == ChunkDecoder::State::Done) {
                    bodyComplete = true;
                }
                return true;
            }
            if (remainingCl >= 0) {
                size_t take = static_cast<size_t>(std::min<int64_t>(remainingCl, static_cast<int64_t>(len)));
                if (!emitChunk(data, take)) return false;
                remainingCl -= static_cast<int64_t>(take);
                if (remainingCl == 0) bodyComplete = true;
                return true;
            }
            return emitChunk(data, len);
        };

        if (remainingCl == 0) {
            bodyComplete = true;
        }
        if (!bodyPrefix.empty() && !bodyComplete) {
            if (!consumeRaw(bodyPrefix.data(), bodyPrefix.size())) {
                res.aborted = io.aborted || io.checkAbortOrTimeout();
                res.error = bodyTooBig ? "too_big" : (res.aborted ? "aborted" : "body_err");
                if (!streamingMode) res.body.clear();
                return res;
            }
        }

        while (!bodyComplete) {
            io.deadlineSec = monotonicNowSec() + static_cast<double>(std::max(1, recvTimeoutSec));
            int got = recvSomeBytes(io, pu.isHttps, &conn.ssl, ioBuf.data(), ioBuf.size());
            if (got == 0) {
                if (!isChunked && remainingCl < 0) {
                    bodyComplete = true;
                } else if (isChunked && chunkDec.state == ChunkDecoder::State::Done) {
                    bodyComplete = true;
                }
                break;
            }
            if (got < 0) {
                res.aborted = io.aborted;
                res.error = io.aborted ? "aborted" : (io.timedOut ? "recv_to" : "recv_err");
                if (!streamingMode) res.body.clear();
                return res;
            }
            if (!consumeRaw(ioBuf.data(), static_cast<size_t>(got))) {
                res.aborted = io.aborted || io.checkAbortOrTimeout();
                res.error = bodyTooBig ? "too_big" : (callbackStopped ? (res.aborted ? "aborted" : "stopped") : "chunk_err");
                if (!streamingMode) res.body.clear();
                return res;
            }
        }

        if (!streamingMode && allowGzip && !res.body.empty()) {
            std::string encLow = toLowerAscii(meta.contentEncoding);
            if (encLow.find("gzip") != std::string::npos || encLow.find("deflate") != std::string::npos) {
                std::string inflated;
                if (decompressBody(res.body, encLow, maxBytes, inflated)) {
                    res.body.swap(inflated);
                }
            }
        }

        res.ok = (statusCode >= 200 && statusCode < 300);
        if (!res.ok) {
            res.error = "h" + std::to_string(statusCode);
        }
        return res;
    }

    res.error = "too_many_redirs";
    return res;
}

} // namespace

void DirectHttpEngine::globalInit() {
    ensureRngInit();
}

void DirectHttpEngine::globalCleanup() {
    abortGroup(DirectAbortGroup::Image);
    abortGroup(DirectAbortGroup::Stream);
    {
        std::lock_guard<std::mutex> lock(gDnsMutex);
        gDnsCache.clear();
    }
    std::lock_guard<std::mutex> lock(gRngMutex);
    if (gRngReady) {
        mbedtls_ctr_drbg_free(&gCtrDrbg);
        mbedtls_entropy_free(&gEntropy);
        gRngReady = false;
    }
}

void DirectHttpEngine::abortGroup(DirectAbortGroup group) {
    if (group == DirectAbortGroup::Image) {
        gImageGen.fetch_add(1, std::memory_order_relaxed);
    } else if (group == DirectAbortGroup::Stream) {
        gStreamGen.fetch_add(1, std::memory_order_relaxed);
    } else {
        gImageGen.fetch_add(1, std::memory_order_relaxed);
        gStreamGen.fetch_add(1, std::memory_order_relaxed);
    }
}

DirectHttpResult DirectHttpEngine::request(
    const std::string& method,
    const std::string& url,
    const std::vector<DirectHttpHeader>& headers,
    const std::string& postBody,
    int timeoutSec,
    bool allowGzip,
    size_t maxBytes,
    DirectAbortGroup abortGroup,
    const std::atomic<bool>* cancelFlag
) {
    return executeDirectTransfer(
        method, url, headers, postBody,
        std::min(timeoutSec, 7), timeoutSec,
        allowGzip, maxBytes, abortGroup, cancelFlag,
        false, nullptr, nullptr
    );
}

DirectHttpResult DirectHttpEngine::streamRequest(
    const std::string& method,
    const std::string& url,
    const std::vector<DirectHttpHeader>& headers,
    int connectTimeoutSec,
    int recvTimeoutSec,
    DirectAbortGroup abortGroup,
    const std::atomic<bool>* cancelFlag,
    const std::function<bool(const DirectStreamMeta&)>& onHeaders,
    const std::function<bool(const char*, size_t)>& onData
) {
    return executeDirectTransfer(
        method, url, headers, "",
        connectTimeoutSec, recvTimeoutSec,
        false, 0, abortGroup, cancelFlag,
        true, onHeaders, onData
    );
}

} // namespace zonafilme
