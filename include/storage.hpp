#pragma once

#include "models.hpp"
#include <string>
#include <vector>

namespace zonafilme {

class Storage {
public:
    explicit Storage(const std::string& baseDir);

    bool ensureDirectories() const;
    std::string cacheDir() const;

    std::vector<FavoriteItem> loadFavorites() const;
    bool saveFavorites(const std::vector<FavoriteItem>& items) const;

    std::vector<HistoryItem> loadHistory() const;
    bool saveHistory(const std::vector<HistoryItem>& items) const;

    AppSettings loadSettings() const;
    bool saveSettings(const AppSettings& settings) const;

    size_t clearPosterCache() const;

private:
    bool readTextFile(const std::string& path, std::string& out) const;
    bool writeTextFileAtomic(const std::string& path, const std::string& content) const;

    std::string baseDir_;
};

} // namespace zonafilme
