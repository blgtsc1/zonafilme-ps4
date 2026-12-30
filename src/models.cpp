#include "models.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace zonafilme {

float HistoryItem::progressRatio() const {
    if (durationSec <= 1.0) return 0.0f;
    double r = positionSec / durationSec;
    if (r < 0.0) r = 0.0;
    if (r > 1.0) r = 1.0;
    return static_cast<float>(r);
}

bool HistoryItem::isResumable() const {
    if (positionSec <= 30.0) return false;
    if (durationSec > 1.0 && (positionSec / durationSec) >= 0.95) return false;
    return true;
}

std::string formatDurationSeconds(double sec) {
    if (sec < 0.0 || std::isnan(sec) || std::isinf(sec)) {
        sec = 0.0;
    }
    int total = static_cast<int>(sec);
    int hours = total / 3600;
    int minutes = (total % 3600) / 60;
    int seconds = total % 60;
    char buf[32];
    if (hours > 0) {
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", hours, minutes, seconds);
    } else {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", minutes, seconds);
    }
    return std::string(buf);
}

std::string formatRating(double rating) {
    if (rating <= 0.0) return "N/A";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.1f", rating);
    return std::string(buf);
}

std::string joinGenres(const std::vector<std::string>& genres, size_t maxItems) {
    std::string out;
    size_t limit = std::min(genres.size(), maxItems);
    for (size_t i = 0; i < limit; ++i) {
        if (i > 0) out += " • ";
        out += genres[i];
    }
    return out;
}

std::vector<int> extractSeasons(const Series& series) {
    std::set<int> uniq;
    for (const auto& ep : series.episodes) {
        uniq.insert(ep.seasonNumber > 0 ? ep.seasonNumber : 1);
    }
    if (uniq.empty()) {
        return {1};
    }
    return std::vector<int>(uniq.begin(), uniq.end());
}

std::vector<Episode> episodesForSeason(const Series& series, int seasonNumber) {
    std::vector<Episode> list;
    for (const auto& ep : series.episodes) {
        int s = ep.seasonNumber > 0 ? ep.seasonNumber : 1;
        if (s == seasonNumber) {
            list.push_back(ep);
        }
    }
    std::sort(list.begin(), list.end(), [](const Episode& a, const Episode& b) {
        return a.episodeNumber < b.episodeNumber;
    });
    return list;
}

const Episode* findNextEpisode(const Series& series, int currentSeason, int currentEpisode) {
    const Episode* best = nullptr;
    for (const auto& ep : series.episodes) {
        int s = ep.seasonNumber > 0 ? ep.seasonNumber : 1;
        bool isAfter = (s > currentSeason) || (s == currentSeason && ep.episodeNumber > currentEpisode);
        if (!isAfter) continue;
        if (!best) {
            best = &ep;
        } else {
            int bs = best->seasonNumber > 0 ? best->seasonNumber : 1;
            if (s < bs || (s == bs && ep.episodeNumber < best->episodeNumber)) {
                best = &ep;
            }
        }
    }
    return best;
}

} // namespace zonafilme
