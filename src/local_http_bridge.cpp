#include "local_http_bridge.hpp"
#include "http_client.hpp"
#include "ps4_clock.hpp"
#include "direct_http_engine.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <vector>

namespace zonafilme {

namespace {

constexpr const char* kBrowserUserAgent =
    "Mozilla/5.0 (PlayStation 4 11.00) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
constexpr size_t kMaxCurlPoolSize = 8;

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool isValidHttpUrl(const std::string& url) {
    if (url.size() < 8) return false;
    std::string lower = toLowerAscii(url.substr(0, 8));
    return lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0;
}

std::string trimWhitespace(const std::string& s) {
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

bool sendAll(
    int fd,
    const void* data,
    size_t len,
    const std::atomic<bool>* runningFlag = nullptr,
    const std::atomic<uint64_t>* genCounter = nullptr,
    uint64_t myGen = 0
) {
    const char* ptr = static_cast<const char*>(data);
    size_t sentTotal = 0;
    double lastProgressSec = monotonicNowSec();
#if defined(__PS4__) || defined(__ORBIS__)
    // FreeBSD 9 / PS4 Orbis MSG_NOSIGNAL is 0x20000 (musl header defines Linux 0x4000)
    int flags = 0x20000;
#elif defined(MSG_NOSIGNAL)
    int flags = MSG_NOSIGNAL;
#else
    int flags = 0;
#endif
    while (sentTotal < len) {
        if (runningFlag && !runningFlag->load(std::memory_order_relaxed)) {
            return false;
        }
        if (genCounter && genCounter->load(std::memory_order_relaxed) != myGen) {
            return false;
        }
        ssize_t n = ::send(fd, ptr + sentTotal, len - sentTotal, flags);
        if (n > 0) {
            sentTotal += static_cast<size_t>(n);
            lastProgressSec = monotonicNowSec();
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && runningFlag && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            // Bounded wait (max 12s without forward progress) so stalled readers can never loop forever!
            if (monotonicNowSec() - lastProgressSec > 12.0) {
                return false;
            }
            continue;
        }
        return false;
    }
    return true;
}

void sendSimpleError(int fd, int status, const char* reason) {
    char buf[256];
    int n = std::snprintf(
        buf, sizeof(buf),
        "HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
        status, reason
    );
    if (n > 0) sendAll(fd, buf, static_cast<size_t>(n));
}

bool looksLikeM3u8Content(const char* data, size_t len) {
    size_t i = 0;
    if (len >= 3 &&
        static_cast<unsigned char>(data[0]) == 0xEF &&
        static_cast<unsigned char>(data[1]) == 0xBB &&
        static_cast<unsigned char>(data[2]) == 0xBF) {
        i = 3;
    }
    while (i < len && (data[i] == ' ' || data[i] == '\t' || data[i] == '\r' || data[i] == '\n')) {
        ++i;
    }
    if (len - i < 7) return false;
    return std::memcmp(data + i, "#EXTM3U", 7) == 0;
}

bool urlLooksLikeM3u8(const std::string& url) {
    std::string lower = toLowerAscii(url);
    return lower.find(".m3u8") != std::string::npos || lower.find(".m3u") != std::string::npos;
}

long long parseAttrInt(const std::string& line, const char* key) {
    size_t pos = line.find(key);
    if (pos == std::string::npos) return 0;
    pos += std::strlen(key);
    return std::atoll(line.c_str() + pos);
}

void parseAttrResolution(const std::string& line, int& outW, int& outH) {
    outW = 0;
    outH = 0;
    size_t pos = line.find("RESOLUTION=");
    if (pos == std::string::npos) return;
    pos += 11;
    outW = std::atoi(line.c_str() + pos);
    size_t xPos = line.find('x', pos);
    if (xPos == std::string::npos) xPos = line.find('X', pos);
    if (xPos != std::string::npos) {
        outH = std::atoi(line.c_str() + xPos + 1);
    }
}

struct BridgeTransferCtx {
    int clientFd = -1;
    std::atomic<bool>* runningFlag = nullptr;
    std::atomic<uint64_t>* generationCounter = nullptr;
    uint64_t myGeneration = 0;
    bool isHeadRequest = false;
    bool hintPlaylist = false;

    int statusCode = 200;
    std::string contentType;
    std::string contentLength;
    std::string contentRange;
    std::string acceptRanges;
    bool isCompressed = false;

    bool modeDecided = false;
    bool isPlaylist = false;
    bool useChunked = false;
    bool headersSent = false;
    bool clientClosed = false;
    std::string probeBuf;
    std::string playlistBuf;
};

size_t bridgeHeaderCallback(char* buffer, size_t size, size_t nitems, void* userdata) {
    const size_t total = size * nitems;
    auto* ctx = static_cast<BridgeTransferCtx*>(userdata);
    std::string line(buffer, total);
    std::string trimmed = trimWhitespace(line);

    if (trimmed.rfind("HTTP/", 0) == 0) {
        ctx->statusCode = 200;
        ctx->contentType.clear();
        ctx->contentLength.clear();
        ctx->contentRange.clear();
        ctx->acceptRanges.clear();
        ctx->isCompressed = false;

        size_t sp = trimmed.find(' ');
        if (sp != std::string::npos) {
            ctx->statusCode = std::atoi(trimmed.c_str() + sp + 1);
        }
        return total;
    }

    size_t colon = trimmed.find(':');
    if (colon != std::string::npos) {
        std::string key = toLowerAscii(trimWhitespace(trimmed.substr(0, colon)));
        std::string val = trimWhitespace(trimmed.substr(colon + 1));
        if (key == "content-type") {
            ctx->contentType = val;
            std::string lowVal = toLowerAscii(val);
            if (lowVal.find("mpegurl") != std::string::npos || lowVal.find("x-mpegurl") != std::string::npos) {
                ctx->hintPlaylist = true;
            }
        } else if (key == "content-length") {
            ctx->contentLength = val;
        } else if (key == "content-range") {
            ctx->contentRange = val;
        } else if (key == "accept-ranges") {
            ctx->acceptRanges = val;
        } else if (key == "content-encoding") {
            std::string lowVal = toLowerAscii(val);
            if (!lowVal.empty() && lowVal != "identity") {
                ctx->isCompressed = true;
            }
        }
    }
    return total;
}

bool sendBinaryResponseHeaders(BridgeTransferCtx* ctx) {
    if (ctx->headersSent) return true;
    ctx->headersSent = true;

    const bool hasKnownLength = (!ctx->isCompressed && !ctx->contentLength.empty());
    // Restore Build F's proven plain non-chunked framing (FFmpeg on PS4 works cleanly with
    // Content-Length or plain Connection: close EOF).
    ctx->useChunked = false;

    const char* reason = (ctx->statusCode == 206) ? "Partial Content"
                       : (ctx->statusCode == 200) ? "OK"
                                                  : "Response";
    std::ostringstream oss;
    oss << "HTTP/1.1 " << ctx->statusCode << " " << reason << "\r\n";
    oss << "Content-Type: " << (ctx->contentType.empty() ? "application/octet-stream" : ctx->contentType) << "\r\n";
    if (hasKnownLength) {
        oss << "Content-Length: " << ctx->contentLength << "\r\n";
    } else if (ctx->useChunked) {
        oss << "Transfer-Encoding: chunked\r\n";
    }
    if (!ctx->contentRange.empty()) {
        oss << "Content-Range: " << ctx->contentRange << "\r\n";
    }
    if (!ctx->acceptRanges.empty()) {
        oss << "Accept-Ranges: " << ctx->acceptRanges << "\r\n";
    }
    oss << "Connection: close\r\n\r\n";
    const std::string hdr = oss.str();
    if (!sendAll(ctx->clientFd, hdr.data(), hdr.size(), ctx->runningFlag, ctx->generationCounter, ctx->myGeneration)) {
        ctx->clientClosed = true;
        return false;
    }
    return true;
}

bool sendBinaryBodyChunk(BridgeTransferCtx* ctx, const void* data, size_t len) {
    if (len == 0) return true;
    if (ctx->useChunked) {
        char hdr[32];
        int n = std::snprintf(hdr, sizeof(hdr), "%llx\r\n", static_cast<unsigned long long>(len));
        if (n <= 0) {
            ctx->clientClosed = true;
            return false;
        }
        if (len <= 64 * 1024) {
            std::string frame;
            frame.reserve(static_cast<size_t>(n) + len + 2);
            frame.append(hdr, static_cast<size_t>(n));
            frame.append(static_cast<const char*>(data), len);
            frame.append("\r\n", 2);
            if (!sendAll(ctx->clientFd, frame.data(), frame.size(), ctx->runningFlag, ctx->generationCounter, ctx->myGeneration)) {
                ctx->clientClosed = true;
                return false;
            }
            return true;
        }
        if (!sendAll(ctx->clientFd, hdr, static_cast<size_t>(n), ctx->runningFlag, ctx->generationCounter, ctx->myGeneration) ||
            !sendAll(ctx->clientFd, data, len, ctx->runningFlag, ctx->generationCounter, ctx->myGeneration) ||
            !sendAll(ctx->clientFd, "\r\n", 2, ctx->runningFlag, ctx->generationCounter, ctx->myGeneration)) {
            ctx->clientClosed = true;
            return false;
        }
        return true;
    }
    if (!sendAll(ctx->clientFd, data, len, ctx->runningFlag, ctx->generationCounter, ctx->myGeneration)) {
        ctx->clientClosed = true;
        return false;
    }
    return true;
}

size_t bridgeWriteCallback(void* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t total = size * nmemb;
    auto* ctx = static_cast<BridgeTransferCtx*>(userdata);

    if (!ctx->runningFlag->load() || ctx->generationCounter->load() != ctx->myGeneration) {
        return 0;
    }
    if (total == 0) return 0;

    const char* data = static_cast<const char*>(ptr);

    // Swallow intermediate 3xx redirect HTML bodies while libcurl follows Location!
    if (ctx->statusCode >= 300 && ctx->statusCode < 400) {
        return total;
    }

    if (!ctx->modeDecided) {
        if (ctx->statusCode >= 200 && ctx->statusCode < 300) {
            ctx->probeBuf.append(data, total);
            // Wait for at least 16 bytes before sniffing #EXTM3U so small chunked first packets never misclassify
            // and binary .ts segments whose URL path contains ".m3u8" are NEVER treated as playlists!
            if (ctx->probeBuf.size() < 16) {
                return total;
            }
            ctx->modeDecided = true;
            ctx->isPlaylist = looksLikeM3u8Content(ctx->probeBuf.data(), ctx->probeBuf.size());
            if (ctx->isPlaylist) {
                ctx->playlistBuf.swap(ctx->probeBuf);
                return total;
            }
            if (!sendBinaryResponseHeaders(ctx)) {
                return 0;
            }
            if (!sendBinaryBodyChunk(ctx, ctx->probeBuf.data(), ctx->probeBuf.size())) {
                return 0;
            }
            ctx->probeBuf.clear();
            return total;
        } else {
            ctx->modeDecided = true;
            ctx->isPlaylist = false;
        }
    }

    if (ctx->isPlaylist) {
        if (ctx->playlistBuf.size() + total > 4 * 1024 * 1024) {
            return 0;
        }
        ctx->playlistBuf.append(data, total);
        return total;
    }

    if (!sendBinaryResponseHeaders(ctx)) {
        return 0;
    }
    if (!sendBinaryBodyChunk(ctx, data, total)) {
        return 0;
    }
    return total;
}

int bridgeProgressCallback(void* clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    auto* ctx = static_cast<BridgeTransferCtx*>(clientp);
    if (!ctx->runningFlag->load() || ctx->generationCounter->load() != ctx->myGeneration || ctx->clientClosed) {
        return 1;
    }
    return 0;
}

} // namespace

LocalHttpBridge::LocalHttpBridge() = default;

LocalHttpBridge::~LocalHttpBridge() {
    stop();
}

void* LocalHttpBridge::acquireCurl() {
    {
        std::lock_guard<std::mutex> lock(curlPoolMutex_);
        if (!curlPool_.empty()) {
            void* h = curlPool_.back();
            curlPool_.pop_back();
            curl_easy_reset(static_cast<CURL*>(h));
            return h;
        }
    }
    return curl_easy_init();
}

void LocalHttpBridge::releaseCurl(void* handle, bool reusable) {
    if (!handle) return;
    if (reusable && running_.load()) {
        std::lock_guard<std::mutex> lock(curlPoolMutex_);
        if (curlPool_.size() < kMaxCurlPoolSize) {
            curlPool_.push_back(handle);
            return;
        }
    }
    curl_easy_cleanup(static_cast<CURL*>(handle));
}

void LocalHttpBridge::clearCurlPool() {
    std::lock_guard<std::mutex> lock(curlPoolMutex_);
    for (void* h : curlPool_) {
        curl_easy_cleanup(static_cast<CURL*>(h));
    }
    curlPool_.clear();
}

bool LocalHttpBridge::start() {
    if (running_.load() && port_ != 0) return true;

#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif

    listenFd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listenFd_ < 0) {
        return false;
    }

    int opt = 1;
    ::setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(0);

    if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    if (::listen(listenFd_, 64) != 0) {
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    sockaddr_in bound{};
    socklen_t len = sizeof(bound);
    if (::getsockname(listenFd_, reinterpret_cast<sockaddr*>(&bound), &len) != 0) {
        ::close(listenFd_);
        listenFd_ = -1;
        return false;
    }

    port_ = ntohs(bound.sin_port);
    running_.store(true);
    acceptThread_ = std::thread(&LocalHttpBridge::acceptLoop, this);
    return true;
}

void LocalHttpBridge::stop() {
    if (!running_.exchange(false)) {
        if (listenFd_ >= 0) {
            ::close(listenFd_);
            listenFd_ = -1;
        }
        clearCurlPool();
        return;
    }
    ++generation_;
    DirectHttpEngine::abortGroup(DirectAbortGroup::Stream);

    if (listenFd_ >= 0) {
        ::shutdown(listenFd_, SHUT_RDWR);
        ::close(listenFd_);
        listenFd_ = -1;
    }
    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
    clearCurlPool();
    port_ = 0;
}

void LocalHttpBridge::cancelActiveStreams() {
    ++generation_;
    DirectHttpEngine::abortGroup(DirectAbortGroup::Stream);
}

std::string LocalHttpBridge::lastError() const {
    std::lock_guard<std::mutex> lock(errMutex_);
    return lastError_;
}

std::string LocalHttpBridge::liveStatus() const {
    std::lock_guard<std::mutex> lock(errMutex_);
    if (liveStatus_.empty()) return "";
    return liveStatus_ + " [act:" + std::to_string(activeRequests_.load(std::memory_order_relaxed)) + "]";
}

void LocalHttpBridge::clearLastError() {
    sessionReqCount_.store(0, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(errMutex_);
    lastError_.clear();
    liveStatus_.clear();
}

void LocalHttpBridge::recordError(const std::string& msg) {
    std::lock_guard<std::mutex> lock(errMutex_);
    lastError_ = msg;
    liveStatus_ = msg;
}

void LocalHttpBridge::recordLiveStatus(const std::string& msg) {
    std::lock_guard<std::mutex> lock(errMutex_);
    liveStatus_ = msg;
}

std::string LocalHttpBridge::extractExtensionHint(const std::string& url) {
    std::string pathPart = url;
    size_t q = pathPart.find_first_of("?#");
    if (q != std::string::npos) pathPart.resize(q);
    size_t slash = pathPart.find_last_of('/');
    std::string fname = (slash != std::string::npos) ? pathPart.substr(slash + 1) : pathPart;
    size_t dot = fname.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < fname.size() && fname.size() - dot <= 6) {
        std::string ext = toLowerAscii(fname.substr(dot));
        if (ext == ".m3u8" || ext == ".m3u" || ext == ".ts" || ext == ".mp4" ||
            ext == ".mkv" || ext == ".m4s" || ext == ".m4v" || ext == ".mov" ||
            ext == ".flv" || ext == ".webm" || ext == ".mp3" || ext == ".aac" ||
            ext == ".key") {
            return ext;
        }
    }
    return ".ts";
}

std::string LocalHttpBridge::wrapUrl(const std::string& targetUrl) const {
    if (!isRunning() || targetUrl.empty()) return targetUrl;
    const std::string selfPrefix = "http://127.0.0.1:" + std::to_string(port_) + "/";
    if (targetUrl.rfind(selfPrefix, 0) == 0) return targetUrl;

    const std::string ext = extractExtensionHint(targetUrl);
    return selfPrefix + "s" + ext + "?u=" + HttpClient::urlEncode(targetUrl);
}

void LocalHttpBridge::acceptLoop() {
    while (running_.load()) {
        sockaddr_in cli{};
        socklen_t cliLen = sizeof(cli);
        int clientFd = ::accept(listenFd_, reinterpret_cast<sockaddr*>(&cli), &cliLen);
        if (clientFd < 0) {
            if (!running_.load()) break;
            continue;
        }

        int one = 1;
        ::setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#ifdef SO_NOSIGPIPE
        ::setsockopt(clientFd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
        int sndBuf = 256 * 1024;
        ::setsockopt(clientFd, SOL_SOCKET, SO_SNDBUF, &sndBuf, sizeof(sndBuf));

        struct timeval rcvTv{};
        rcvTv.tv_sec = 10;
        rcvTv.tv_usec = 0;
        ::setsockopt(clientFd, SOL_SOCKET, SO_RCVTIMEO, &rcvTv, sizeof(rcvTv));

        // Whole-second 2s SO_SNDTIMEO (avoids sub-second FreeBSD timeval quirks while
        // re-checking cancel flags every 2s and never killing paused streams).
        struct timeval sndTv{};
        sndTv.tv_sec = 2;
        sndTv.tv_usec = 0;
        ::setsockopt(clientFd, SOL_SOCKET, SO_SNDTIMEO, &sndTv, sizeof(sndTv));

        uint64_t gen = generation_.load();
        try {
            std::thread(&LocalHttpBridge::handleClient, this, clientFd, gen).detach();
        } catch (...) {
            ::close(clientFd);
        }
    }
}

std::string LocalHttpBridge::resolveRelativeUrl(const std::string& baseUrl, const std::string& rel) {
    std::string trimmed = trimWhitespace(rel);
    if (trimmed.empty()) return trimmed;
    if (trimmed.rfind("http://", 0) == 0 || trimmed.rfind("https://", 0) == 0) {
        return trimmed;
    }

    size_t schemeEnd = baseUrl.find("://");
    if (schemeEnd == std::string::npos) return trimmed;
    std::string scheme = baseUrl.substr(0, schemeEnd);
    size_t hostStart = schemeEnd + 3;
    size_t pathStart = baseUrl.find('/', hostStart);
    std::string origin = (pathStart != std::string::npos) ? baseUrl.substr(0, pathStart) : baseUrl;

    if (trimmed.rfind("//", 0) == 0) {
        return scheme + ":" + trimmed;
    }
    if (trimmed[0] == '/') {
        return origin + trimmed;
    }

    std::string cleanBase = baseUrl;
    size_t q = cleanBase.find_first_of("?#");
    if (q != std::string::npos) cleanBase.resize(q);
    size_t lastSlash = cleanBase.find_last_of('/');
    if (lastSlash == std::string::npos || lastSlash < hostStart) {
        return origin + "/" + trimmed;
    }
    return cleanBase.substr(0, lastSlash + 1) + trimmed;
}

// When a master HLS playlist lists multiple bitrates (e.g. 360p, 720p, 1080p, 1440p),
// FFmpeg's HLS demuxer probes EVERY variant on startup (causing 10-20s freezes) and can
// download multiple variants simultaneously. Pruning to the single best PS4-friendly variant
// (highest quality up to 1080p / 720p) makes channel switching 4x faster and rock-solid.
std::string LocalHttpBridge::selectOptimalMasterVariant(const std::string& content) {
    if (content.find("#EXT-X-STREAM-INF") == std::string::npos) {
        return content;
    }

    std::vector<std::string> lines;
    {
        std::istringstream iss(content);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
    }

    struct Variant {
        size_t infIdx = 0;
        size_t uriIdx = 0;
        int width = 0;
        int height = 0;
        long long bandwidth = 0;
    };

    std::vector<Variant> variants;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string tr = trimWhitespace(lines[i]);
        if (tr.rfind("#EXT-X-STREAM-INF:", 0) == 0) {
            // Find next non-empty, non-comment URI line
            size_t j = i + 1;
            while (j < lines.size()) {
                std::string tj = trimWhitespace(lines[j]);
                if (!tj.empty() && tj[0] != '#') break;
                ++j;
            }
            if (j < lines.size()) {
                Variant v;
                v.infIdx = i;
                v.uriIdx = j;
                parseAttrResolution(tr, v.width, v.height);
                v.bandwidth = parseAttrInt(tr, "BANDWIDTH=");
                variants.push_back(v);
                i = j;
            }
        }
    }

    if (variants.size() <= 1) {
        return content;
    }

    // Prefer smooth PS4 software-decode sweet spot: crisp 720p (<= 720p, 2.25x faster than 1080p
    // on PS4's 1.6 GHz Jaguar CPU), falling back to <= 1080p if no 720p tier exists.
    auto scoreVariant = [](const Variant& v) -> long long {
        const int h = v.height;
        const long long bw = v.bandwidth;
        if (h > 0) {
            if (h >= 540 && h <= 720) {
                return 300000000LL + static_cast<long long>(h) * 10000LL + std::min(bw, 4000000LL);
            }
            if (h > 720 && h <= 1080) {
                if (bw == 0 || bw <= 3800000LL) return 220000000LL + bw;
                return 140000000LL - (bw - 3800000LL);
            }
            if (h < 540) {
                return 180000000LL + static_cast<long long>(h) * 10000LL + std::min(bw, 2000000LL);
            }
            // > 1080p (1440p/4K): lowest priority
            return 50000000LL - static_cast<long long>(h) * 1000LL;
        }
        // No RESOLUTION attribute: prefer smooth 1.5 - 3.0 Mbps tier
        if (bw > 0 && bw <= 3200000LL) return 250000000LL + bw;
        if (bw > 3200000LL) return 150000000LL - (bw - 3200000LL);
        return 100000000LL;
    };

    size_t bestIdx = 0;
    long long bestScore = scoreVariant(variants[0]);
    for (size_t k = 1; k < variants.size(); ++k) {
        long long sc = scoreVariant(variants[k]);
        if (sc > bestScore) {
            bestScore = sc;
            bestIdx = k;
        }
    }

    std::vector<bool> dropLine(lines.size(), false);
    for (size_t k = 0; k < variants.size(); ++k) {
        if (k == bestIdx) continue;
        for (size_t idx = variants[k].infIdx; idx <= variants[k].uriIdx; ++idx) {
            dropLine[idx] = true;
        }
    }

    std::ostringstream out;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (!dropLine[i]) {
            out << lines[i] << "\n";
        }
    }
    return out.str();
}

std::string LocalHttpBridge::rewriteHlsPlaylist(const std::string& content, const std::string& baseUrl) const {
    const std::string pruned = selectOptimalMasterVariant(content);
    std::istringstream iss(pruned);
    std::ostringstream out;
    std::string line;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::string trimmed = trimWhitespace(line);
        if (trimmed.empty()) {
            out << "\n";
            continue;
        }

        if (trimmed.size() >= 3 &&
            static_cast<unsigned char>(trimmed[0]) == 0xEF &&
            static_cast<unsigned char>(trimmed[1]) == 0xBB &&
            static_cast<unsigned char>(trimmed[2]) == 0xBF) {
            trimmed = trimmed.substr(3);
            line = trimmed;
        }

        if (trimmed[0] == '#') {
            std::string rewritten;
            size_t pos = 0;
            while (pos < line.size()) {
                size_t uriPos = line.find("URI=\"", pos);
                if (uriPos == std::string::npos) {
                    rewritten.append(line.substr(pos));
                    break;
                }
                size_t valStart = uriPos + 5;
                size_t valEnd = line.find('"', valStart);
                if (valEnd == std::string::npos) {
                    rewritten.append(line.substr(pos));
                    break;
                }
                rewritten.append(line.substr(pos, valStart - pos));
                std::string origUri = line.substr(valStart, valEnd - valStart);
                std::string resolved = resolveRelativeUrl(baseUrl, origUri);
                rewritten.append(isValidHttpUrl(resolved) ? wrapUrl(resolved) : origUri);
                rewritten.push_back('"');
                pos = valEnd + 1;
            }
            out << rewritten << "\n";
        } else {
            std::string resolved = resolveRelativeUrl(baseUrl, trimmed);
            if (isValidHttpUrl(resolved)) {
                out << wrapUrl(resolved) << "\n";
            } else {
                out << trimmed << "\n";
            }
        }
    }

    return out.str();
}

void LocalHttpBridge::handleClient(int clientFd, uint64_t myGen) {
    std::string reqBuf;
    reqBuf.reserve(2048);
    char tmp[1024];
    while (reqBuf.find("\r\n\r\n") == std::string::npos && reqBuf.size() < 16384) {
        ssize_t n = ::recv(clientFd, tmp, sizeof(tmp), 0);
        if (n <= 0) {
            ::close(clientFd);
            return;
        }
        reqBuf.append(tmp, static_cast<size_t>(n));
    }

    size_t lineEnd = reqBuf.find("\r\n");
    if (lineEnd == std::string::npos) {
        sendSimpleError(clientFd, 400, "Bad Request");
        ::close(clientFd);
        return;
    }

    std::string reqLine = reqBuf.substr(0, lineEnd);
    std::istringstream rls(reqLine);
    std::string method, target;
    rls >> method >> target;

    if (method != "GET" && method != "HEAD") {
        sendSimpleError(clientFd, 405, "Method Not Allowed");
        ::close(clientFd);
        return;
    }

    std::string encodedUrl;
    size_t qpos = target.find("?u=");
    if (qpos == std::string::npos) qpos = target.find("&u=");
    if (qpos != std::string::npos) {
        size_t valStart = qpos + 3;
        size_t valEnd = target.find('&', valStart);
        encodedUrl = (valEnd != std::string::npos) ? target.substr(valStart, valEnd - valStart)
                                                   : target.substr(valStart);
    }

    std::string targetUrl = HttpClient::urlDecode(encodedUrl);
    if (!isValidHttpUrl(targetUrl)) {
        sendSimpleError(clientFd, 400, "Invalid Target URL");
        ::close(clientFd);
        return;
    }

    std::string rangeHeader;
    {
        std::istringstream hs(reqBuf.substr(lineEnd + 2));
        std::string hline;
        while (std::getline(hs, hline)) {
            if (!hline.empty() && hline.back() == '\r') hline.pop_back();
            if (hline.empty()) break;
            size_t c = hline.find(':');
            if (c != std::string::npos) {
                std::string k = toLowerAscii(trimWhitespace(hline.substr(0, c)));
                if (k == "range") {
                    rangeHeader = trimWhitespace(hline.substr(c + 1));
                }
            }
        }
    }

    auto finalizeOkResponse = [&](BridgeTransferCtx& c, const std::string& effectiveUrl) {
        if (!c.modeDecided && !c.probeBuf.empty()) {
            c.modeDecided = true;
            c.isPlaylist = (c.statusCode >= 200 && c.statusCode < 300) &&
                           looksLikeM3u8Content(c.probeBuf.data(), c.probeBuf.size());
            if (c.isPlaylist) {
                c.playlistBuf.swap(c.probeBuf);
            }
        }
        if (c.isHeadRequest) {
            sendBinaryResponseHeaders(&c);
        } else if (c.isPlaylist) {
            std::string rewritten = rewriteHlsPlaylist(c.playlistBuf, effectiveUrl);
            std::ostringstream oss;
            oss << "HTTP/1.1 200 OK\r\n"
                << "Content-Type: application/vnd.apple.mpegurl\r\n"
                << "Content-Length: " << rewritten.size() << "\r\n"
                << "Connection: close\r\n\r\n";
            const std::string hdr = oss.str();
            if (sendAll(clientFd, hdr.data(), hdr.size(), &running_, &generation_, myGen) && !rewritten.empty()) {
                sendAll(clientFd, rewritten.data(), rewritten.size(), &running_, &generation_, myGen);
            }
        } else {
            if (!c.headersSent) {
                sendBinaryResponseHeaders(&c);
            }
            if (!c.probeBuf.empty() && !c.clientClosed) {
                sendBinaryBodyChunk(&c, c.probeBuf.data(), c.probeBuf.size());
            }
            if (c.useChunked && !c.clientClosed) {
                sendAll(clientFd, "0\r\n\r\n", 5, &running_, &generation_, myGen);
            }
        }
    };

    const uint32_t reqNum = sessionReqCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    const char* kindTag = urlLooksLikeM3u8(targetUrl) ? "pl" : "seg";

    // Primary engine: Direct POSIX Socket + mbedTLS 2.16.6 (zero libcurl, shared DNS cache, 100ms abort)
    if (HttpClient::useDirectEngine()) {
        BridgeTransferCtx dctx;
        dctx.clientFd = clientFd;
        dctx.runningFlag = &running_;
        dctx.generationCounter = &generation_;
        dctx.myGeneration = myGen;
        dctx.isHeadRequest = (method == "HEAD");
        dctx.hintPlaylist = urlLooksLikeM3u8(targetUrl);

        std::vector<DirectHttpHeader> dirHdrs;
        dirHdrs.push_back({"User-Agent", kBrowserUserAgent});
        dirHdrs.push_back({"Accept", "*/*"});
        if (!rangeHeader.empty()) {
            dirHdrs.push_back({"Range", rangeHeader});
        }

        activeRequests_.fetch_add(1, std::memory_order_relaxed);
        recordLiveStatus("[DIR] #" + std::to_string(reqNum) + " GET " + kindTag + "...");

        const uint64_t tStartUs = monotonicNowUs();
        DirectHttpResult dr = DirectHttpEngine::streamRequest(
            method, targetUrl, dirHdrs, 7, 10, DirectAbortGroup::Stream, nullptr,
            [&](const DirectStreamMeta& meta) -> bool {
                if (!running_.load() || generation_.load() != myGen) return false;
                dctx.statusCode = static_cast<int>(meta.statusCode);
                dctx.contentType = meta.contentType;
                dctx.contentLength = (meta.contentLength >= 0) ? std::to_string(meta.contentLength) : "";
                dctx.contentRange = meta.contentRange;
                dctx.acceptRanges = meta.acceptRanges;
                std::string lowEnc = toLowerAscii(meta.contentEncoding);
                dctx.isCompressed = (!lowEnc.empty() && lowEnc != "identity");
                std::string lowCt = toLowerAscii(meta.contentType);
                if (lowCt.find("mpegurl") != std::string::npos || lowCt.find("x-mpegurl") != std::string::npos) {
                    dctx.hintPlaylist = true;
                }
                return true;
            },
            [&](const char* data, size_t len) -> bool {
                return bridgeWriteCallback(const_cast<char*>(data), 1, len, &dctx) == len;
            }
        );
        const uint64_t elapsedMs = (monotonicNowUs() - tStartUs) / 1000ULL;
        activeRequests_.fetch_sub(1, std::memory_order_relaxed);

        if (dr.statusCode > 0 && !dr.aborted) {
            if (dr.statusCode >= 400) {
                recordError("[DIR] #" + std::to_string(reqNum) + " HTTP " + std::to_string(dr.statusCode) + " (" + std::to_string(elapsedMs) + "ms)");
                finalizeOkResponse(dctx, dr.effectiveUrl.empty() ? targetUrl : dr.effectiveUrl);
            } else if (dr.ok) {
                recordLiveStatus("[DIR] #" + std::to_string(reqNum) + " " + (dctx.isPlaylist ? "pl" : "seg") +
                                 " " + std::to_string(dr.statusCode) + " (" + std::to_string(elapsedMs) + "ms)");
                finalizeOkResponse(dctx, dr.effectiveUrl.empty() ? targetUrl : dr.effectiveUrl);
            } else {
                recordError("[DIR] #" + std::to_string(reqNum) + " err " + dr.error + " (" + std::to_string(elapsedMs) + "ms)");
                if (!dctx.headersSent && !dctx.clientClosed) {
                    sendSimpleError(clientFd, 502, "Upstream Stream Error");
                }
            }
            ::close(clientFd);
            return;
        }
        if (dctx.headersSent || dctx.clientClosed || !running_.load() || generation_.load() != myGen) {
            ::close(clientFd);
            return;
        }
        // Transport/TLS error before sending any bytes -> automatic fallback once to libcurl below
        recordLiveStatus("[DIR]->[CURL] #" + std::to_string(reqNum) + " " + dr.error);
    }

    CURL* curl = static_cast<CURL*>(acquireCurl());
    if (!curl) {
        sendSimpleError(clientFd, 500, "Curl Init Failed");
        ::close(clientFd);
        return;
    }

    BridgeTransferCtx ctx;
    ctx.clientFd = clientFd;
    ctx.runningFlag = &running_;
    ctx.generationCounter = &generation_;
    ctx.myGeneration = myGen;
    ctx.isHeadRequest = (method == "HEAD");
    ctx.hintPlaylist = urlLooksLikeM3u8(targetUrl);

    struct curl_slist* reqHeaders = nullptr;
    reqHeaders = curl_slist_append(reqHeaders, "Accept: */*");
    if (!rangeHeader.empty()) {
        std::string rh = "Range: " + rangeHeader;
        reqHeaders = curl_slist_append(reqHeaders, rh.c_str());
    }

    char curlErrBuf[CURL_ERROR_SIZE]{};

    curl_easy_setopt(curl, CURLOPT_URL, targetUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, reqHeaders);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, curlErrBuf);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    // CRITICAL PS4 ABI FIX: PacBrew musl <netinet/tcp.h> defines Linux TCP_KEEPIDLE = 4,
    // which collides with PS4 FreeBSD 9 TCP_NOPUSH = 0x04! Enabling CURLOPT_TCP_KEEPALIVE
    // makes libcurl call setsockopt(fd, IPPROTO_TCP, 4, &60, 4), corking every <1460-byte
    // TLS ClientHello and every HLS segment HTTP GET until SSL connection timeout!
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 0L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl, CURLOPT_FORBID_REUSE, 0L);
    curl_easy_setopt(curl, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 131072L); // Proven 128 KB receive buffer on PS4
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 7L);   // Balanced connect timeout -> fast Proxy fallback
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 10L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, kBrowserUserAgent);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);

    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, bridgeHeaderCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, bridgeWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, bridgeProgressCallback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);

    if (ctx.isHeadRequest) {
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    }

    activeRequests_.fetch_add(1, std::memory_order_relaxed);
    recordLiveStatus("[CURL] #" + std::to_string(reqNum) + " GET " + kindTag + "...");

    const uint64_t tStartUs = monotonicNowUs();
    CURLcode res = curl_easy_perform(curl);
    const uint64_t elapsedMs = (monotonicNowUs() - tStartUs) / 1000ULL;
    activeRequests_.fetch_sub(1, std::memory_order_relaxed);

    char* effUrl = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effUrl);
    std::string effectiveUrl = (effUrl && effUrl[0]) ? std::string(effUrl) : targetUrl;

    if (res == CURLE_OK) {
        if (ctx.statusCode >= 400) {
            recordError("[CURL] #" + std::to_string(reqNum) + " HTTP " + std::to_string(ctx.statusCode) + " (" + std::to_string(elapsedMs) + "ms)");
        } else {
            recordLiveStatus("[CURL] #" + std::to_string(reqNum) + " " + (ctx.isPlaylist ? "pl" : "seg") +
                             " " + std::to_string(ctx.statusCode) + " (" + std::to_string(elapsedMs) + "ms)");
        }
        finalizeOkResponse(ctx, effectiveUrl);
    } else if (!ctx.headersSent && !ctx.clientClosed) {
        std::string detail = curlErrBuf[0] ? std::string(curlErrBuf) : std::string(curl_easy_strerror(res));
        recordError("[CURL] c" + std::to_string(static_cast<int>(res)) + " (" + std::to_string(elapsedMs) + "ms): " + detail);
        sendSimpleError(clientFd, 502, "Upstream Stream Error");
    }

    curl_slist_free_all(reqHeaders);
    // Keep clean completed connections in the pool for instant TLS/TCP reuse
    releaseCurl(curl, res == CURLE_OK && !ctx.clientClosed);
    ::close(clientFd);
}

} // namespace zonafilme
