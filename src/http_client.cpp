#include "http_client.hpp"
#include "direct_http_engine.hpp"

#include <curl/curl.h>
#include <cstdio>
#include <fstream>
#include <sys/stat.h>

#if defined(__PS4__) || defined(__ORBIS__)
extern "C" const int* mbedtls_ssl_list_ciphersuites(void);
#endif

namespace zonafilme {

namespace {

constexpr const char* kBrowserUa =
    "Mozilla/5.0 (PlayStation 4 11.00) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";

std::string gCaCertPath = "/app0/assets/cacert.pem";
bool gCaCertExists = false;

bool fileExists(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

size_t writeStringCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    auto* str = static_cast<std::string*>(userp);
    str->append(static_cast<const char*>(contents), total);
    return total;
}

size_t writeBytesCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    auto* vec = static_cast<std::vector<uint8_t>*>(userp);
    const auto* ptr = static_cast<const uint8_t*>(contents);
    vec->insert(vec->end(), ptr, ptr + total);
    return total;
}

void applyCommonCurlOpts(CURL* curl, const std::string& url, long timeoutSec) {
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    // CRITICAL PS4 ABI FIX: PacBrew musl TCP_KEEPIDLE=4 collides with PS4 FreeBSD TCP_NOPUSH=4.
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 0L);
    curl_easy_setopt(curl, CURLOPT_TCP_NODELAY, 1L);
    curl_easy_setopt(curl, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ZonaFilme-PS4/1.0 (PlayStation 4; OpenOrbis)");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSec);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

#if defined(__PS4__) || defined(__ORBIS__)
    // Match proven SilTV PS4 libcurl fallback behavior (avoid CA path failures on PS4).
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
#else
    if (gCaCertExists) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, gCaCertPath.c_str());
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }
#endif
}

} // namespace

bool HttpClient::globalInit(const std::string& caCertPath) {
    gCaCertPath = caCertPath;
    gCaCertExists = fileExists(gCaCertPath);
    CURLcode rc = curl_global_init(CURL_GLOBAL_DEFAULT);
    DirectHttpEngine::globalInit();
#if defined(__PS4__) || defined(__ORBIS__)
    (void)mbedtls_ssl_list_ciphersuites();
#endif
    return rc == CURLE_OK;
}

void HttpClient::globalCleanup() {
    DirectHttpEngine::globalCleanup();
    curl_global_cleanup();
}

const std::string& HttpClient::caCertPath() {
    return gCaCertPath;
}

HttpResponse HttpClient::get(const std::string& url, long timeoutSec) {
    HttpResponse resp;

    if (useDirectEngine()) {
        std::vector<DirectHttpHeader> hdrs;
        hdrs.push_back({"User-Agent", kBrowserUa});
        DirectHttpResult dr = DirectHttpEngine::request(
            "GET", url, hdrs, "", static_cast<int>(timeoutSec), true, 16 * 1024 * 1024,
            DirectAbortGroup::None, nullptr
        );
        if (dr.statusCode > 0) {
            resp.statusCode = dr.statusCode;
            resp.body = std::move(dr.body);
            if (!dr.ok) resp.error = dr.error;
            return resp;
        }
        // Transport/TLS error -> automatic single fallback to libcurl
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "Nu s-a putut inițializa libcurl";
        return resp;
    }

    applyCommonCurlOpts(curl, url, timeoutSec);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeStringCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        resp.error = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
        if (resp.statusCode < 200 || resp.statusCode >= 300) {
            resp.error = "HTTP " + std::to_string(resp.statusCode);
        }
    }

    curl_easy_cleanup(curl);
    return resp;
}

HttpResponse HttpClient::postJson(const std::string& url, const std::string& jsonBody, long timeoutSec) {
    HttpResponse resp;

    if (useDirectEngine()) {
        std::vector<DirectHttpHeader> hdrs;
        hdrs.push_back({"User-Agent", kBrowserUa});
        hdrs.push_back({"Content-Type", "application/json"});
        hdrs.push_back({"Accept", "application/json"});
        DirectHttpResult dr = DirectHttpEngine::request(
            "POST", url, hdrs, jsonBody, static_cast<int>(timeoutSec), true, 64 * 1024,
            DirectAbortGroup::None, nullptr
        );
        if (dr.statusCode > 0) {
            resp.statusCode = dr.statusCode;
            resp.body = std::move(dr.body);
            if (!dr.ok) resp.error = dr.error;
            return resp;
        }
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "Nu s-a putut inițializa libcurl";
        return resp;
    }

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json");

    applyCommonCurlOpts(curl, url, timeoutSec);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonBody.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(jsonBody.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeStringCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        resp.error = curl_easy_strerror(res);
    } else {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.statusCode);
        if (resp.statusCode < 200 || resp.statusCode >= 300) {
            resp.error = "HTTP " + std::to_string(resp.statusCode);
        }
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return resp;
}

bool HttpClient::downloadBytes(const std::string& url, std::vector<uint8_t>& outBytes, long timeoutSec, std::string* errOut) {
    outBytes.clear();

    if (useDirectEngine()) {
        std::vector<DirectHttpHeader> hdrs;
        hdrs.push_back({"User-Agent", kBrowserUa});
        DirectHttpResult dr = DirectHttpEngine::request(
            "GET", url, hdrs, "", static_cast<int>(timeoutSec), true, 8 * 1024 * 1024,
            DirectAbortGroup::Image, nullptr
        );
        if (dr.ok && !dr.body.empty()) {
            const auto* p = reinterpret_cast<const uint8_t*>(dr.body.data());
            outBytes.assign(p, p + dr.body.size());
            return true;
        }
        if (dr.statusCode >= 400) {
            if (errOut) *errOut = "HTTP " + std::to_string(dr.statusCode);
            return false;
        }
        // Transport/TLS error -> automatic single fallback to libcurl
    }

    CURL* curl = curl_easy_init();
    if (!curl) {
        if (errOut) *errOut = "Nu s-a putut inițializa libcurl";
        return false;
    }

    applyCommonCurlOpts(curl, url, timeoutSec);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeBytesCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &outBytes);

    CURLcode res = curl_easy_perform(curl);
    long statusCode = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &statusCode);
    }
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        if (errOut) *errOut = curl_easy_strerror(res);
        outBytes.clear();
        return false;
    }
    if (statusCode < 200 || statusCode >= 300) {
        if (errOut) *errOut = "HTTP " + std::to_string(statusCode);
        outBytes.clear();
        return false;
    }
    return !outBytes.empty();
}

bool HttpClient::downloadToFile(const std::string& url, const std::string& destPath, long timeoutSec, std::string* errOut) {
    std::vector<uint8_t> bytes;
    if (!downloadBytes(url, bytes, timeoutSec, errOut)) {
        return false;
    }
    std::string tmpPath = destPath + ".tmp";
    std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errOut) *errOut = "Nu s-a putut deschide fișierul pentru scriere";
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ofs.close();
    if (!ofs) {
        std::remove(tmpPath.c_str());
        if (errOut) *errOut = "Eroare la scrierea fișierului descărcat";
        return false;
    }
    std::rename(tmpPath.c_str(), destPath.c_str());
    return true;
}

std::string HttpClient::urlEncode(const std::string& value) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 2);
    for (unsigned char c : value) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string HttpClient::urlDecode(const std::string& value) {
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    std::string out;
    out.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            int hi = hexVal(value[i + 1]);
            int lo = hexVal(value[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(value[i]);
    }
    return out;
}

bool HttpClient::useDirectEngine() {
#if defined(__PS4__) || defined(__ORBIS__)
    return true;
#else
    return false;
#endif
}

std::string HttpClient::resolveUrl(const std::string& baseUrl, const std::string& pathOrUrl) {
    if (pathOrUrl.empty()) return "";
    if (pathOrUrl.rfind("http://", 0) == 0 || pathOrUrl.rfind("https://", 0) == 0) {
        return pathOrUrl;
    }
    if (pathOrUrl.rfind("//", 0) == 0) {
        return "https:" + pathOrUrl;
    }
    if (pathOrUrl[0] == '/') {
        return baseUrl + pathOrUrl;
    }
    return baseUrl + "/" + pathOrUrl;
}

} // namespace zonafilme
