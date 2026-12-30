#include "storage.hpp"

#include "mini_json.hpp"
#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

namespace zonafilme {

namespace {

bool makeDirIfNeeded(const std::string& path) {
    struct stat st{};
    if (::stat(path.c_str(), &st) == 0) {
        return S_ISDIR(st.st_mode);
    }
    return ::mkdir(path.c_str(), 0777) == 0;
}

} // namespace

Storage::Storage(const std::string& baseDir) : baseDir_(baseDir) {
    while (!baseDir_.empty() && baseDir_.back() == '/') {
        baseDir_.pop_back();
    }
}

bool Storage::ensureDirectories() const {
    bool okBase = makeDirIfNeeded(baseDir_);
    bool okCache = makeDirIfNeeded(cacheDir());
    return okBase && okCache;
}

std::string Storage::cacheDir() const {
    return baseDir_ + "/cache";
}

bool Storage::readTextFile(const std::string& path, std::string& out) const {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out = ss.str();
    return true;
}

bool Storage::writeTextFileAtomic(const std::string& path, const std::string& content) const {
    ensureDirectories();
    std::string tmpPath = path + ".tmp";
    std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.close();
    if (!ofs) {
        std::remove(tmpPath.c_str());
        return false;
    }
    std::remove(path.c_str());
    return std::rename(tmpPath.c_str(), path.c_str()) == 0;
}

std::vector<FavoriteItem> Storage::loadFavorites() const {
    std::vector<FavoriteItem> list;
    std::string raw;
    if (!readTextFile(baseDir_ + "/favorites.json", raw)) {
        return list;
    }
    JsonValue root;
    if (!parseJson(raw, root)) return list;

    const JsonValue& arr = root.isArray() ? root : root.get("favorites");
    if (!arr.isArray()) return list;

    list.reserve(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) {
        const JsonValue& it = arr.at(i);
        FavoriteItem f;
        f.kind = it.get("kind").asString("movie");
        f.id = it.get("id").asString();
        f.slug = it.get("slug").asString();
        f.title = it.get("title").asString();
        f.year = it.get("year").asInt(0);
        f.rating = it.get("rating").asDouble(0.0);
        f.posterUrl = it.get("posterUrl").asString();
        f.addedAt = it.get("addedAt").asInt64(0);
        if (!f.slug.empty()) {
            list.push_back(std::move(f));
        }
    }
    std::sort(list.begin(), list.end(), [](const FavoriteItem& a, const FavoriteItem& b) {
        return a.addedAt > b.addedAt;
    });
    return list;
}

bool Storage::saveFavorites(const std::vector<FavoriteItem>& items) const {
    JsonValue root = JsonValue::makeObject();
    JsonValue arr = JsonValue::makeArray();
    for (const auto& f : items) {
        JsonValue obj = JsonValue::makeObject();
        obj.set("kind", JsonValue(f.kind));
        obj.set("id", JsonValue(f.id));
        obj.set("slug", JsonValue(f.slug));
        obj.set("title", JsonValue(f.title));
        obj.set("year", JsonValue(f.year));
        obj.set("rating", JsonValue(f.rating));
        obj.set("posterUrl", JsonValue(f.posterUrl));
        obj.set("addedAt", JsonValue(f.addedAt));
        arr.push(std::move(obj));
    }
    root.set("favorites", std::move(arr));
    return writeTextFileAtomic(baseDir_ + "/favorites.json", root.stringify(true));
}

std::vector<HistoryItem> Storage::loadHistory() const {
    std::vector<HistoryItem> list;
    std::string raw;
    if (!readTextFile(baseDir_ + "/history.json", raw)) {
        return list;
    }
    JsonValue root;
    if (!parseJson(raw, root)) return list;

    const JsonValue& arr = root.isArray() ? root : root.get("history");
    if (!arr.isArray()) return list;

    list.reserve(arr.size());
    for (size_t i = 0; i < arr.size(); ++i) {
        const JsonValue& it = arr.at(i);
        HistoryItem h;
        h.kind = it.get("kind").asString("movie");
        h.id = it.get("id").asString();
        h.slug = it.get("slug").asString();
        h.title = it.get("title").asString();
        h.posterUrl = it.get("posterUrl").asString();
        h.episodeId = it.get("episodeId").asString();
        h.seasonNumber = it.get("seasonNumber").asInt(0);
        h.episodeNumber = it.get("episodeNumber").asInt(0);
        h.episodeTitle = it.get("episodeTitle").asString();
        h.positionSec = it.get("positionSec").asDouble(0.0);
        h.durationSec = it.get("durationSec").asDouble(0.0);
        h.updatedAt = it.get("updatedAt").asInt64(0);
        if (!h.slug.empty()) {
            list.push_back(std::move(h));
        }
    }
    std::sort(list.begin(), list.end(), [](const HistoryItem& a, const HistoryItem& b) {
        return a.updatedAt > b.updatedAt;
    });
    return list;
}

bool Storage::saveHistory(const std::vector<HistoryItem>& items) const {
    JsonValue root = JsonValue::makeObject();
    JsonValue arr = JsonValue::makeArray();
    for (const auto& h : items) {
        JsonValue obj = JsonValue::makeObject();
        obj.set("kind", JsonValue(h.kind));
        obj.set("id", JsonValue(h.id));
        obj.set("slug", JsonValue(h.slug));
        obj.set("title", JsonValue(h.title));
        obj.set("posterUrl", JsonValue(h.posterUrl));
        obj.set("episodeId", JsonValue(h.episodeId));
        obj.set("seasonNumber", JsonValue(h.seasonNumber));
        obj.set("episodeNumber", JsonValue(h.episodeNumber));
        obj.set("episodeTitle", JsonValue(h.episodeTitle));
        obj.set("positionSec", JsonValue(h.positionSec));
        obj.set("durationSec", JsonValue(h.durationSec));
        obj.set("updatedAt", JsonValue(h.updatedAt));
        arr.push(std::move(obj));
    }
    root.set("history", std::move(arr));
    return writeTextFileAtomic(baseDir_ + "/history.json", root.stringify(true));
}

AppSettings Storage::loadSettings() const {
    AppSettings s;
    std::string raw;
    if (!readTextFile(baseDir_ + "/settings.json", raw)) {
        return s;
    }
    JsonValue root;
    if (!parseJson(raw, root)) return s;

    s.defaultUseProxy = root.get("defaultUseProxy").asBool(false);
    int sz = root.get("subtitleSize").asInt(1);
    if (sz < 0) sz = 0;
    if (sz > 2) sz = 2;
    s.subtitleSize = static_cast<SubtitleSize>(sz);
    s.subtitlesEnabled = root.get("subtitlesEnabled").asBool(true);
    return s;
}

bool Storage::saveSettings(const AppSettings& settings) const {
    JsonValue root = JsonValue::makeObject();
    root.set("defaultUseProxy", JsonValue(settings.defaultUseProxy));
    root.set("subtitleSize", JsonValue(static_cast<int>(settings.subtitleSize)));
    root.set("subtitlesEnabled", JsonValue(settings.subtitlesEnabled));
    return writeTextFileAtomic(baseDir_ + "/settings.json", root.stringify(true));
}

size_t Storage::clearPosterCache() const {
    std::string dirPath = cacheDir();
    DIR* dir = ::opendir(dirPath.c_str());
    if (!dir) return 0;

    size_t removed = 0;
    struct dirent* entry = nullptr;
    while ((entry = ::readdir(dir)) != nullptr) {
        std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        std::string fullPath = dirPath + "/" + name;
        if (std::remove(fullPath.c_str()) == 0) {
            ++removed;
        }
    }
    ::closedir(dir);
    return removed;
}

} // namespace zonafilme
