#include "api_client.hpp"

#include "http_client.hpp"
#include "mini_json.hpp"
#include <algorithm>
#include <cctype>

namespace zonafilme {

namespace {

bool isEroticContent(const std::vector<std::string>& genres) {
    for (const std::string& raw : genres) {
        size_t start = 0;
        while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start]))) {
            ++start;
        }
        size_t end = raw.size();
        while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1]))) {
            --end;
        }
        std::string g;
        g.reserve(end - start);
        for (size_t i = start; i < end; ++i) {
            g.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i]))));
        }
        if (g.empty()) continue;
        if (g.find("erotic") != std::string::npos ||
            g.find("adult") != std::string::npos ||
            g.find("18+") != std::string::npos ||
            g.find("xxx") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string extractPrimaryWatchUrl(const std::string& raw) {
    if (raw.empty()) return "";
    std::string firstHttp;
    size_t pos = 0;
    while (pos <= raw.size()) {
        size_t bar = raw.find('|', pos);
        std::string seg = (bar == std::string::npos) ? raw.substr(pos) : raw.substr(pos, bar - pos);
        size_t s = 0;
        while (s < seg.size() && std::isspace(static_cast<unsigned char>(seg[s]))) ++s;
        size_t e = seg.size();
        while (e > s && std::isspace(static_cast<unsigned char>(seg[e - 1]))) --e;
        seg = seg.substr(s, e - s);
        if (!seg.empty()) {
            std::string normalized = ApiClient::normalizeZonaUrl(seg);
            std::string low = normalized;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.rfind("http://", 0) == 0 || low.rfind("https://", 0) == 0) {
                if (low.find(".m3u8") != std::string::npos || low.find(".mp4") != std::string::npos) {
                    return normalized;
                }
                if (firstHttp.empty()) firstHttp = normalized;
            }
        }
        if (bar == std::string::npos) break;
        pos = bar + 1;
    }
    return firstHttp;
}

std::vector<std::string> parseStringArray(const JsonValue& arr) {
    std::vector<std::string> out;
    if (!arr.isArray()) return out;
    out.reserve(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) {
        std::string s = arr.at(i).asString();
        if (!s.empty()) out.push_back(std::move(s));
    }
    return out;
}

Movie parseMovieJson(const JsonValue& obj) {
    Movie m;
    m.id = obj.get("id").asString();
    m.title = obj.get("title").asString();
    m.slug = obj.get("slug").asString();
    m.year = obj.get("year").asInt(0);
    m.genres = parseStringArray(obj.get("genres"));
    m.duration = obj.get("duration").asString();
    m.description = obj.get("description").asString();
    m.cast = obj.get("cast").asString();
    m.posterUrl = ApiClient::normalizeZonaUrl(obj.get("posterUrl").asString());
    m.backdropUrl = ApiClient::normalizeZonaUrl(obj.get("backdropUrl").asString());
    m.watchUrl = extractPrimaryWatchUrl(obj.get("watchUrl").asString());
    m.rating = obj.get("rating").asDouble(0.0);
    m.quality = obj.get("quality").asString("HD");
    m.hasSubtitle = obj.get("hasSubtitle").asBool(false);
    m.isDubbed = obj.get("isDubbed").asBool(false);
    m.createdAtIso = obj.get("createdAtIso").asString();
    return m;
}

Episode parseEpisodeJson(const JsonValue& obj) {
    Episode ep;
    ep.id = obj.get("id").asString();
    ep.seasonNumber = obj.get("seasonNumber").asInt(1);
    ep.episodeNumber = obj.get("episodeNumber").asInt(1);
    ep.title = obj.get("title").asString();
    ep.watchUrl = extractPrimaryWatchUrl(obj.get("watchUrl").asString());
    ep.subtitleUrl = ApiClient::normalizeZonaUrl(obj.get("subtitleUrl").asString());
    ep.duration = obj.get("duration").asString();
    return ep;
}

Series parseSeriesJson(const JsonValue& obj) {
    Series s;
    s.id = obj.get("id").asString();
    s.title = obj.get("title").asString();
    s.slug = obj.get("slug").asString();
    s.year = obj.get("year").asInt(0);
    s.genres = parseStringArray(obj.get("genres"));
    s.description = obj.get("description").asString();
    s.posterUrl = ApiClient::normalizeZonaUrl(obj.get("posterUrl").asString());
    s.backdropUrl = ApiClient::normalizeZonaUrl(obj.get("backdropUrl").asString());
    s.rating = obj.get("rating").asDouble(0.0);

    const JsonValue& eps = obj.get("episodes");
    if (eps.isArray()) {
        s.episodes.reserve(eps.size());
        for (size_t i = 0; i < eps.size(); ++i) {
            s.episodes.push_back(parseEpisodeJson(eps.at(i)));
        }
        std::sort(s.episodes.begin(), s.episodes.end(), [](const Episode& a, const Episode& b) {
            if (a.seasonNumber != b.seasonNumber) return a.seasonNumber < b.seasonNumber;
            return a.episodeNumber < b.episodeNumber;
        });
    }
    return s;
}

} // namespace

std::string ApiClient::normalizeZonaUrl(const std::string& rawUrl) {
    return HttpClient::resolveUrl(kBaseUrl, rawUrl);
}

bool ApiClient::shouldPreferProxyForUrl(const std::string& watchUrl) {
    if (watchUrl.empty()) return false;
    // Extract hostname matching zonafilme.com HlsVideoPlayer.tsx:shouldStartWithProxy
    size_t schemeEnd = watchUrl.find("://");
    size_t hostStart = (schemeEnd == std::string::npos) ? 0 : (schemeEnd + 3);
    size_t hostEnd = watchUrl.find_first_of(":/?#", hostStart);
    std::string host = watchUrl.substr(hostStart, (hostEnd == std::string::npos) ? std::string::npos : (hostEnd - hostStart));
    for (char& c : host) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (host.rfind("www.", 0) == 0) host = host.substr(4);

    if (host == "filmm.link" || (host.size() > 11 && host.rfind(".filmm.link") == host.size() - 11)) {
        return true;
    }
    // Match stf\d+.vip
    if (host.rfind("stf", 0) == 0 && host.size() > 7 && host.rfind(".vip") == host.size() - 4) {
        bool allDigits = true;
        for (size_t i = 3; i < host.size() - 4; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(host[i]))) {
                allDigits = false;
                break;
            }
        }
        if (allDigits) return true;
    }
    return false;
}

bool ApiClient::fetchLatestAnnouncement(std::string& outTitle, std::string& outMessage) const {
    outTitle.clear();
    outMessage.clear();
    HttpResponse resp = HttpClient::get(std::string(kBaseUrl) + "/api/announcements", 8);
    if (!resp.ok()) return false;

    JsonValue root;
    if (!parseJson(resp.body, root)) return false;

    const JsonValue& arr = root.get("announcements");
    if (!arr.isArray() || arr.size() == 0) return false;

    for (size_t i = 0; i < arr.size(); ++i) {
        const JsonValue& it = arr.at(i);
        if (!it.get("active").asBool(true)) continue;
        std::string title = it.get("title").asString();
        std::string msg = it.get("message").asString();
        if (!title.empty() || !msg.empty()) {
            outTitle = std::move(title);
            outMessage = std::move(msg);
            return true;
        }
    }
    return false;
}

void ApiClient::sendLiveStats(const std::string& action, const std::string& sessionId, const std::string& visitorId,
                              const std::string& slug, const std::string& title) const {
    JsonValue body = JsonValue::makeObject();
    body.set("action", JsonValue(action));
    body.set("sessionId", JsonValue(sessionId));
    body.set("visitorId", JsonValue(visitorId));
    if (!slug.empty()) body.set("slug", JsonValue(slug));
    if (!title.empty()) body.set("title", JsonValue(title));
    HttpClient::postJson(std::string(kBaseUrl) + "/api/live-stats", body.stringify(false), 5);
}

void ApiClient::recordMovieView(const std::string& slug, const std::string& visitorId) const {
    if (slug.empty()) return;
    JsonValue body = JsonValue::makeObject();
    body.set("action", JsonValue("view"));
    body.set("slug", JsonValue(slug));
    body.set("visitorId", JsonValue(visitorId));
    HttpClient::postJson(std::string(kBaseUrl) + "/api/movies/stats", body.stringify(false), 5);
}

std::string ApiClient::buildHlsProxyUrl(const std::string& watchUrl) {
    if (watchUrl.empty()) return "";
    return std::string(kBaseUrl) + "/api/hls-proxy?url=" + HttpClient::urlEncode(watchUrl);
}

bool ApiClient::fetchMoviesCatalog(std::vector<Movie>& outMovies, std::string* errorOut) const {
    HttpResponse resp = HttpClient::get(std::string(kBaseUrl) + "/api/movies/catalog", 15);
    if (!resp.ok()) {
        if (errorOut) *errorOut = "Eroare catalog filme: " + resp.error;
        return false;
    }

    JsonValue root;
    std::string parseErr;
    if (!parseJson(resp.body, root, &parseErr)) {
        if (errorOut) *errorOut = "JSON invalid catalog filme: " + parseErr;
        return false;
    }

    const JsonValue& arr = root.get("movies");
    if (!arr.isArray()) {
        if (errorOut) *errorOut = "Lipșește lista 'movies' din răspuns";
        return false;
    }

    outMovies.clear();
    outMovies.reserve(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) {
        Movie m = parseMovieJson(arr.at(i));
        if (!m.title.empty() && !m.slug.empty() && !isEroticContent(m.genres) && !m.watchUrl.empty()) {
            outMovies.push_back(std::move(m));
        }
    }
    return true;
}

bool ApiClient::fetchSeriesCatalog(std::vector<Series>& outSeries, std::string* errorOut) const {
    HttpResponse resp = HttpClient::get(std::string(kBaseUrl) + "/api/series", 15);
    if (!resp.ok()) {
        if (errorOut) *errorOut = "Eroare catalog seriale: " + resp.error;
        return false;
    }

    JsonValue root;
    std::string parseErr;
    if (!parseJson(resp.body, root, &parseErr)) {
        if (errorOut) *errorOut = "JSON invalid catalog seriale: " + parseErr;
        return false;
    }

    const JsonValue& arr = root.get("series");
    if (!arr.isArray()) {
        if (errorOut) *errorOut = "Lipșește lista 'series' din răspuns";
        return false;
    }

    outSeries.clear();
    outSeries.reserve(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) {
        Series s = parseSeriesJson(arr.at(i));
        if (!s.title.empty() && !s.slug.empty() && !isEroticContent(s.genres)) {
            outSeries.push_back(std::move(s));
        }
    }
    return true;
}

bool ApiClient::fetchSeriesBySlug(const std::string& slug, Series& outSeries, std::string* errorOut) const {
    std::string url = std::string(kBaseUrl) + "/api/series?slug=" + HttpClient::urlEncode(slug);
    HttpResponse resp = HttpClient::get(url, 12);
    if (!resp.ok()) {
        if (errorOut) *errorOut = "Eroare detalii serial: " + resp.error;
        return false;
    }

    JsonValue root;
    std::string parseErr;
    if (!parseJson(resp.body, root, &parseErr)) {
        if (errorOut) *errorOut = "JSON invalid serial: " + parseErr;
        return false;
    }

    const JsonValue& arr = root.get("series");
    if (arr.isArray() && arr.size() > 0) {
        Series candidate = parseSeriesJson(arr.at(0));
        if (isEroticContent(candidate.genres)) {
            if (errorOut) *errorOut = "Conținut restricționat pe PS4";
            return false;
        }
        outSeries = std::move(candidate);
        return true;
    }
    if (root.has("slug")) {
        Series candidate = parseSeriesJson(root);
        if (isEroticContent(candidate.genres)) {
            if (errorOut) *errorOut = "Conținut restricționat pe PS4";
            return false;
        }
        outSeries = std::move(candidate);
        return true;
    }
    if (errorOut) *errorOut = "Serialul nu a fost găsit";
    return false;
}

bool ApiClient::searchLive(const std::string& query, std::vector<SearchResult>& outResults, std::string* errorOut) const {
    std::string url = std::string(kBaseUrl) + "/api/movies/search?q=" + HttpClient::urlEncode(query);
    HttpResponse resp = HttpClient::get(url, 10);
    if (!resp.ok()) {
        if (errorOut) *errorOut = "Eroare căutare: " + resp.error;
        return false;
    }

    JsonValue root;
    std::string parseErr;
    if (!parseJson(resp.body, root, &parseErr)) {
        if (errorOut) *errorOut = "JSON invalid căutare: " + parseErr;
        return false;
    }

    const JsonValue& arr = root.get("results");
    if (!arr.isArray()) {
        outResults.clear();
        return true;
    }

    outResults.clear();
    outResults.reserve(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) {
        const JsonValue& it = arr.at(i);
        SearchResult r;
        r.kind = it.get("kind").asString("movie");
        r.slug = it.get("slug").asString();
        r.title = it.get("title").asString();
        r.year = it.get("year").asInt(0);
        r.rating = it.get("rating").asDouble(0.0);
        r.posterUrl = normalizeZonaUrl(it.get("posterUrl").asString());
        r.genres = parseStringArray(it.get("genres"));
        r.hasSubtitle = it.get("hasSubtitle").asBool(false);
        r.episodeCount = it.get("episodeCount").asInt(0);
        if (!r.slug.empty() && !r.title.empty() && !isEroticContent(r.genres)) {
            outResults.push_back(std::move(r));
        }
    }
    return true;
}

bool ApiClient::lookupMovieSubtitle(const std::string& slug, SubtitleInfo& outSub, std::string* errorOut) const {
    outSub = SubtitleInfo{};
    std::string url = std::string(kBaseUrl) + "/api/subtitles/lookup?slug=" + HttpClient::urlEncode(slug);
    HttpResponse resp = HttpClient::get(url, 10);
    if (!resp.ok()) {
        if (errorOut) *errorOut = "Eroare căutare subtitrare: " + resp.error;
        return false;
    }

    JsonValue root;
    std::string parseErr;
    if (!parseJson(resp.body, root, &parseErr)) {
        if (errorOut) *errorOut = "JSON invalid subtitrare: " + parseErr;
        return false;
    }

    outSub.found = root.get("found").asBool(false);
    if (!outSub.found) return true;

    const JsonValue& sub = root.get("subtitle");
    if (sub.isObject()) {
        outSub.slug = sub.get("slug").asString(slug);
        outSub.filename = sub.get("filename").asString();
        outSub.language = sub.get("language").asString("ro");
        outSub.url = normalizeZonaUrl(sub.get("url").asString());
    }
    return true;
}

bool ApiClient::downloadSubtitleText(const std::string& subtitleUrl, std::string& outContent, std::string* errorOut) const {
    std::string fullUrl = normalizeZonaUrl(subtitleUrl);
    if (fullUrl.empty()) {
        if (errorOut) *errorOut = "URL subtitrare gol";
        return false;
    }
    HttpResponse resp = HttpClient::get(fullUrl, 10);
    if (!resp.ok()) {
        if (errorOut) *errorOut = "Descărcare subtitrare eșuată: " + resp.error;
        return false;
    }
    outContent = std::move(resp.body);
    return !outContent.empty();
}

} // namespace zonafilme
