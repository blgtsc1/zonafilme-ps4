#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace zonafilme {

struct Movie {
    std::string id;
    std::string title;
    std::string slug;
    int year = 0;
    std::vector<std::string> genres;
    std::string duration;
    std::string description;
    std::string cast;
    std::string posterUrl;
    std::string backdropUrl;
    std::string watchUrl;
    double rating = 0.0;
    std::string quality;
    bool hasSubtitle = false;
    bool isDubbed = false;
    std::string createdAtIso;
};

struct Episode {
    std::string id;
    int seasonNumber = 1;
    int episodeNumber = 1;
    std::string title;
    std::string watchUrl;
    std::string subtitleUrl;
    std::string duration;
};

struct Series {
    std::string id;
    std::string title;
    std::string slug;
    int year = 0;
    std::vector<std::string> genres;
    std::string description;
    std::string posterUrl;
    std::string backdropUrl;
    double rating = 0.0;
    std::vector<Episode> episodes;
};

struct SearchResult {
    std::string kind; // "movie" or "series"
    std::string slug;
    std::string title;
    int year = 0;
    double rating = 0.0;
    std::string posterUrl;
    std::vector<std::string> genres;
    bool hasSubtitle = false;
    int episodeCount = 0;
};

struct SubtitleInfo {
    bool found = false;
    std::string slug;
    std::string filename;
    std::string language;
    std::string url;
};

struct FavoriteItem {
    std::string kind; // "movie" or "series"
    std::string id;
    std::string slug;
    std::string title;
    int year = 0;
    double rating = 0.0;
    std::string posterUrl;
    int64_t addedAt = 0;
};

struct HistoryItem {
    std::string kind; // "movie" or "series"
    std::string id;
    std::string slug;
    std::string title;
    std::string posterUrl;
    std::string episodeId;
    int seasonNumber = 0;
    int episodeNumber = 0;
    std::string episodeTitle;
    double positionSec = 0.0;
    double durationSec = 0.0;
    int64_t updatedAt = 0;

    float progressRatio() const;
    bool isResumable() const;
};

enum class SubtitleSize {
    Small = 0,
    Medium = 1,
    Large = 2
};

struct AppSettings {
    bool defaultUseProxy = false;
    SubtitleSize subtitleSize = SubtitleSize::Medium;
    bool subtitlesEnabled = true;
};

struct MediaCard {
    std::string kind; // "movie" or "series"
    std::string id;
    std::string slug;
    std::string title;
    int year = 0;
    double rating = 0.0;
    std::string posterUrl;
    std::string quality;
    bool hasSubtitle = false;
    float progress = 0.0f; // 0..1 for Continue Watching / History
    std::string subtitleLabel; // e.g. "S01E03"
};

// Utility helpers for models
std::string formatDurationSeconds(double sec);
std::string formatRating(double rating);
std::string joinGenres(const std::vector<std::string>& genres, size_t maxItems = 3);
std::vector<int> extractSeasons(const Series& series);
std::vector<Episode> episodesForSeason(const Series& series, int seasonNumber);
const Episode* findNextEpisode(const Series& series, int currentSeason, int currentEpisode);

} // namespace zonafilme
