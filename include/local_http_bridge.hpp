#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace zonafilme {

// Lightweight in-process localhost HTTP/1.1 -> HTTPS/HTTP streaming bridge powered
// by libcurl + mbedtls with connection pooling and smart HLS master variant selection.
// Enables FFmpeg (built without ff_https_protocol on PS4) to play HTTPS Live TV HLS
// (.m3u8), HTTPS VOD (MP4/MKV with Range seeking), gzipped playlists, and
// https://zonafilme.com/api/hls-proxy streams smoothly with minimal TLS handshake overhead.
class LocalHttpBridge {
public:
    LocalHttpBridge();
    ~LocalHttpBridge();

    bool start();
    void stop();

    // Abort any in-flight upstream transfers immediately (e.g. when switching channels)
    void cancelActiveStreams();

    bool isRunning() const { return running_.load() && port_ != 0; }
    uint16_t port() const { return port_; }

    // Wrap an http:// or https:// URL as http://127.0.0.1:<port>/s<ext>?u=<encoded>
    std::string wrapUrl(const std::string& targetUrl) const;

    // Last upstream HTTP/curl error & live request status for on-screen diagnostics
    std::string lastError() const;
    std::string liveStatus() const;
    void clearLastError();

private:
    int listenFd_ = -1;
    uint16_t port_ = 0;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> generation_{1};
    std::atomic<uint32_t> sessionReqCount_{0};
    std::atomic<int> activeRequests_{0};
    std::thread acceptThread_;

    mutable std::mutex errMutex_;
    std::string lastError_;
    std::string liveStatus_;
    void recordError(const std::string& msg);
    void recordLiveStatus(const std::string& msg);

    // Reusable libcurl easy handles for DNS + TCP + TLS session keep-alive across HLS segments
    std::mutex curlPoolMutex_;
    std::vector<void*> curlPool_;

    void* acquireCurl();
    void releaseCurl(void* handle, bool reusable);
    void clearCurlPool();

    void acceptLoop();
    void handleClient(int clientFd, uint64_t myGen);

    std::string rewriteHlsPlaylist(const std::string& content, const std::string& baseUrl) const;
    static std::string selectOptimalMasterVariant(const std::string& content);
    static std::string resolveRelativeUrl(const std::string& baseUrl, const std::string& rel);
    static std::string extractExtensionHint(const std::string& url);
};

} // namespace zonafilme
