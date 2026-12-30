#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zonafilme {

struct HttpResponse {
    long statusCode = 0;
    std::string body;
    std::string error;
    bool ok() const { return error.empty() && statusCode >= 200 && statusCode < 300; }
};

class HttpClient {
public:
    static bool globalInit(const std::string& caCertPath);
    static void globalCleanup();
    static const std::string& caCertPath();

    static HttpResponse get(const std::string& url, long timeoutSec = 12);
    static HttpResponse postJson(const std::string& url, const std::string& jsonBody, long timeoutSec = 5);
    static bool downloadBytes(const std::string& url, std::vector<uint8_t>& outBytes, long timeoutSec = 15, std::string* errOut = nullptr);
    static bool downloadToFile(const std::string& url, const std::string& destPath, long timeoutSec = 15, std::string* errOut = nullptr);

    static std::string urlEncode(const std::string& value);
    static std::string urlDecode(const std::string& value);
    static bool useDirectEngine();
    static std::string resolveUrl(const std::string& baseUrl, const std::string& pathOrUrl);
};

} // namespace zonafilme
