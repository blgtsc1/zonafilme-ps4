#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace zonafilme {

enum class DirectAbortGroup {
    None = 0,
    Image = 1,
    Stream = 2
};

struct DirectHttpHeader {
    std::string name;
    std::string value;
};

struct DirectHttpResult {
    bool ok = false;
    bool aborted = false;
    long statusCode = 0;
    std::string effectiveUrl;
    std::string body;
    std::string error;
};

struct DirectStreamMeta {
    long statusCode = 0;
    int64_t contentLength = -1;
    std::string contentType;
    std::string contentRange;
    std::string acceptRanges;
    std::string contentEncoding;
    std::string effectiveUrl;
};

class DirectHttpEngine {
public:
    static void globalInit();
    static void globalCleanup();
    static void abortGroup(DirectAbortGroup group);

    static DirectHttpResult request(
        const std::string& method,
        const std::string& url,
        const std::vector<DirectHttpHeader>& headers,
        const std::string& postBody,
        int timeoutSec,
        bool allowGzip,
        size_t maxBytes,
        DirectAbortGroup abortGroup,
        const std::atomic<bool>* cancelFlag
    );

    static DirectHttpResult streamRequest(
        const std::string& method,
        const std::string& url,
        const std::vector<DirectHttpHeader>& headers,
        int connectTimeoutSec,
        int recvTimeoutSec,
        DirectAbortGroup abortGroup,
        const std::atomic<bool>* cancelFlag,
        const std::function<bool(const DirectStreamMeta&)>& onHeaders,
        const std::function<bool(const char*, size_t)>& onData
    );
};

} // namespace zonafilme
