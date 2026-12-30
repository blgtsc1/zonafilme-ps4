#pragma once

#include "models.hpp"
#include <string>
#include <vector>

namespace zonafilme {

class ApiClient {
public:
    static constexpr const char* kBaseUrl = "https://zonafilme.com";

    bool fetchMoviesCatalog(std::vector<Movie>& outMovies, std::string* errorOut = nullptr) const;
    bool fetchSeriesCatalog(std::vector<Series>& outSeries, std::string* errorOut = nullptr) const;
    bool fetchSeriesBySlug(const std::string& slug, Series& outSeries, std::string* errorOut = nullptr) const;
    bool searchLive(const std::string& query, std::vector<SearchResult>& outResults, std::string* errorOut = nullptr) const;
    bool lookupMovieSubtitle(const std::string& slug, SubtitleInfo& outSub, std::string* errorOut = nullptr) const;
    bool downloadSubtitleText(const std::string& subtitleUrl, std::string& outContent, std::string* errorOut = nullptr) const;

    // Deep zonafilme.com live integration
    bool fetchLatestAnnouncement(std::string& outTitle, std::string& outMessage) const;
    void sendLiveStats(const std::string& action, const std::string& sessionId, const std::string& visitorId,
                       const std::string& slug = "", const std::string& title = "") const;
    void recordMovieView(const std::string& slug, const std::string& visitorId) const;

    static bool shouldPreferProxyForUrl(const std::string& watchUrl);
    static std::string normalizeZonaUrl(const std::string& rawUrl);
    static std::string buildHlsProxyUrl(const std::string& watchUrl);
};

} // namespace zonafilme
