#include "app.hpp"

#include "ps4_clock.hpp"
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <set>

#if defined(__PS4__) || defined(__ORBIS__)
#include <orbis/libkernel.h>
#endif

namespace zonafilme {

namespace {

void appBootLog(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    std::fprintf(stderr, "[ZonaFilme] %s\n", buf);
#if defined(__PS4__) || defined(__ORBIS__)
    char dbg[1100];
    std::snprintf(dbg, sizeof(dbg), "[ZonaFilme] %s\n", buf);
    sceKernelDebugOutText(0, dbg);

    FILE* f = std::fopen("/data/zonafilme/boot.log", "a");
    if (f) {
        std::fprintf(f, "[ZonaFilme] %s\n", buf);
        std::fclose(f);
    }
#endif
}

constexpr int kPosterW = 220;
constexpr int kPosterH = 330;
constexpr int kGridGapX = 36;
constexpr int kGridGapY = 34;

// Virtual keyboard layout (5 rows x 10 cols) with Romanian diacritics
const std::vector<std::vector<std::string>> kKeyboardRows = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
    {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"},
    {"A", "S", "D", "F", "G", "H", "J", "K", "L", "Ă"},
    {"Z", "X", "C", "V", "B", "N", "M", "Â", "Î", "Ș"},
    {"Ț", "SPAȚIU", "ȘTERGE", "GOLEȘTE", "CAUTĂ"}
};

std::string toLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

void popLastUtf8Char(std::string& s) {
    if (s.empty()) return;
    do {
        s.pop_back();
    } while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
}

std::string formatSeasonEp(int s, int e) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "S%02dE%02d", s > 0 ? s : 1, e > 0 ? e : 1);
    return std::string(buf);
}

} // namespace

App::App(const std::string& dataDir, const std::string& assetsDir)
    : dataDir_(dataDir),
      assetsDir_(assetsDir),
      storage_(dataDir),
      imageCache_(dataDir + "/cache", 96) {}

App::~App() {
    shutdown();
}

bool App::init() {
    appBootLog("App::init -> storage");
    storage_.ensureDirectories();
    favorites_ = storage_.loadFavorites();
    history_ = storage_.loadHistory();
    settings_ = storage_.loadSettings();

#if defined(__PS4__) || defined(__ORBIS__)
    const Uint32 sdlInitFlags =
        SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER | SDL_INIT_NOPARACHUTE;
#else
    const Uint32 sdlInitFlags =
        SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER;
#endif
    appBootLog("SDL_Init(0x%08x)", sdlInitFlags);
    if (SDL_Init(sdlInitFlags) != 0) {
        appBootLog("SDL_Init FAILED: %s", SDL_GetError());
        return false;
    }

#if defined(__PS4__) || defined(__ORBIS__)
    // Initialize audio subsystem non-fatally so UI still opens even if audio init fails
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        appBootLog("SDL_InitSubSystem(AUDIO) warning: %s", SDL_GetError());
    } else {
        appBootLog("SDL_InitSubSystem(AUDIO) OK");
    }
    SDL_ShowCursor(SDL_DISABLE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
#endif

    appBootLog("TTF_Init");
    if (TTF_Init() != 0) {
        appBootLog("TTF_Init FAILED: %s", TTF_GetError());
        return false;
    }
    appBootLog("IMG_Init");
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP);

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");

#if defined(__PS4__) || defined(__ORBIS__)
    Uint32 winFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN;
#else
    Uint32 winFlags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
#endif
    appBootLog("SDL_CreateWindow(1920x1080)");
    window_ = SDL_CreateWindow(
        "ZonaFilme PS4",
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        UiRenderer::kScreenW,
        UiRenderer::kScreenH,
        winFlags
    );
    if (!window_) {
        appBootLog("SDL_CreateWindow FAILED: %s", SDL_GetError());
        return false;
    }

    appBootLog("SDL_CreateRenderer(ACCELERATED|PRESENTVSYNC)");
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer_) {
        appBootLog("Accelerated renderer failed (%s), trying software fallback", SDL_GetError());
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) {
        appBootLog("SDL_CreateRenderer FAILED: %s", SDL_GetError());
        return false;
    }

    {
        SDL_RendererInfo rinfo{};
        if (SDL_GetRendererInfo(renderer_, &rinfo) == 0) {
            appBootLog("Active renderer: %s (flags=0x%x)", rinfo.name ? rinfo.name : "?", rinfo.flags);
        }
    }

#if !defined(__PS4__) && !defined(__ORBIS__)
    SDL_RenderSetLogicalSize(renderer_, UiRenderer::kScreenW, UiRenderer::kScreenH);
#endif

    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            controller_ = SDL_GameControllerOpen(i);
            if (controller_) break;
        }
    }

    std::string fontReg = assetsDir_ + "/font.ttf";
    std::string fontBold = assetsDir_ + "/font_bold.ttf";
    bool uiOk = ui_.init(renderer_, fontReg, fontBold);
    appBootLog("ui_.init -> %s (%s)", uiOk ? "OK" : "FAILED", fontReg.c_str());

    appBootLog("player_.init");
    player_.init();

    ensureVisitorIdentity();
    startBgWorker();
    {
        std::string sid = sessionId_;
        std::string vid = visitorId_;
        enqueueBgTask([this, sid, vid]() {
            api_.sendLiveStats("presence", sid, vid);
        });
    }

    appBootLog("imageCache_.start");
    imageCache_.start();

    appBootLog("startCatalogReload");
    startCatalogReload();
    running_ = true;
    return true;
}

void App::ensureVisitorIdentity() {
    std::string idPath = dataDir_ + "/visitor.id";
    {
        std::ifstream ifs(idPath);
        if (ifs.is_open()) {
            std::getline(ifs, visitorId_);
        }
    }
    if (visitorId_.size() < 8) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "ps4-%llx-%llx",
                      static_cast<unsigned long long>(nowUnixSec()),
                      static_cast<unsigned long long>(monotonicNowUs()));
        visitorId_ = buf;
        std::ofstream ofs(idPath, std::ios::trunc);
        if (ofs.is_open()) ofs << visitorId_;
    }
    char sbuf[64];
    std::snprintf(sbuf, sizeof(sbuf), "s-%s-%llx",
                  visitorId_.c_str(),
                  static_cast<unsigned long long>(monotonicNowUs()));
    sessionId_ = sbuf;
}

void App::startBgWorker() {
    bgStop_.store(false);
    bgWorker_ = std::thread([this]() {
        while (!bgStop_.load(std::memory_order_relaxed)) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(bgMutex_);
                bgCv_.wait_for(lock, std::chrono::milliseconds(100), [this]() {
                    return bgStop_.load(std::memory_order_relaxed) || !bgQueue_.empty();
                });
                if (bgStop_.load(std::memory_order_relaxed)) break;
                if (bgQueue_.empty()) continue;
                task = std::move(bgQueue_.front());
                bgQueue_.pop_front();
            }
            if (task) task();
        }
    });
}

void App::enqueueBgTask(std::function<void()> task) {
    if (!task || bgStop_.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard<std::mutex> lock(bgMutex_);
        if (bgQueue_.size() >= 32) {
            bgQueue_.pop_front();
        }
        bgQueue_.push_back(std::move(task));
    }
    bgCv_.notify_one();
}

void App::stopBgWorker() {
    bgStop_.store(true);
    bgCv_.notify_all();
    if (bgWorker_.joinable()) {
        bgWorker_.join();
    }
    std::lock_guard<std::mutex> lock(bgMutex_);
    bgQueue_.clear();
}

void App::shutdown() {
    running_ = false;
    imageCache_.setPaused(false);
    player_.stop();

    stopBgWorker();
    if (catalogThread_.joinable()) catalogThread_.join();
    if (searchThread_.joinable()) searchThread_.join();
    if (detailThread_.joinable()) detailThread_.join();

    imageCache_.stop();
    imageCache_.clearMemory();
    ui_.shutdown();

    if (controller_) {
        SDL_GameControllerClose(controller_);
        controller_ = nullptr;
    }
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }

    IMG_Quit();
    TTF_Quit();
    SDL_Quit();
}

void App::run() {
    while (running_) {
        pollEvents();
        updateAnalogAndRepeat();

        // Sync completed background fetches onto main thread
        bool shouldRebuild = false;
        {
            std::lock_guard<std::mutex> lock(dataMutex_);
            if (catalogDirty_) {
                catalogDirty_ = false;
                if (pendingMoviesOk_) {
                    movies_ = std::move(pendingMovies_);
                    pendingMoviesOk_ = false;
                }
                if (pendingSeriesOk_) {
                    seriesList_ = std::move(pendingSeries_);
                    pendingSeriesOk_ = false;
                }
                catalogStatus_ = std::move(pendingCatalogStatus_);
                pendingCatalogStatus_.clear();
                if (!pendingAnnouncementTitle_.empty() || !pendingAnnouncementMsg_.empty()) {
                    activeAnnouncementTitle_ = std::move(pendingAnnouncementTitle_);
                    activeAnnouncementMsg_ = std::move(pendingAnnouncementMsg_);
                    pendingAnnouncementTitle_.clear();
                    pendingAnnouncementMsg_.clear();
                }
                shouldRebuild = true;
            }
        }
        if (shouldRebuild) {
            rebuildDerivedLists();
        }
        {
            std::lock_guard<std::mutex> lock(searchMutex_);
            if (searchDirty_) {
                searchDirty_ = false;
                searchResults_ = std::move(pendingSearchResults_);
                searchResultIndex_ = 0;
                searchScrollRow_ = 0;
            }
        }
        {
            std::lock_guard<std::mutex> lock(detailMutex_);
            if (detailSeriesPending_) {
                detailSeriesPending_ = false;
                if (activeSeries_.slug == pendingSeriesDetail_.slug && !pendingSeriesDetail_.episodes.empty()) {
                    activeSeries_ = pendingSeriesDetail_;
                    activeSeasons_ = extractSeasons(activeSeries_);
                    selectedSeasonIdx_ = activeSeasons_.empty()
                        ? 0
                        : std::min(selectedSeasonIdx_, static_cast<int>(activeSeasons_.size()) - 1);
                    selectedEpisodeIdx_ = 0;
                    episodeScrollOffset_ = 0;
                }
            }
        }

        if (screen_ == ScreenMode::Player) {
            updatePlayerOsdLifecycle();
        } else {
            imageCache_.pumpUploads(renderer_, 2);
        }

        renderFrame();
        SDL_RenderPresent(renderer_);
    }
}

void App::showToast(const std::string& msg, uint64_t durationMs) {
    toastMsg_ = msg;
    toastUntilMs_ = nowMs() + durationMs;
}

void App::startCatalogReload() {
    if (catalogLoading_.exchange(true)) return;
    if (catalogThread_.joinable()) catalogThread_.join();
    catalogStatus_ = "Se încarcă catalogul live zonafilme.com...";

    catalogThread_ = std::thread([this]() {
        std::vector<Movie> fetchedMovies;
        std::vector<Series> fetchedSeries;
        std::string errM, errS;

        bool okM = api_.fetchMoviesCatalog(fetchedMovies, &errM);
        bool okS = api_.fetchSeriesCatalog(fetchedSeries, &errS);
        std::string annTitle, annMsg;
        bool okAnn = api_.fetchLatestAnnouncement(annTitle, annMsg);

        {
            std::lock_guard<std::mutex> lock(dataMutex_);
            pendingMoviesOk_ = okM;
            pendingSeriesOk_ = okS;
            if (okM) pendingMovies_ = std::move(fetchedMovies);
            if (okS) pendingSeries_ = std::move(fetchedSeries);
            if (okAnn) {
                pendingAnnouncementTitle_ = std::move(annTitle);
                pendingAnnouncementMsg_ = std::move(annMsg);
            }

            if (okM || okS) {
                pendingCatalogStatus_.clear();
            } else {
                pendingCatalogStatus_ = !errM.empty() ? errM : errS;
            }
            catalogDirty_ = true;
        }
        appBootLog("catalog fetch done: movies=%d (%s) series=%d (%s)",
                   okM ? 1 : 0, errM.c_str(), okS ? 1 : 0, errS.c_str());
        catalogLoading_.store(false);
    });
}

void App::rebuildDerivedLists() {
    // Ensure newest movies appear first so Home Hero Banner matches zonafilme.com
    std::sort(movies_.begin(), movies_.end(), [](const Movie& a, const Movie& b) {
        return a.createdAtIso > b.createdAtIso;
    });

    // Extract dynamic genres
    std::set<std::string> mg;
    for (const auto& m : movies_) {
        for (const auto& g : m.genres) mg.insert(g);
    }
    movieGenres_.clear();
    movieGenres_.push_back("Toate");
    for (const auto& g : mg) movieGenres_.push_back(g);
    if (movieGenreIndex_ >= static_cast<int>(movieGenres_.size())) movieGenreIndex_ = 0;

    std::set<std::string> sg;
    for (const auto& s : seriesList_) {
        for (const auto& g : s.genres) sg.insert(g);
    }
    seriesGenres_.clear();
    seriesGenres_.push_back("Toate");
    for (const auto& g : sg) seriesGenres_.push_back(g);
    if (seriesGenreIndex_ >= static_cast<int>(seriesGenres_.size())) seriesGenreIndex_ = 0;

    // Build Home rows
    homeRows_.clear();

    // 1. Continuă vizionarea
    {
        HomeRow row;
        row.title = "Continuă vizionarea";
        for (const auto& h : history_) {
            if (!h.isResumable()) continue;
            MediaCard c;
            c.kind = h.kind;
            c.id = h.id;
            c.slug = h.slug;
            c.title = h.title;
            c.posterUrl = h.posterUrl;
            c.progress = h.progressRatio();
            if (h.kind == "series" && h.episodeNumber > 0) {
                c.subtitleLabel = formatSeasonEp(h.seasonNumber, h.episodeNumber);
            } else {
                c.subtitleLabel = "Reluare " + formatDurationSeconds(h.positionSec);
            }
            row.items.push_back(std::move(c));
            if (row.items.size() >= 18) break;
        }
        if (!row.items.empty()) homeRows_.push_back(std::move(row));
    }

    // 2. Adăugate recent — combines newest movies & series matching zonafilme.com
    if (!movies_.empty() || !seriesList_.empty()) {
        HomeRow row;
        row.title = "Adăugate recent";
        size_t maxM = std::min<size_t>(movies_.size(), 18);
        for (size_t i = 0; i < maxM; ++i) {
            row.items.push_back(movieToCard(movies_[i]));
        }
        size_t maxS = std::min<size_t>(seriesList_.size(), 6);
        for (size_t i = 0; i < maxS; ++i) {
            row.items.push_back(seriesToCard(seriesList_[i]));
        }
        homeRows_.push_back(std::move(row));
    }

    // 3. Top filme — sorted by rating descending
    if (!movies_.empty()) {
        std::vector<const Movie*> top;
        top.reserve(movies_.size());
        for (const auto& m : movies_) top.push_back(&m);
        std::sort(top.begin(), top.end(), [](const Movie* a, const Movie* b) {
            if (a->rating != b->rating) return a->rating > b->rating;
            return a->year > b->year;
        });

        HomeRow row;
        row.title = "Top filme";
        size_t limit = std::min<size_t>(top.size(), 24);
        for (size_t i = 0; i < limit; ++i) {
            row.items.push_back(movieToCard(*top[i]));
        }
        homeRows_.push_back(std::move(row));
    }

    // 4. Seriale populare
    if (!seriesList_.empty()) {
        std::vector<const Series*> pop;
        pop.reserve(seriesList_.size());
        for (const auto& s : seriesList_) pop.push_back(&s);
        std::sort(pop.begin(), pop.end(), [](const Series* a, const Series* b) {
            if (a->rating != b->rating) return a->rating > b->rating;
            return a->year > b->year;
        });

        HomeRow row;
        row.title = "Seriale populare";
        size_t limit = std::min<size_t>(pop.size(), 24);
        for (size_t i = 0; i < limit; ++i) {
            row.items.push_back(seriesToCard(*pop[i]));
        }
        homeRows_.push_back(std::move(row));
    }

    homeColIndices_.assign(homeRows_.size(), 0);
    if (homeRowIndex_ >= static_cast<int>(homeRows_.size())) {
        homeRowIndex_ = 0;
    }

    rebuildFilteredMovies();
    rebuildFilteredSeries();
}

MediaCard App::movieToCard(const Movie& m) const {
    MediaCard c;
    c.kind = "movie";
    c.id = m.id;
    c.slug = m.slug;
    c.title = m.title;
    c.year = m.year;
    c.rating = m.rating;
    c.posterUrl = m.posterUrl;
    c.quality = m.quality;
    c.hasSubtitle = m.hasSubtitle;
    if (const HistoryItem* h = findHistory("movie", m.slug)) {
        c.progress = h->progressRatio();
    }
    return c;
}

MediaCard App::seriesToCard(const Series& s) const {
    MediaCard c;
    c.kind = "series";
    c.id = s.id;
    c.slug = s.slug;
    c.title = s.title;
    c.year = s.year;
    c.rating = s.rating;
    c.posterUrl = s.posterUrl;
    c.quality = "SERIAL";
    c.hasSubtitle = true;
    if (!s.episodes.empty()) {
        c.subtitleLabel = std::to_string(s.episodes.size()) + " ep.";
    }
    return c;
}

const Movie* App::findMovieBySlug(const std::string& slug) const {
    for (const auto& m : movies_) {
        if (m.slug == slug) return &m;
    }
    return nullptr;
}

const Series* App::findSeriesBySlug(const std::string& slug) const {
    for (const auto& s : seriesList_) {
        if (s.slug == slug) return &s;
    }
    return nullptr;
}

void App::rebuildFilteredMovies() {
    cachedFilteredMovies_.clear();
    std::string wantedGenre = (movieGenreIndex_ > 0 && movieGenreIndex_ < static_cast<int>(movieGenres_.size()))
        ? movieGenres_[movieGenreIndex_] : "";

    for (const auto& m : movies_) {
        if (!wantedGenre.empty()) {
            bool match = false;
            for (const auto& g : m.genres) {
                if (g == wantedGenre) { match = true; break; }
            }
            if (!match) continue;
        }
        cachedFilteredMovies_.push_back(movieToCard(m));
    }
}

void App::rebuildFilteredSeries() {
    cachedFilteredSeries_.clear();
    std::string wantedGenre = (seriesGenreIndex_ > 0 && seriesGenreIndex_ < static_cast<int>(seriesGenres_.size()))
        ? seriesGenres_[seriesGenreIndex_] : "";

    for (const auto& s : seriesList_) {
        if (!wantedGenre.empty()) {
            bool match = false;
            for (const auto& g : s.genres) {
                if (g == wantedGenre) { match = true; break; }
            }
            if (!match) continue;
        }
        cachedFilteredSeries_.push_back(seriesToCard(s));
    }
}

const std::vector<MediaCard>& App::currentFilteredMovies() const {
    return cachedFilteredMovies_;
}

const std::vector<MediaCard>& App::currentFilteredSeries() const {
    return cachedFilteredSeries_;
}

bool App::isFavorite(const std::string& kind, const std::string& slug) const {
    for (const auto& f : favorites_) {
        if (f.kind == kind && f.slug == slug) return true;
    }
    return false;
}

void App::toggleFavoriteCard(const MediaCard& card) {
    if (card.slug.empty()) return;
    auto it = std::find_if(favorites_.begin(), favorites_.end(), [&](const FavoriteItem& f) {
        return f.kind == card.kind && f.slug == card.slug;
    });
    if (it != favorites_.end()) {
        favorites_.erase(it);
        storage_.saveFavorites(favorites_);
        showToast("Eliminat din Favorite: " + card.title);
    } else {
        FavoriteItem f;
        f.kind = card.kind;
        f.id = card.id;
        f.slug = card.slug;
        f.title = card.title;
        f.year = card.year;
        f.rating = card.rating;
        f.posterUrl = card.posterUrl;
        f.addedAt = nowUnixSec();
        favorites_.insert(favorites_.begin(), std::move(f));
        storage_.saveFavorites(favorites_);
        showToast("Adăugat la Favorite: " + card.title);
    }
}

void App::toggleFavoriteCurrent() {
    if (screen_ == ScreenMode::MovieDetail) {
        toggleFavoriteCard(movieToCard(activeMovie_));
        return;
    }
    if (screen_ == ScreenMode::SeriesDetail) {
        toggleFavoriteCard(seriesToCard(activeSeries_));
        return;
    }
    if (sidebarFocused_) return;

    if (tab_ == SidebarTab::Home) {
        if (heroFocused_ && !movies_.empty()) {
            toggleFavoriteCard(movieToCard(movies_[0]));
        } else if (homeRowIndex_ < static_cast<int>(homeRows_.size())) {
            const auto& row = homeRows_[homeRowIndex_];
            int col = homeColIndices_[homeRowIndex_];
            if (col >= 0 && col < static_cast<int>(row.items.size())) {
                toggleFavoriteCard(row.items[col]);
            }
        }
    } else if (tab_ == SidebarTab::Movies && !genreBarFocused_) {
        const auto& list = currentFilteredMovies();
        if (movieGridIndex_ < static_cast<int>(list.size())) toggleFavoriteCard(list[movieGridIndex_]);
    } else if (tab_ == SidebarTab::Series && !genreBarFocused_) {
        const auto& list = currentFilteredSeries();
        if (seriesGridIndex_ < static_cast<int>(list.size())) toggleFavoriteCard(list[seriesGridIndex_]);
    } else if (tab_ == SidebarTab::Search && searchInResults_) {
        if (searchResultIndex_ < static_cast<int>(searchResults_.size())) toggleFavoriteCard(searchResults_[searchResultIndex_]);
    } else if (tab_ == SidebarTab::Favorites) {
        if (favGridIndex_ < static_cast<int>(favorites_.size())) {
            const auto& f = favorites_[favGridIndex_];
            MediaCard c;
            c.kind = f.kind; c.id = f.id; c.slug = f.slug; c.title = f.title;
            toggleFavoriteCard(c);
            if (favGridIndex_ >= static_cast<int>(favorites_.size()) && favGridIndex_ > 0) --favGridIndex_;
        }
    } else if (tab_ == SidebarTab::History) {
        if (histGridIndex_ < static_cast<int>(history_.size())) {
            const auto& h = history_[histGridIndex_];
            MediaCard c;
            c.kind = h.kind; c.id = h.id; c.slug = h.slug; c.title = h.title; c.posterUrl = h.posterUrl;
            toggleFavoriteCard(c);
        }
    }
}

const HistoryItem* App::findHistory(const std::string& kind, const std::string& slug, const std::string& episodeId) const {
    for (const auto& h : history_) {
        if (h.kind == kind && h.slug == slug) {
            if (kind == "series" && !episodeId.empty() && h.episodeId != episodeId) continue;
            return &h;
        }
    }
    return nullptr;
}

void App::saveCurrentPlaybackProgress(bool force) {
    if (playingSlug_.empty()) return;
    uint64_t now = nowMs();
    if (!force && now - lastProgressSaveMs_ < 15000) return;

    double pos = player_.currentTimeSec();
    double dur = player_.durationSec();
    if (pos < 2.0 && !force) return;

    lastProgressSaveMs_ = now;

    HistoryItem item;
    item.kind = playingKind_;
    item.id = playingId_;
    item.slug = playingSlug_;
    item.title = playingTitle_;
    item.posterUrl = playingPoster_;
    item.episodeId = playingEpisodeId_;
    item.seasonNumber = playingSeason_;
    item.episodeNumber = playingEpisodeNum_;
    item.episodeTitle = playingEpisodeTitle_;
    item.positionSec = pos;
    item.durationSec = dur;
    item.updatedAt = nowUnixSec();

    auto it = std::find_if(history_.begin(), history_.end(), [&](const HistoryItem& h) {
        if (h.kind != item.kind || h.slug != item.slug) return false;
        if (item.kind == "series") return h.episodeId == item.episodeId;
        return true;
    });
    if (it != history_.end()) {
        history_.erase(it);
    }
    history_.insert(history_.begin(), std::move(item));
    if (history_.size() > 60) history_.resize(60);

    storage_.saveHistory(history_);
    rebuildDerivedLists();
}

void App::triggerSearch(const std::string& query) {
    // Immediate local catalog filter while live API query runs in background
    std::string qLow = toLowerAscii(query);
    std::vector<MediaCard> local;
    if (!qLow.empty()) {
        for (const auto& m : movies_) {
            if (toLowerAscii(m.title).find(qLow) != std::string::npos) {
                local.push_back(movieToCard(m));
            }
        }
        for (const auto& s : seriesList_) {
            if (toLowerAscii(s.title).find(qLow) != std::string::npos) {
                local.push_back(seriesToCard(s));
            }
        }
    }
    searchResults_ = std::move(local);
    searchResultIndex_ = 0;
    searchScrollRow_ = 0;

    if (query.size() < 2) return;

    if (searchThread_.joinable()) searchThread_.join();
    searchLoading_.store(true);
    std::string qCopy = query;

    searchThread_ = std::thread([this, qCopy]() {
        std::vector<SearchResult> apiRes;
        if (api_.searchLive(qCopy, apiRes) && !apiRes.empty()) {
            std::vector<MediaCard> cards;
            cards.reserve(apiRes.size());
            for (const auto& r : apiRes) {
                MediaCard c;
                c.kind = r.kind;
                c.slug = r.slug;
                c.title = r.title;
                c.year = r.year;
                c.rating = r.rating;
                c.posterUrl = r.posterUrl;
                c.hasSubtitle = r.hasSubtitle;
                c.quality = (r.kind == "series") ? "SERIAL" : "HD";
                if (r.episodeCount > 0) c.subtitleLabel = std::to_string(r.episodeCount) + " ep.";
                cards.push_back(std::move(c));
            }
            std::lock_guard<std::mutex> lock(searchMutex_);
            pendingSearchResults_ = std::move(cards);
            searchDirty_ = true;
        }
        searchLoading_.store(false);
    });
}

void App::openMediaCard(const MediaCard& card) {
    if (card.kind == "series") {
        const Series* found = findSeriesBySlug(card.slug);
        if (found) {
            activeSeries_ = *found;
        } else {
            activeSeries_ = Series{};
            activeSeries_.id = card.id;
            activeSeries_.slug = card.slug;
            activeSeries_.title = card.title;
            activeSeries_.year = card.year;
            activeSeries_.rating = card.rating;
            activeSeries_.posterUrl = card.posterUrl;
        }
        activeSeasons_ = extractSeasons(activeSeries_);
        selectedSeasonIdx_ = 0;
        selectedEpisodeIdx_ = 0;
        episodeScrollOffset_ = 0;
        seriesFocusSeasonBar_ = false;
        screen_ = ScreenMode::SeriesDetail;

        // Fetch full episodes list live by slug if empty
        if (activeSeries_.episodes.empty()) {
            if (detailThread_.joinable()) detailThread_.join();
            std::string slug = activeSeries_.slug;
            detailThread_ = std::thread([this, slug]() {
                Series full;
                if (api_.fetchSeriesBySlug(slug, full)) {
                    std::lock_guard<std::mutex> lock(detailMutex_);
                    pendingSeriesDetail_ = std::move(full);
                    detailSeriesPending_ = true;
                }
            });
        }
    } else {
        const Movie* found = findMovieBySlug(card.slug);
        if (found) {
            activeMovie_ = *found;
            movieDetailBtn_ = 0;
            screen_ = ScreenMode::MovieDetail;
        } else {
            showToast("Detaliile filmului nu sunt în catalogul încărcat.");
        }
    }
}

void App::fetchSubtitleAsync(const std::string& movieSlug, const std::string& directSubUrl) {
    uint64_t reqId = subtitleReqId_.fetch_add(1) + 1;
    {
        std::lock_guard<std::mutex> lock(subtitleMutex_);
        subtitleTrack_.clear();
        subtitleOffsetSec_ = 0.0;
    }

    // 100% non-blocking: enqueue onto persistent bgWorker_ (never joins on UI thread!)
    enqueueBgTask([this, reqId, movieSlug, directSubUrl]() {
        if (subtitleReqId_.load(std::memory_order_relaxed) != reqId) return;

        std::string subUrl = directSubUrl;
        if (subUrl.empty() && !movieSlug.empty()) {
            SubtitleInfo info;
            if (api_.lookupMovieSubtitle(movieSlug, info) && info.found) {
                subUrl = info.url;
            }
        }
        if (subUrl.empty() || subtitleReqId_.load(std::memory_order_relaxed) != reqId) return;

        std::string rawText;
        if (api_.downloadSubtitleText(subUrl, rawText)) {
            if (subtitleReqId_.load(std::memory_order_relaxed) != reqId) return;
            SubtitleTrack parsed;
            if (parsed.parse(rawText)) {
                std::lock_guard<std::mutex> lock(subtitleMutex_);
                if (subtitleReqId_.load(std::memory_order_relaxed) == reqId) {
                    subtitleTrack_ = std::move(parsed);
                }
            }
        }
    });
}

void App::startPlaybackMovie(const Movie& movie, bool resume) {
    if (movie.watchUrl.empty()) {
        showToast("Acest film nu are un flux video disponibil.");
        return;
    }

    double startSec = 0.0;
    if (resume) {
        if (const HistoryItem* h = findHistory("movie", movie.slug)) {
            if (h->isResumable()) startSec = h->positionSec;
        }
    }

    playingKind_ = "movie";
    playingId_ = movie.id;
    playingSlug_ = movie.slug;
    playingTitle_ = movie.title;
    playingPoster_ = movie.posterUrl;
    playingEpisodeId_.clear();
    playingSeason_ = 0;
    playingEpisodeNum_ = 0;
    playingEpisodeTitle_.clear();

    // CRITICAL OSD RULE: OSD starts HIDDEN immediately when movie starts playing
    osdVisible_ = false;
    osdDetailsExpanded_ = false;
    osdInitialHidden_ = false;
    osdHideAtMs_ = 0;
    playbackStartMs_ = nowMs();
    lastProgressSaveMs_ = nowMs();
    lastLivePingMs_ = nowMs();

    screen_ = ScreenMode::Player;
    imageCache_.setPaused(true);
    std::string proxyUrl = ApiClient::buildHlsProxyUrl(movie.watchUrl);
    bool useProxy = settings_.defaultUseProxy || ApiClient::shouldPreferProxyForUrl(movie.watchUrl);
    player_.open(movie.watchUrl, proxyUrl, useProxy, startSec);
    fetchSubtitleAsync(movie.slug, "");

    std::string sid = sessionId_;
    std::string vid = visitorId_;
    std::string slug = movie.slug;
    std::string title = movie.title;
    enqueueBgTask([this, sid, vid, slug, title]() {
        api_.sendLiveStats("watch_start", sid, vid, slug, title);
        api_.recordMovieView(slug, vid);
    });
}

void App::startPlaybackEpisode(const Series& series, const Episode& ep, bool resume) {
    if (ep.watchUrl.empty()) {
        showToast("Acest episod nu are un flux video disponibil.");
        return;
    }

    double startSec = 0.0;
    if (resume) {
        if (const HistoryItem* h = findHistory("series", series.slug, ep.id)) {
            if (h->isResumable()) startSec = h->positionSec;
        }
    }

    playingKind_ = "series";
    playingId_ = series.id;
    playingSlug_ = series.slug;
    playingTitle_ = series.title;
    playingPoster_ = series.posterUrl;
    playingEpisodeId_ = ep.id;
    playingSeason_ = ep.seasonNumber;
    playingEpisodeNum_ = ep.episodeNumber;
    playingEpisodeTitle_ = ep.title;

    // CRITICAL OSD RULE: OSD starts HIDDEN immediately when episode starts playing
    osdVisible_ = false;
    osdDetailsExpanded_ = false;
    osdInitialHidden_ = false;
    osdHideAtMs_ = 0;
    playbackStartMs_ = nowMs();
    lastProgressSaveMs_ = nowMs();
    lastLivePingMs_ = nowMs();

    screen_ = ScreenMode::Player;
    imageCache_.setPaused(true);
    std::string proxyUrl = ApiClient::buildHlsProxyUrl(ep.watchUrl);
    bool useProxy = settings_.defaultUseProxy || ApiClient::shouldPreferProxyForUrl(ep.watchUrl);
    player_.open(ep.watchUrl, proxyUrl, useProxy, startSec);
    fetchSubtitleAsync("", ep.subtitleUrl);

    std::string sid = sessionId_;
    std::string vid = visitorId_;
    std::string slug = series.slug;
    std::string title = series.title + " " + formatSeasonEp(ep.seasonNumber, ep.episodeNumber);
    enqueueBgTask([this, sid, vid, slug, title]() {
        api_.sendLiveStats("watch_start", sid, vid, slug, title);
    });
}

void App::updatePlayerOsdLifecycle() {
    uint64_t now = nowMs();

    // Ensure OSD stays hidden immediately when first video frame renders
    if (player_.hasFirstFrame() && !osdInitialHidden_) {
        osdInitialHidden_ = true;
        osdVisible_ = false;
        osdDetailsExpanded_ = false;
    }

    // Auto-hide OSD after 4 seconds during active playback
    if (osdVisible_ && !player_.isPaused() && osdHideAtMs_ > 0 && now >= osdHideAtMs_) {
        osdVisible_ = false;
        osdDetailsExpanded_ = false;
    }

    // Auto-save watch progress every 15 seconds & live watching ping every 30s
    if (player_.state() == PlayerState::Playing) {
        saveCurrentPlaybackProgress(false);
        if (now - lastLivePingMs_ >= 30000) {
            lastLivePingMs_ = now;
            std::string sid = sessionId_;
            std::string vid = visitorId_;
            std::string slug = playingSlug_;
            std::string title = playingTitle_;
            enqueueBgTask([this, sid, vid, slug, title]() {
                api_.sendLiveStats("watch_ping", sid, vid, slug, title);
            });
        }
    }

    // Auto-advance to next episode on EOF for series
    if (player_.state() == PlayerState::Ended) {
        saveCurrentPlaybackProgress(true);
        if (playingKind_ == "series") {
            const Episode* nextEp = findNextEpisode(activeSeries_, playingSeason_, playingEpisodeNum_);
            if (nextEp) {
                showToast("Următorul episod: " + formatSeasonEp(nextEp->seasonNumber, nextEp->episodeNumber));
                startPlaybackEpisode(activeSeries_, *nextEp, false);
                return;
            }
        }
        std::string sid = sessionId_;
        std::string vid = visitorId_;
        enqueueBgTask([this, sid, vid]() {
            api_.sendLiveStats("watch_stop", sid, vid);
        });
        subtitleReqId_.fetch_add(1);
        player_.stop();
        imageCache_.setPaused(false);
        screen_ = (playingKind_ == "series") ? ScreenMode::SeriesDetail : ScreenMode::MovieDetail;
    }
}

void App::pollEvents() {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) {
            running_ = false;
            return;
        }
        if (ev.type == SDL_CONTROLLERDEVICEADDED && !controller_) {
            controller_ = SDL_GameControllerOpen(ev.cdevice.which);
        }
        if (ev.type == SDL_CONTROLLERDEVICEREMOVED && controller_) {
            SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller_));
            if (id == ev.cdevice.which) {
                SDL_GameControllerClose(controller_);
                controller_ = nullptr;
            }
        }

        if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
            NavAction act = NavAction::None;
            switch (ev.cbutton.button) {
                case SDL_CONTROLLER_BUTTON_DPAD_UP:    act = NavAction::Up; break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  act = NavAction::Down; break;
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  act = NavAction::Left; break;
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: act = NavAction::Right; break;
                case SDL_CONTROLLER_BUTTON_A:          act = NavAction::Cross; break;    // DS4 Cross (X)
                case SDL_CONTROLLER_BUTTON_B:          act = NavAction::Circle; break;   // DS4 Circle (O)
                case SDL_CONTROLLER_BUTTON_X:          act = NavAction::Square; break;   // DS4 Square (□)
                case SDL_CONTROLLER_BUTTON_Y:          act = NavAction::Triangle; break; // DS4 Triangle (△)
                case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  act = NavAction::L1; break;
                case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: act = NavAction::R1; break;
                case SDL_CONTROLLER_BUTTON_START:      act = NavAction::Options; break;
                default: break;
            }
            if (act == NavAction::Up || act == NavAction::Down || act == NavAction::Left || act == NavAction::Right) {
                heldDir_ = act;
                heldSinceMs_ = nowMs();
                lastRepeatMs_ = heldSinceMs_;
            }
            if (act != NavAction::None) handleAction(act);
        } else if (ev.type == SDL_CONTROLLERBUTTONUP) {
            if ((ev.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP && heldDir_ == NavAction::Up) ||
                (ev.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN && heldDir_ == NavAction::Down) ||
                (ev.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT && heldDir_ == NavAction::Left) ||
                (ev.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT && heldDir_ == NavAction::Right)) {
                heldDir_ = NavAction::None;
            }
        } else if (ev.type == SDL_CONTROLLERAXISMOTION) {
            if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT && ev.caxis.value > 20000) {
                handleAction(NavAction::L2);
            } else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT && ev.caxis.value > 20000) {
                handleAction(NavAction::R2);
            }
        } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
            // Desktop keyboard bindings mirroring DualShock 4
            NavAction act = NavAction::None;
            switch (ev.key.keysym.sym) {
                case SDLK_UP:        act = NavAction::Up; break;
                case SDLK_DOWN:      act = NavAction::Down; break;
                case SDLK_LEFT:      act = NavAction::Left; break;
                case SDLK_RIGHT:     act = NavAction::Right; break;
                case SDLK_RETURN:
                case SDLK_SPACE:     act = NavAction::Cross; break;
                case SDLK_ESCAPE:
                case SDLK_BACKSPACE: act = NavAction::Circle; break;
                case SDLK_f:
                case SDLK_s:         act = NavAction::Square; break;
                case SDLK_t:
                case SDLK_r:         act = NavAction::Triangle; break;
                case SDLK_q:         act = NavAction::L1; break;
                case SDLK_e:         act = NavAction::R1; break;
                case SDLK_PAGEUP:    act = NavAction::L2; break;
                case SDLK_PAGEDOWN:  act = NavAction::R2; break;
                case SDLK_TAB:
                case SDLK_o:         act = NavAction::Options; break;
                default: break;
            }
            if (act == NavAction::Up || act == NavAction::Down || act == NavAction::Left || act == NavAction::Right) {
                heldDir_ = act;
                heldSinceMs_ = nowMs();
                lastRepeatMs_ = heldSinceMs_;
            }
            if (act != NavAction::None) handleAction(act);
        } else if (ev.type == SDL_KEYUP) {
            if ((ev.key.keysym.sym == SDLK_UP && heldDir_ == NavAction::Up) ||
                (ev.key.keysym.sym == SDLK_DOWN && heldDir_ == NavAction::Down) ||
                (ev.key.keysym.sym == SDLK_LEFT && heldDir_ == NavAction::Left) ||
                (ev.key.keysym.sym == SDLK_RIGHT && heldDir_ == NavAction::Right)) {
                heldDir_ = NavAction::None;
            }
        }
    }
}

void App::updateAnalogAndRepeat() {
    uint64_t now = nowMs();

    // Left analog stick directional handling
    if (controller_) {
        Sint16 lx = SDL_GameControllerGetAxis(controller_, SDL_CONTROLLER_AXIS_LEFTX);
        Sint16 ly = SDL_GameControllerGetAxis(controller_, SDL_CONTROLLER_AXIS_LEFTY);
        constexpr Sint16 kDeadzone = 15000;
        NavAction stickDir = NavAction::None;
        if (std::abs(lx) > std::abs(ly)) {
            if (lx < -kDeadzone) stickDir = NavAction::Left;
            else if (lx > kDeadzone) stickDir = NavAction::Right;
        } else {
            if (ly < -kDeadzone) stickDir = NavAction::Up;
            else if (ly > kDeadzone) stickDir = NavAction::Down;
        }

        if (stickDir != NavAction::None) {
            if (stickNeutral_ || heldDir_ != stickDir) {
                stickNeutral_ = false;
                heldDir_ = stickDir;
                heldSinceMs_ = now;
                lastRepeatMs_ = now;
                handleAction(stickDir);
            }
        } else if (!stickNeutral_) {
            stickNeutral_ = true;
            heldDir_ = NavAction::None;
        }
    }

    // Smooth auto-repeat (initial delay 340ms, then every 115ms)
    if (heldDir_ != NavAction::None && now - heldSinceMs_ >= 340 && now - lastRepeatMs_ >= 115) {
        lastRepeatMs_ = now;
        handleAction(heldDir_);
    }
}

void App::handleAction(NavAction action) {
    if (screen_ == ScreenMode::Player) {
        handlePlayerAction(action);
    } else {
        handleMenuAction(action);
    }
}

void App::handleMenuAction(NavAction action) {
    // Global menu actions
    if (action == NavAction::Triangle) {
        showToast("Se reîncarcă catalogul live zonafilme.com...");
        startCatalogReload();
        return;
    }
    if (action == NavAction::Square) {
        toggleFavoriteCurrent();
        return;
    }

    if (screen_ == ScreenMode::MovieDetail) {
        handleMovieDetailAction(action);
    } else if (screen_ == ScreenMode::SeriesDetail) {
        handleSeriesDetailAction(action);
    } else {
        handleBrowseAction(action);
    }
}

void App::handleBrowseAction(NavAction action) {
    if (sidebarFocused_) {
        if (action == NavAction::Up) {
            sidebarIndex_ = (sidebarIndex_ + 6) % 7;
        } else if (action == NavAction::Down) {
            sidebarIndex_ = (sidebarIndex_ + 1) % 7;
        } else if (action == NavAction::Right || action == NavAction::Cross) {
            tab_ = static_cast<SidebarTab>(sidebarIndex_);
            sidebarFocused_ = false;
        } else if (action == NavAction::Circle) {
            sidebarFocused_ = false;
        }
        return;
    }

    // Circle opens sidebar in browse screens
    if (action == NavAction::Circle) {
        sidebarFocused_ = true;
        sidebarIndex_ = static_cast<int>(tab_);
        return;
    }

    // Per-tab navigation
    if (tab_ == SidebarTab::Home) {
        if (heroFocused_) {
            if (action == NavAction::Left) {
                if (heroButtonIndex_ > 0) --heroButtonIndex_;
                else { sidebarFocused_ = true; sidebarIndex_ = static_cast<int>(tab_); }
            } else if (action == NavAction::Right) {
                if (heroButtonIndex_ < 2) ++heroButtonIndex_;
            } else if (action == NavAction::Down && !homeRows_.empty()) {
                heroFocused_ = false;
                homeRowIndex_ = 0;
            } else if (action == NavAction::Cross && !movies_.empty()) {
                const Movie& hero = movies_[0];
                if (heroButtonIndex_ == 0) startPlaybackMovie(hero, true);
                else if (heroButtonIndex_ == 1) openMediaCard(movieToCard(hero));
                else toggleFavoriteCard(movieToCard(hero));
            }
        } else {
            if (homeRows_.empty()) { heroFocused_ = true; return; }
            auto& col = homeColIndices_[homeRowIndex_];
            const auto& row = homeRows_[homeRowIndex_];
            if (action == NavAction::Up) {
                if (homeRowIndex_ > 0) --homeRowIndex_;
                else heroFocused_ = true;
            } else if (action == NavAction::Down) {
                if (homeRowIndex_ + 1 < static_cast<int>(homeRows_.size())) ++homeRowIndex_;
            } else if (action == NavAction::Left) {
                if (col > 0) --col;
                else { sidebarFocused_ = true; sidebarIndex_ = static_cast<int>(tab_); }
            } else if (action == NavAction::Right) {
                if (col + 1 < static_cast<int>(row.items.size())) ++col;
            } else if (action == NavAction::Cross) {
                if (col >= 0 && col < static_cast<int>(row.items.size())) {
                    openMediaCard(row.items[col]);
                }
            }
        }
        return;
    }

    auto handleGridNav = [&](int totalCount, int& idx, int& scrollRow, bool hasGenreBar, int& genreIdx, int genreCount) {
        if (hasGenreBar && (action == NavAction::L1 || action == NavAction::R1) && genreCount > 0) {
            if (action == NavAction::L1) genreIdx = (genreIdx + genreCount - 1) % genreCount;
            else genreIdx = (genreIdx + 1) % genreCount;
            idx = 0;
            scrollRow = 0;
            return;
        }
        if (hasGenreBar && genreBarFocused_) {
            if (action == NavAction::Left) {
                if (genreIdx > 0) { --genreIdx; idx = 0; scrollRow = 0; }
                else { sidebarFocused_ = true; sidebarIndex_ = static_cast<int>(tab_); }
            } else if (action == NavAction::Right) {
                if (genreIdx + 1 < genreCount) { ++genreIdx; idx = 0; scrollRow = 0; }
            } else if (action == NavAction::Down || action == NavAction::Cross) {
                genreBarFocused_ = false;
            }
            return;
        }

        if (totalCount == 0) {
            if (action == NavAction::Left) { sidebarFocused_ = true; sidebarIndex_ = static_cast<int>(tab_); }
            else if (action == NavAction::Up && hasGenreBar) genreBarFocused_ = true;
            return;
        }

        int col = idx % kGridCols;
        int row = idx / kGridCols;
        int maxRows = (totalCount + kGridCols - 1) / kGridCols;

        if (action == NavAction::Left) {
            if (col > 0) --idx;
            else { sidebarFocused_ = true; sidebarIndex_ = static_cast<int>(tab_); }
        } else if (action == NavAction::Right) {
            if (idx + 1 < totalCount && col < kGridCols - 1) ++idx;
        } else if (action == NavAction::Up) {
            if (row > 0) idx -= kGridCols;
            else if (hasGenreBar) genreBarFocused_ = true;
        } else if (action == NavAction::Down) {
            if (idx + kGridCols < totalCount) idx += kGridCols;
            else if (row + 1 < maxRows) idx = totalCount - 1;
        } else if (action == NavAction::L2) {
            idx = std::max(0, idx - kGridCols * 2);
        } else if (action == NavAction::R2) {
            idx = std::min(totalCount - 1, idx + kGridCols * 2);
        }

        int newRow = idx / kGridCols;
        if (newRow < scrollRow) scrollRow = newRow;
        if (newRow >= scrollRow + 2) scrollRow = newRow - 1;
    };

    if (tab_ == SidebarTab::Movies) {
        const auto& list = currentFilteredMovies();
        if (action == NavAction::Cross && !genreBarFocused_ && movieGridIndex_ < static_cast<int>(list.size())) {
            openMediaCard(list[movieGridIndex_]);
        } else {
            int prevGenre = movieGenreIndex_;
            handleGridNav(static_cast<int>(list.size()), movieGridIndex_, movieGridScrollRow_,
                          true, movieGenreIndex_, static_cast<int>(movieGenres_.size()));
            if (movieGenreIndex_ != prevGenre) rebuildFilteredMovies();
        }
        return;
    }

    if (tab_ == SidebarTab::Series) {
        const auto& list = currentFilteredSeries();
        if (action == NavAction::Cross && !genreBarFocused_ && seriesGridIndex_ < static_cast<int>(list.size())) {
            openMediaCard(list[seriesGridIndex_]);
        } else {
            int prevGenre = seriesGenreIndex_;
            handleGridNav(static_cast<int>(list.size()), seriesGridIndex_, seriesGridScrollRow_,
                          true, seriesGenreIndex_, static_cast<int>(seriesGenres_.size()));
            if (seriesGenreIndex_ != prevGenre) rebuildFilteredSeries();
        }
        return;
    }

    if (tab_ == SidebarTab::Favorites) {
        if (action == NavAction::Cross && favGridIndex_ < static_cast<int>(favorites_.size())) {
            const auto& f = favorites_[favGridIndex_];
            MediaCard c; c.kind = f.kind; c.id = f.id; c.slug = f.slug; c.title = f.title; c.posterUrl = f.posterUrl;
            openMediaCard(c);
        } else {
            int dummy = 0;
            handleGridNav(static_cast<int>(favorites_.size()), favGridIndex_, favGridScrollRow_, false, dummy, 0);
        }
        return;
    }

    if (tab_ == SidebarTab::History) {
        if (action == NavAction::Cross && histGridIndex_ < static_cast<int>(history_.size())) {
            const auto& h = history_[histGridIndex_];
            if (h.kind == "movie") {
                if (const Movie* m = findMovieBySlug(h.slug)) {
                    startPlaybackMovie(*m, true);
                    return;
                }
            }
            MediaCard c; c.kind = h.kind; c.id = h.id; c.slug = h.slug; c.title = h.title; c.posterUrl = h.posterUrl;
            openMediaCard(c);
        } else {
            int dummy = 0;
            handleGridNav(static_cast<int>(history_.size()), histGridIndex_, histGridScrollRow_, false, dummy, 0);
        }
        return;
    }

    if (tab_ == SidebarTab::Search) {
        if (!searchInResults_) {
            int rowLen = static_cast<int>(kKeyboardRows[kbRow_].size());
            if (action == NavAction::Left) {
                if (kbCol_ > 0) --kbCol_;
                else { sidebarFocused_ = true; sidebarIndex_ = static_cast<int>(tab_); }
            } else if (action == NavAction::Right) {
                if (kbCol_ + 1 < rowLen) ++kbCol_;
            } else if (action == NavAction::Up) {
                if (kbRow_ > 0) {
                    --kbRow_;
                    kbCol_ = std::min(kbCol_, static_cast<int>(kKeyboardRows[kbRow_].size()) - 1);
                }
            } else if (action == NavAction::Down) {
                if (kbRow_ + 1 < static_cast<int>(kKeyboardRows.size())) {
                    ++kbRow_;
                    kbCol_ = std::min(kbCol_, static_cast<int>(kKeyboardRows[kbRow_].size()) - 1);
                } else if (!searchResults_.empty()) {
                    searchInResults_ = true;
                }
            } else if (action == NavAction::Cross) {
                const std::string& key = kKeyboardRows[kbRow_][kbCol_];
                if (key == "SPAȚIU") {
                    searchQuery_ += " ";
                    triggerSearch(searchQuery_);
                } else if (key == "ȘTERGE") {
                    popLastUtf8Char(searchQuery_);
                    triggerSearch(searchQuery_);
                } else if (key == "GOLEȘTE") {
                    searchQuery_.clear();
                    searchResults_.clear();
                } else if (key == "CAUTĂ") {
                    triggerSearch(searchQuery_);
                    if (!searchResults_.empty()) searchInResults_ = true;
                } else {
                    searchQuery_ += key;
                    triggerSearch(searchQuery_);
                }
            }
        } else {
            if (action == NavAction::Up && searchResultIndex_ < kGridCols) {
                searchInResults_ = false;
                return;
            }
            if (action == NavAction::Cross && searchResultIndex_ < static_cast<int>(searchResults_.size())) {
                openMediaCard(searchResults_[searchResultIndex_]);
                return;
            }
            int dummy = 0;
            handleGridNav(static_cast<int>(searchResults_.size()), searchResultIndex_, searchScrollRow_, false, dummy, 0);
        }
        return;
    }

    if (tab_ == SidebarTab::Settings) {
        constexpr int kSettingsCount = 5;
        if (action == NavAction::Left) {
            sidebarFocused_ = true;
            sidebarIndex_ = static_cast<int>(tab_);
        } else if (action == NavAction::Up) {
            settingsIndex_ = (settingsIndex_ + kSettingsCount - 1) % kSettingsCount;
        } else if (action == NavAction::Down) {
            settingsIndex_ = (settingsIndex_ + 1) % kSettingsCount;
        } else if (action == NavAction::Cross || action == NavAction::Right) {
            switch (settingsIndex_) {
                case 0:
                    settings_.defaultUseProxy = !settings_.defaultUseProxy;
                    storage_.saveSettings(settings_);
                    showToast(settings_.defaultUseProxy ? "Sursă implicită: Proxy HLS" : "Sursă implicită: Direct (cu fallback Proxy)");
                    break;
                case 1: {
                    int next = (static_cast<int>(settings_.subtitleSize) + 1) % 3;
                    settings_.subtitleSize = static_cast<SubtitleSize>(next);
                    storage_.saveSettings(settings_);
                    break;
                }
                case 2:
                    settings_.subtitlesEnabled = !settings_.subtitlesEnabled;
                    storage_.saveSettings(settings_);
                    break;
                case 3: {
                    imageCache_.clearMemory();
                    size_t removed = storage_.clearPosterCache();
                    showToast("Cache postere șters (" + std::to_string(removed) + " fișiere)");
                    break;
                }
                case 4:
                    showToast("Se reîncarcă catalogul live zonafilme.com...");
                    startCatalogReload();
                    break;
                default:
                    break;
            }
        }
    }
}

void App::handleMovieDetailAction(NavAction action) {
    if (action == NavAction::Circle) {
        screen_ = ScreenMode::Browse;
        return;
    }
    if (action == NavAction::Left && movieDetailBtn_ > 0) --movieDetailBtn_;
    else if (action == NavAction::Right && movieDetailBtn_ < 2) ++movieDetailBtn_;
    else if (action == NavAction::Cross) {
        if (movieDetailBtn_ == 0) {
            startPlaybackMovie(activeMovie_, true);
        } else if (movieDetailBtn_ == 1) {
            toggleFavoriteCard(movieToCard(activeMovie_));
        } else {
            screen_ = ScreenMode::Browse;
        }
    }
}

void App::handleSeriesDetailAction(NavAction action) {
    if (action == NavAction::Circle) {
        screen_ = ScreenMode::Browse;
        return;
    }
    if (activeSeasons_.empty()) activeSeasons_ = {1};

    if (action == NavAction::L1) {
        selectedSeasonIdx_ = (selectedSeasonIdx_ + static_cast<int>(activeSeasons_.size()) - 1) % static_cast<int>(activeSeasons_.size());
        selectedEpisodeIdx_ = 0;
        episodeScrollOffset_ = 0;
        return;
    }
    if (action == NavAction::R1) {
        selectedSeasonIdx_ = (selectedSeasonIdx_ + 1) % static_cast<int>(activeSeasons_.size());
        selectedEpisodeIdx_ = 0;
        episodeScrollOffset_ = 0;
        return;
    }

    int seasonNum = activeSeasons_[selectedSeasonIdx_];
    auto eps = episodesForSeason(activeSeries_, seasonNum);

    if (seriesFocusSeasonBar_) {
        if (action == NavAction::Left && selectedSeasonIdx_ > 0) {
            --selectedSeasonIdx_;
            selectedEpisodeIdx_ = 0;
            episodeScrollOffset_ = 0;
        } else if (action == NavAction::Right && selectedSeasonIdx_ + 1 < static_cast<int>(activeSeasons_.size())) {
            ++selectedSeasonIdx_;
            selectedEpisodeIdx_ = 0;
            episodeScrollOffset_ = 0;
        } else if (action == NavAction::Down || action == NavAction::Cross) {
            seriesFocusSeasonBar_ = false;
        }
        return;
    }

    if (action == NavAction::Up) {
        if (selectedEpisodeIdx_ > 0) --selectedEpisodeIdx_;
        else seriesFocusSeasonBar_ = true;
    } else if (action == NavAction::Down) {
        if (selectedEpisodeIdx_ + 1 < static_cast<int>(eps.size())) ++selectedEpisodeIdx_;
    } else if (action == NavAction::L2) {
        selectedEpisodeIdx_ = std::max(0, selectedEpisodeIdx_ - 5);
    } else if (action == NavAction::R2) {
        selectedEpisodeIdx_ = std::min(std::max(0, static_cast<int>(eps.size()) - 1), selectedEpisodeIdx_ + 5);
    } else if (action == NavAction::Cross) {
        if (selectedEpisodeIdx_ >= 0 && selectedEpisodeIdx_ < static_cast<int>(eps.size())) {
            startPlaybackEpisode(activeSeries_, eps[selectedEpisodeIdx_], true);
        }
    }

    if (selectedEpisodeIdx_ < episodeScrollOffset_) episodeScrollOffset_ = selectedEpisodeIdx_;
    if (selectedEpisodeIdx_ >= episodeScrollOffset_ + 7) episodeScrollOffset_ = selectedEpisodeIdx_ - 6;
}

void App::handlePlayerAction(NavAction action) {
    auto revealOsd = [this]() {
        osdVisible_ = true;
        osdHideAtMs_ = nowMs() + 4000;
    };

    switch (action) {
        case NavAction::Cross:
            player_.togglePause();
            revealOsd();
            break;

        case NavAction::Circle:
            if (osdVisible_) {
                osdVisible_ = false;
                osdDetailsExpanded_ = false;
            } else {
                saveCurrentPlaybackProgress(true);
                std::string sid = sessionId_;
                std::string vid = visitorId_;
                enqueueBgTask([this, sid, vid]() {
                    api_.sendLiveStats("watch_stop", sid, vid);
                });
                subtitleReqId_.fetch_add(1);
                player_.stop();
                imageCache_.setPaused(false);
                screen_ = (playingKind_ == "series") ? ScreenMode::SeriesDetail : ScreenMode::MovieDetail;
            }
            break;

        case NavAction::L1:
            player_.seekRelative(-15.0);
            revealOsd();
            showToast("-15 secunde", 1400);
            break;

        case NavAction::R1:
            player_.seekRelative(15.0);
            revealOsd();
            showToast("+15 secunde", 1400);
            break;

        case NavAction::L2:
            player_.seekRelative(-60.0);
            revealOsd();
            showToast("-60 secunde", 1400);
            break;

        case NavAction::R2:
            player_.seekRelative(60.0);
            revealOsd();
            showToast("+60 secunde", 1400);
            break;

        case NavAction::Left:
            if (osdVisible_) {
                subtitleOffsetSec_ -= 0.25;
                revealOsd();
                char buf[64];
                std::snprintf(buf, sizeof(buf), "Sincronizare subtitrare: %+.2fs", subtitleOffsetSec_);
                showToast(buf, 1600);
            } else {
                player_.seekRelative(-10.0);
                revealOsd();
            }
            break;

        case NavAction::Right:
            if (osdVisible_) {
                subtitleOffsetSec_ += 0.25;
                revealOsd();
                char buf[64];
                std::snprintf(buf, sizeof(buf), "Sincronizare subtitrare: %+.2fs", subtitleOffsetSec_);
                showToast(buf, 1600);
            } else {
                player_.seekRelative(10.0);
                revealOsd();
            }
            break;

        case NavAction::Up:
        case NavAction::Down:
            revealOsd();
            break;

        case NavAction::Triangle: {
            // Cycle: Enabled (Small -> Medium -> Large) -> Off -> Enabled (Small)
            if (!settings_.subtitlesEnabled) {
                settings_.subtitlesEnabled = true;
                settings_.subtitleSize = SubtitleSize::Small;
                showToast("Subtitrări: Pornit (Mic)");
            } else if (settings_.subtitleSize == SubtitleSize::Small) {
                settings_.subtitleSize = SubtitleSize::Medium;
                showToast("Subtitrări: Pornit (Mediu)");
            } else if (settings_.subtitleSize == SubtitleSize::Medium) {
                settings_.subtitleSize = SubtitleSize::Large;
                showToast("Subtitrări: Pornit (Mare)");
            } else {
                settings_.subtitlesEnabled = false;
                showToast("Subtitrări: Oprit");
            }
            storage_.saveSettings(settings_);
            revealOsd();
            break;
        }

        case NavAction::Square: {
            bool willUseProxy = !player_.usingProxy();
            player_.toggleProxySource();
            showToast(willUseProxy ? "Comutare pe Proxy HLS zonafilme.com..." : "Comutare pe flux Direct...");
            revealOsd();
            break;
        }

        case NavAction::Options:
            if (!osdVisible_) {
                osdVisible_ = true;
                osdDetailsExpanded_ = true;
                osdHideAtMs_ = nowMs() + 6000;
            } else if (!osdDetailsExpanded_) {
                osdDetailsExpanded_ = true;
                osdHideAtMs_ = nowMs() + 6000;
            } else {
                osdVisible_ = false;
                osdDetailsExpanded_ = false;
            }
            break;

        default:
            break;
    }
}

void App::renderFrame() {
    if (screen_ == ScreenMode::Player) {
        renderPlayerScreen();
    } else {
        SDL_SetRenderDrawColor(renderer_, Palette::Bg.r, Palette::Bg.g, Palette::Bg.b, 255);
        SDL_RenderClear(renderer_);

        if (screen_ == ScreenMode::MovieDetail) {
            renderMovieDetailScreen();
        } else if (screen_ == ScreenMode::SeriesDetail) {
            renderSeriesDetailScreen();
        } else {
            ui_.drawSidebar(static_cast<int>(tab_), sidebarFocused_, sidebarIndex_);
            switch (tab_) {
                case SidebarTab::Home:      renderHomeScreen(); break;
                case SidebarTab::Movies:    renderMoviesScreen(); break;
                case SidebarTab::Series:    renderSeriesScreen(); break;
                case SidebarTab::Search:    renderSearchScreen(); break;
                case SidebarTab::Favorites: renderFavoritesScreen(); break;
                case SidebarTab::History:   renderHistoryScreen(); break;
                case SidebarTab::Settings:  renderSettingsScreen(); break;
            }
        }
    }

    if (!toastMsg_.empty() && nowMs() < toastUntilMs_) {
        ui_.drawToast(toastMsg_);
    }
}

void App::renderHomeScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    int cw = UiRenderer::kScreenW - cx - UiRenderer::kSafeMargin;

    if (movies_.empty() && catalogLoading_.load()) {
        ui_.drawText("Se încarcă catalogul live de pe zonafilme.com...", cx, 480, 30, true, Palette::Text);
        return;
    }

    // Live Admin announcement bar synced from zonafilme.com/api/announcements
    int heroY = UiRenderer::kSafeMargin;
    if (!activeAnnouncementTitle_.empty() || !activeAnnouncementMsg_.empty()) {
        ui_.fillRect(cx, heroY, cw, 44, {28, 16, 18, 240});
        ui_.strokeRect(cx, heroY, cw, 44, 1, Palette::Red);
        std::string ann = activeAnnouncementTitle_;
        if (!activeAnnouncementMsg_.empty()) {
            if (!ann.empty()) ann += " — ";
            ann += activeAnnouncementMsg_;
        }
        ui_.drawText("ANUNȚ", cx + 16, heroY + 11, 16, true, Palette::Red);
        ui_.drawText(ann, cx + 92, heroY + 10, 18, false, Palette::Text, cw - 112);
        heroY += 56;
    }

    // 16:9 Hero Banner at top
    int heroH = 420;
    if (!movies_.empty()) {
        const Movie& hero = movies_[0];
        ui_.fillRect(cx, heroY, cw, heroH, Palette::Card);

        SDL_Texture* bg = imageCache_.getTexture(!hero.backdropUrl.empty() ? hero.backdropUrl : hero.posterUrl);
        if (bg) {
            SDL_Rect dst{cx, heroY, cw, heroH};
            SDL_RenderCopy(renderer_, bg, nullptr, &dst);
        }
        // Left-to-right & bottom-up cinematic scrim
        ui_.drawHorizontalGradient(cx, heroY, cw * 3 / 4, heroH, {10, 10, 13, 245}, {10, 10, 13, 40});
        ui_.drawVerticalGradient(cx, heroY + heroH - 120, cw, 120, {10, 10, 13, 0}, {10, 10, 13, 245});
        ui_.strokeRect(cx, heroY, cw, heroH, 1, Palette::Border);

        ui_.drawText("RECOMANDAREA ZILEI", cx + 36, heroY + 30, 16, true, Palette::Red);
        ui_.drawText(hero.title, cx + 36, heroY + 56, 44, true, Palette::Text, cw - 320);

        std::string meta;
        if (hero.year > 0) meta += std::to_string(hero.year);
        if (!hero.duration.empty()) meta += "  •  " + hero.duration;
        if (!hero.genres.empty()) meta += "  •  " + joinGenres(hero.genres, 3);
        if (!hero.quality.empty()) meta += "  •  " + hero.quality;

        if (hero.rating > 0.0) {
            ui_.fillRect(cx + 36, heroY + 118, 68, 30, {10, 10, 13, 220});
            ui_.strokeRect(cx + 36, heroY + 118, 68, 30, 1, Palette::Gold);
            ui_.drawText("★ " + formatRating(hero.rating), cx + 44, heroY + 123, 17, true, Palette::Gold);
            ui_.drawText(meta, cx + 118, heroY + 123, 19, false, Palette::Muted, cw - 420);
        } else {
            ui_.drawText(meta, cx + 36, heroY + 123, 19, false, Palette::Muted, cw - 320);
        }

        ui_.drawTextWrapped(hero.description, cx + 36, heroY + 166, 760, 3, 20, false, {212, 212, 220, 255}, 8);

        bool btnPlayFocus = !sidebarFocused_ && heroFocused_ && heroButtonIndex_ == 0;
        bool btnDetFocus  = !sidebarFocused_ && heroFocused_ && heroButtonIndex_ == 1;
        bool btnFavFocus  = !sidebarFocused_ && heroFocused_ && heroButtonIndex_ == 2;
        bool fav = isFavorite("movie", hero.slug);

        ui_.drawButton("▶  Redă acum", cx + 36, heroY + 324, 220, 56, btnPlayFocus, true);
        ui_.drawButton("Detalii", cx + 276, heroY + 324, 170, 56, btnDetFocus, false);
        ui_.drawButton(fav ? "★ În Favorite" : "☆ Favorite", cx + 466, heroY + 324, 190, 56, btnFavFocus, false);
    }

    // Horizontal Carousel Rows below Hero
    int rowsTopY = heroY + heroH + 26;
    int startRow = heroFocused_ ? 0 : std::max(0, homeRowIndex_);

    for (int r = startRow; r < static_cast<int>(homeRows_.size()); ++r) {
        int ry = rowsTopY + (r - startRow) * 400;
        if (ry > UiRenderer::kScreenH - 120) break;

        const auto& row = homeRows_[r];
        ui_.drawText(row.title, cx, ry, 26, true, Palette::Text);

        int selCol = homeColIndices_[r];
        int visibleStart = std::max(0, selCol - 2);
        if (visibleStart + 6 > static_cast<int>(row.items.size())) {
            visibleStart = std::max(0, static_cast<int>(row.items.size()) - 6);
        }

        for (int i = 0; i < 6 && visibleStart + i < static_cast<int>(row.items.size()); ++i) {
            int idx = visibleStart + i;
            const auto& card = row.items[idx];
            int px = cx + i * (kPosterW + kGridGapX);
            int py = ry + 42;
            bool focused = !sidebarFocused_ && !heroFocused_ && (r == homeRowIndex_) && (idx == selCol);
            ui_.drawPosterCard(card, px, py, kPosterW, kPosterH, focused, isFavorite(card.kind, card.slug), imageCache_);
        }
    }

    ui_.drawFooterHints({{"X", "Selectează"}, {"O", "Meniu"}, {"□", "Favorite"}, {"△", "Reîncarcă live"}});
}

void App::renderMoviesScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    int cw = UiRenderer::kScreenW - cx - UiRenderer::kSafeMargin;

    ui_.drawText("Filme", cx, UiRenderer::kSafeMargin, 36, true, Palette::Text);

    // Horizontal genre filter bar
    int gx = cx;
    int gy = UiRenderer::kSafeMargin + 56;
    int startGenre = std::max(0, movieGenreIndex_ - 3);
    for (int i = startGenre; i < static_cast<int>(movieGenres_.size()); ++i) {
        const std::string& g = movieGenres_[i];
        int bw = ui_.measureTextWidth(g, 18, true) + 34;
        if (gx + bw > cx + cw) break;

        bool active = (i == movieGenreIndex_);
        bool focused = !sidebarFocused_ && genreBarFocused_ && active;
        ui_.fillRect(gx, gy, bw, 40, active ? Palette::Red : Palette::Card);
        ui_.strokeRect(gx, gy, bw, 40, focused ? 3 : 1, focused ? Palette::Text : (active ? Palette::Red : Palette::Border));
        ui_.drawTextCentered(g, gx + bw / 2, gy + 9, 18, true, Palette::Text);
        gx += bw + 12;
    }

    const auto& list = currentFilteredMovies();
    if (list.empty()) {
        ui_.drawText(catalogLoading_.load() ? "Se încarcă filmele..." : "Nu există filme pentru filtrul ales.",
                     cx, gy + 120, 24, false, Palette::Muted);
    } else {
        int gridTop = gy + 66;
        for (int visRow = 0; visRow < 2; ++visRow) {
            int rowIdx = movieGridScrollRow_ + visRow;
            for (int col = 0; col < kGridCols; ++col) {
                int idx = rowIdx * kGridCols + col;
                if (idx >= static_cast<int>(list.size())) break;
                int px = cx + col * (kPosterW + kGridGapX);
                int py = gridTop + visRow * (kPosterH + kGridGapY);
                bool focused = !sidebarFocused_ && !genreBarFocused_ && (idx == movieGridIndex_);
                ui_.drawPosterCard(list[idx], px, py, kPosterW, kPosterH, focused, isFavorite("movie", list[idx].slug), imageCache_);
            }
        }
    }

    ui_.drawFooterHints({{"X", "Detalii"}, {"L1/R1", "Gen"}, {"L2/R2", "Pagină"}, {"□", "Favorite"}, {"△", "Reîncarcă"}});
}

void App::renderSeriesScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    int cw = UiRenderer::kScreenW - cx - UiRenderer::kSafeMargin;

    ui_.drawText("Seriale", cx, UiRenderer::kSafeMargin, 36, true, Palette::Text);

    int gx = cx;
    int gy = UiRenderer::kSafeMargin + 56;
    int startGenre = std::max(0, seriesGenreIndex_ - 3);
    for (int i = startGenre; i < static_cast<int>(seriesGenres_.size()); ++i) {
        const std::string& g = seriesGenres_[i];
        int bw = ui_.measureTextWidth(g, 18, true) + 34;
        if (gx + bw > cx + cw) break;

        bool active = (i == seriesGenreIndex_);
        bool focused = !sidebarFocused_ && genreBarFocused_ && active;
        ui_.fillRect(gx, gy, bw, 40, active ? Palette::Red : Palette::Card);
        ui_.strokeRect(gx, gy, bw, 40, focused ? 3 : 1, focused ? Palette::Text : (active ? Palette::Red : Palette::Border));
        ui_.drawTextCentered(g, gx + bw / 2, gy + 9, 18, true, Palette::Text);
        gx += bw + 12;
    }

    const auto& list = currentFilteredSeries();
    if (list.empty()) {
        ui_.drawText(catalogLoading_.load() ? "Se încarcă serialele..." : "Nu există seriale pentru filtrul ales.",
                     cx, gy + 120, 24, false, Palette::Muted);
    } else {
        int gridTop = gy + 66;
        for (int visRow = 0; visRow < 2; ++visRow) {
            int rowIdx = seriesGridScrollRow_ + visRow;
            for (int col = 0; col < kGridCols; ++col) {
                int idx = rowIdx * kGridCols + col;
                if (idx >= static_cast<int>(list.size())) break;
                int px = cx + col * (kPosterW + kGridGapX);
                int py = gridTop + visRow * (kPosterH + kGridGapY);
                bool focused = !sidebarFocused_ && !genreBarFocused_ && (idx == seriesGridIndex_);
                ui_.drawPosterCard(list[idx], px, py, kPosterW, kPosterH, focused, isFavorite("series", list[idx].slug), imageCache_);
            }
        }
    }

    ui_.drawFooterHints({{"X", "Episoade"}, {"L1/R1", "Gen"}, {"L2/R2", "Pagină"}, {"□", "Favorite"}, {"△", "Reîncarcă"}});
}

void App::renderSearchScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    int cw = UiRenderer::kScreenW - cx - UiRenderer::kSafeMargin;

    ui_.drawText("Căutare", cx, UiRenderer::kSafeMargin, 36, true, Palette::Text);

    // Search input box
    int inputY = UiRenderer::kSafeMargin + 52;
    ui_.fillRect(cx, inputY, cw, 58, Palette::Card);
    ui_.strokeRect(cx, inputY, cw, 58, 2, !searchInResults_ ? Palette::Red : Palette::Border);
    std::string displayQ = searchQuery_.empty() ? "Scrie un titlu de film sau serial..." : (searchQuery_ + "_");
    ui_.drawText(displayQ, cx + 22, inputY + 15, 24, !searchQuery_.empty(),
                 searchQuery_.empty() ? Palette::Muted : Palette::Text, cw - 44);

    // On-screen DualShock 4 virtual keyboard
    int kbTop = inputY + 74;
    for (size_t r = 0; r < kKeyboardRows.size(); ++r) {
        const auto& row = kKeyboardRows[r];
        int keyX = cx;
        int keyY = kbTop + static_cast<int>(r) * 58;
        for (size_t c = 0; c < row.size(); ++c) {
            int keyW = (r == 4 && c > 0) ? 168 : 88;
            bool focused = !sidebarFocused_ && !searchInResults_ && (static_cast<int>(r) == kbRow_) && (static_cast<int>(c) == kbCol_);
            bool isAction = (row[c] == "CAUTĂ");
            ui_.fillRect(keyX, keyY, keyW, 48, focused ? Palette::Red : (isAction ? SDL_Color{45, 20, 24, 255} : Palette::Card));
            ui_.strokeRect(keyX, keyY, keyW, 48, focused ? 3 : 1, focused ? Palette::Text : Palette::Border);
            ui_.drawTextCentered(row[c], keyX + keyW / 2, keyY + 12, 20, true, Palette::Text);
            keyX += keyW + 10;
        }
    }

    // Live results strip/grid underneath keyboard
    int resTop = kbTop + 312;
    std::string resTitle = "Rezultate (" + std::to_string(searchResults_.size()) + ")";
    if (searchLoading_.load()) resTitle += " — se caută live...";
    ui_.drawText(resTitle, cx, resTop, 24, true, Palette::Text);

    int cardsY = resTop + 42;
    int startRow = searchScrollRow_;
    for (int col = 0; col < kGridCols; ++col) {
        int idx = startRow * kGridCols + col;
        if (idx >= static_cast<int>(searchResults_.size())) break;
        int px = cx + col * (kPosterW + kGridGapX);
        bool focused = !sidebarFocused_ && searchInResults_ && (idx == searchResultIndex_);
        ui_.drawPosterCard(searchResults_[idx], px, cardsY, kPosterW, kPosterH, focused,
                           isFavorite(searchResults_[idx].kind, searchResults_[idx].slug), imageCache_);
    }

    ui_.drawFooterHints({{"X", "Tastează / Deschide"}, {"O", "Meniu"}, {"□", "Favorite"}});
}

void App::renderFavoritesScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    ui_.drawText("Favorite (" + std::to_string(favorites_.size()) + ")", cx, UiRenderer::kSafeMargin, 36, true, Palette::Text);

    if (favorites_.empty()) {
        ui_.drawText("Nu ai adăugat încă niciun titlu la Favorite.", cx, 220, 26, false, Palette::Muted);
        ui_.drawText("Apasă □ (Square) pe orice film sau serial pentru a-l salva aici.", cx, 264, 20, false, Palette::Muted);
    } else {
        int gridTop = UiRenderer::kSafeMargin + 74;
        for (int visRow = 0; visRow < 2; ++visRow) {
            int rowIdx = favGridScrollRow_ + visRow;
            for (int col = 0; col < kGridCols; ++col) {
                int idx = rowIdx * kGridCols + col;
                if (idx >= static_cast<int>(favorites_.size())) break;
                const auto& f = favorites_[idx];
                MediaCard c;
                c.kind = f.kind; c.id = f.id; c.slug = f.slug; c.title = f.title;
                c.year = f.year; c.rating = f.rating; c.posterUrl = f.posterUrl;
                c.quality = (f.kind == "series") ? "SERIAL" : "HD";
                int px = cx + col * (kPosterW + kGridGapX);
                int py = gridTop + visRow * (kPosterH + kGridGapY);
                bool focused = !sidebarFocused_ && (idx == favGridIndex_);
                ui_.drawPosterCard(c, px, py, kPosterW, kPosterH, focused, true, imageCache_);
            }
        }
    }

    ui_.drawFooterHints({{"X", "Deschide"}, {"□", "Elimină din Favorite"}, {"O", "Meniu"}});
}

void App::renderHistoryScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    ui_.drawText("Istoric vizionare (" + std::to_string(history_.size()) + ")", cx, UiRenderer::kSafeMargin, 36, true, Palette::Text);

    if (history_.empty()) {
        ui_.drawText("Istoricul tău este gol. Pornește un film sau serial pentru reluare automată.", cx, 220, 24, false, Palette::Muted);
    } else {
        int gridTop = UiRenderer::kSafeMargin + 74;
        for (int visRow = 0; visRow < 2; ++visRow) {
            int rowIdx = histGridScrollRow_ + visRow;
            for (int col = 0; col < kGridCols; ++col) {
                int idx = rowIdx * kGridCols + col;
                if (idx >= static_cast<int>(history_.size())) break;
                const auto& h = history_[idx];
                MediaCard c;
                c.kind = h.kind; c.id = h.id; c.slug = h.slug; c.title = h.title;
                c.posterUrl = h.posterUrl; c.progress = h.progressRatio();
                c.quality = (h.kind == "series") ? "SERIAL" : "RELUARE";
                c.subtitleLabel = (h.kind == "series" && h.episodeNumber > 0)
                    ? (formatSeasonEp(h.seasonNumber, h.episodeNumber) + " • " + formatDurationSeconds(h.positionSec))
                    : formatDurationSeconds(h.positionSec);

                int px = cx + col * (kPosterW + kGridGapX);
                int py = gridTop + visRow * (kPosterH + kGridGapY);
                bool focused = !sidebarFocused_ && (idx == histGridIndex_);
                ui_.drawPosterCard(c, px, py, kPosterW, kPosterH, focused, isFavorite(h.kind, h.slug), imageCache_);
            }
        }
    }

    ui_.drawFooterHints({{"X", "Reia vizionarea"}, {"□", "Favorite"}, {"O", "Meniu"}});
}

void App::renderSettingsScreen() {
    int cx = UiRenderer::kSidebarW + 36;
    int cw = 980;
    ui_.drawText("Setări", cx, UiRenderer::kSafeMargin, 36, true, Palette::Text);

    const char* szLabel = (settings_.subtitleSize == SubtitleSize::Small) ? "Mic"
                        : (settings_.subtitleSize == SubtitleSize::Large ? "Mare" : "Mediu");

    struct SettingRow {
        std::string title;
        std::string desc;
        std::string value;
    };
    std::vector<SettingRow> rows = {
        {"Sursă stream implicită", "Alege între redare Directă (cu fallback automat Proxy >8s) sau Proxy HLS ZonaFilme",
            settings_.defaultUseProxy ? "Proxy HLS" : "Direct (Auto Fallback)"},
        {"Mărime subtitrare", "Dimensiunea fontului pentru subtitrările românești (.vtt / .srt)", szLabel},
        {"Subtitrări implicite", "Afișează automat subtitrările românești la pornirea playerului",
            settings_.subtitlesEnabled ? "Pornit" : "Oprit"},
        {"Șterge cache postere", "Eliberează imaginile salvate în /data/zonafilme/cache/ și memoria VRAM",
            std::to_string(imageCache_.loadedCount()) + " în memorie"},
        {"Reîncarcă catalogul live", "Descarcă din nou lista actualizată de filme și seriale de pe zonafilme.com",
            std::to_string(movies_.size()) + " filme / " + std::to_string(seriesList_.size()) + " seriale"}
    };

    int startY = UiRenderer::kSafeMargin + 84;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        int ry = startY + i * 108;
        bool focused = !sidebarFocused_ && (i == settingsIndex_);
        ui_.fillRect(cx, ry, cw, 92, focused ? Palette::CardHover : Palette::Card);
        ui_.strokeRect(cx, ry, cw, 92, focused ? 3 : 1, focused ? Palette::Red : Palette::Border);

        ui_.drawText(rows[i].title, cx + 26, ry + 18, 24, true, Palette::Text);
        ui_.drawText(rows[i].desc, cx + 26, ry + 52, 17, false, Palette::Muted, cw - 300);
        ui_.drawText(rows[i].value, cx + cw - ui_.measureTextWidth(rows[i].value, 20, true) - 26, ry + 34, 20, true,
                     focused ? Palette::Gold : Palette::Text);
    }

    int infoY = startY + static_cast<int>(rows.size()) * 108 + 26;
    ui_.drawText("ZonaFilme PS4  •  Versiune 1.0.1 (01.01)  •  TITLE_ID: ZNFL00001  •  Date: " + dataDir_,
                 cx, infoY, 18, false, Palette::Muted);
    if (!activeAnnouncementTitle_.empty() || !activeAnnouncementMsg_.empty()) {
        std::string ann = activeAnnouncementTitle_;
        if (!activeAnnouncementMsg_.empty()) {
            if (!ann.empty()) ann += " — ";
            ann += activeAnnouncementMsg_;
        }
        ui_.fillRect(cx, infoY + 38, cw, 52, {28, 16, 18, 240});
        ui_.strokeRect(cx, infoY + 38, cw, 52, 1, Palette::Red);
        ui_.drawText("ANUNȚ LIVE: " + ann, cx + 20, infoY + 52, 18, false, Palette::Text, cw - 40);
    }

    ui_.drawFooterHints({{"X", "Modifică / Execută"}, {"O", "Meniu"}});
}

void App::renderMovieDetailScreen() {
    // Fullscreen backdrop with dark gradient overlay
    SDL_Texture* bg = imageCache_.getTexture(!activeMovie_.backdropUrl.empty() ? activeMovie_.backdropUrl : activeMovie_.posterUrl);
    if (bg) {
        SDL_Rect dst{0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH};
        SDL_RenderCopy(renderer_, bg, nullptr, &dst);
    }
    ui_.drawHorizontalGradient(0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH, {10, 10, 13, 250}, {10, 10, 13, 185});
    ui_.drawVerticalGradient(0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH, {10, 10, 13, 110}, {10, 10, 13, 250});

    int x = UiRenderer::kSafeMargin + 40;
    int y = UiRenderer::kSafeMargin + 70;

    // 2:3 Poster on the left
    MediaCard posterCard = movieToCard(activeMovie_);
    ui_.drawPosterCard(posterCard, x, y, 320, 480, false, isFavorite("movie", activeMovie_.slug), imageCache_);

    int tx = x + 370;
    int tw = UiRenderer::kScreenW - tx - UiRenderer::kSafeMargin - 40;

    ui_.drawText(activeMovie_.title, tx, y, 50, true, Palette::Text, tw);

    std::string meta;
    if (activeMovie_.year > 0) meta += std::to_string(activeMovie_.year);
    if (!activeMovie_.duration.empty()) meta += "  •  " + activeMovie_.duration;
    if (!activeMovie_.quality.empty()) meta += "  •  " + activeMovie_.quality;
    if (activeMovie_.hasSubtitle) meta += "  •  Subtitrat RO";
    if (activeMovie_.isDubbed) meta += "  •  Dublat RO";

    int metaY = y + 72;
    if (activeMovie_.rating > 0.0) {
        ui_.fillRect(tx, metaY, 76, 34, {22, 22, 28, 230});
        ui_.strokeRect(tx, metaY, 76, 34, 1, Palette::Gold);
        ui_.drawText("★ " + formatRating(activeMovie_.rating), tx + 10, metaY + 6, 19, true, Palette::Gold);
        ui_.drawText(meta, tx + 94, metaY + 6, 21, false, Palette::Muted, tw - 94);
    } else {
        ui_.drawText(meta, tx, metaY + 6, 21, false, Palette::Muted, tw);
    }

    if (!activeMovie_.genres.empty()) {
        ui_.drawText("Genuri: " + joinGenres(activeMovie_.genres, 5), tx, metaY + 52, 20, false, Palette::Text, tw);
    }
    if (!activeMovie_.cast.empty()) {
        ui_.drawText("Distribuție: " + activeMovie_.cast, tx, metaY + 86, 19, false, Palette::Muted, tw);
    }

    ui_.drawTextWrapped(activeMovie_.description, tx, metaY + 136, tw, 6, 22, false, {228, 228, 234, 255}, 10);

    // Play / Resume CTA + Favorite + Back
    std::string playLbl = "▶  Redă acum";
    if (const HistoryItem* h = findHistory("movie", activeMovie_.slug)) {
        if (h->isResumable()) {
            playLbl = "▶  Continuă (" + formatDurationSeconds(h->positionSec) + ")";
        }
    }
    bool fav = isFavorite("movie", activeMovie_.slug);
    int btnY = y + 416;
    ui_.drawButton(playLbl, tx, btnY, 290, 62, movieDetailBtn_ == 0, true);
    ui_.drawButton(fav ? "★ În Favorite" : "☆ Favorite", tx + 312, btnY, 210, 62, movieDetailBtn_ == 1, false);
    ui_.drawButton("Înapoi", tx + 544, btnY, 160, 62, movieDetailBtn_ == 2, false);

    ui_.drawFooterHints({{"X", "Selectează"}, {"O", "Înapoi"}, {"□", "Favorite"}});
}

void App::renderSeriesDetailScreen() {
    SDL_Texture* bg = imageCache_.getTexture(!activeSeries_.backdropUrl.empty() ? activeSeries_.backdropUrl : activeSeries_.posterUrl);
    if (bg) {
        SDL_Rect dst{0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH};
        SDL_RenderCopy(renderer_, bg, nullptr, &dst);
    }
    ui_.drawHorizontalGradient(0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH, {10, 10, 13, 252}, {10, 10, 13, 200});

    int x = UiRenderer::kSafeMargin + 20;
    int y = UiRenderer::kSafeMargin + 20;

    // Left column: Poster + Series summary
    MediaCard posterCard = seriesToCard(activeSeries_);
    ui_.drawPosterCard(posterCard, x, y, 260, 390, false, isFavorite("series", activeSeries_.slug), imageCache_);
    ui_.drawText(activeSeries_.title, x, y + 412, 32, true, Palette::Text, 480);

    std::string meta;
    if (activeSeries_.year > 0) meta += std::to_string(activeSeries_.year);
    if (activeSeries_.rating > 0.0) meta += "  •  ★ " + formatRating(activeSeries_.rating);
    if (!activeSeries_.genres.empty()) meta += "  •  " + joinGenres(activeSeries_.genres, 3);
    ui_.drawText(meta, x, y + 458, 19, false, Palette::Gold, 480);
    ui_.drawTextWrapped(activeSeries_.description, x, y + 498, 480, 9, 19, false, Palette::Muted, 8);

    // Right column: Season tabs + Episode list
    int rx = x + 530;
    int rw = UiRenderer::kScreenW - rx - UiRenderer::kSafeMargin - 20;

    // Season Selector Bar
    int sx = rx;
    for (int i = 0; i < static_cast<int>(activeSeasons_.size()); ++i) {
        std::string lbl = "Sezonul " + std::to_string(activeSeasons_[i]);
        int bw = ui_.measureTextWidth(lbl, 20, true) + 36;
        bool active = (i == selectedSeasonIdx_);
        bool focused = seriesFocusSeasonBar_ && active;
        ui_.fillRect(sx, y, bw, 46, active ? Palette::Red : Palette::Card);
        ui_.strokeRect(sx, y, bw, 46, focused ? 3 : 1, focused ? Palette::Text : (active ? Palette::Red : Palette::Border));
        ui_.drawTextCentered(lbl, sx + bw / 2, y + 11, 20, true, Palette::Text);
        sx += bw + 14;
    }

    int seasonNum = activeSeasons_.empty() ? 1 : activeSeasons_[selectedSeasonIdx_];
    auto eps = episodesForSeason(activeSeries_, seasonNum);

    int listTop = y + 70;
    if (eps.empty()) {
        ui_.drawText("Se încarcă episoadele...", rx, listTop + 40, 24, false, Palette::Muted);
    } else {
        for (int vis = 0; vis < 7; ++vis) {
            int idx = episodeScrollOffset_ + vis;
            if (idx >= static_cast<int>(eps.size())) break;
            const auto& ep = eps[idx];
            int ey = listTop + vis * 112;
            bool focused = !seriesFocusSeasonBar_ && (idx == selectedEpisodeIdx_);

            ui_.fillRect(rx, ey, rw, 96, focused ? Palette::CardHover : Palette::Card);
            ui_.strokeRect(rx, ey, rw, 96, focused ? 3 : 1, focused ? Palette::Red : Palette::Border);

            std::string epCode = formatSeasonEp(ep.seasonNumber, ep.episodeNumber);
            ui_.fillRect(rx + 20, ey + 24, 96, 48, focused ? Palette::Red : SDL_Color{34, 34, 44, 255});
            ui_.drawTextCentered(epCode, rx + 68, ey + 36, 20, true, Palette::Text);

            std::string epTitle = ep.title.empty() ? ("Episodul " + std::to_string(ep.episodeNumber)) : ep.title;
            ui_.drawText(epTitle, rx + 136, ey + 20, 24, true, Palette::Text, rw - 290);

            std::string epSub = ep.duration.empty() ? "HD • Subtitrat RO" : (ep.duration + "  •  Subtitrat RO");
            const HistoryItem* hist = findHistory("series", activeSeries_.slug, ep.id);
            if (hist && hist->isResumable()) {
                epSub += "  •  Reluare " + formatDurationSeconds(hist->positionSec);
            }
            ui_.drawText(epSub, rx + 136, ey + 54, 17, false, Palette::Muted, rw - 290);

            // Action badge on right
            std::string playTag = focused ? "▶ Redă" : "Redă";
            ui_.drawText(playTag, rx + rw - 110, ey + 34, 20, true, focused ? Palette::Red : Palette::Muted);

            // Progress bar inside episode row if partially watched
            if (hist && hist->progressRatio() > 0.01f) {
                ui_.fillRect(rx, ey + 90, rw, 6, {55, 55, 68, 220});
                ui_.fillRect(rx, ey + 90, static_cast<int>(rw * hist->progressRatio()), 6, Palette::Red);
            }
        }
    }

    ui_.drawFooterHints({{"X", "Redă episod"}, {"L1/R1", "Sezon"}, {"□", "Favorite"}, {"O", "Înapoi"}});
}

void App::renderPlayerScreen() {
    player_.render(renderer_, UiRenderer::kScreenW, UiRenderer::kScreenH);

    PlayerState st = player_.state();
    StreamInfo info = player_.streamInfo();

    // Loading / Error overlay while opening or on stream failure
    if (st == PlayerState::Opening) {
        ui_.fillRect(0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH, {0, 0, 0, 140});
        std::string msg = info.usingProxy
            ? "Se deschide fluxul prin Proxy HLS zonafilme.com..."
            : "Se deschide fluxul video...";
        ui_.drawTextCentered(msg, UiRenderer::kScreenW / 2, UiRenderer::kScreenH / 2 - 20, 30, true, Palette::Text);
        ui_.drawTextCentered("Apasă □ pentru comutare Direct ↔ Proxy sau O pentru ieșire",
                             UiRenderer::kScreenW / 2, UiRenderer::kScreenH / 2 + 28, 20, false, Palette::Muted);
        return;
    }

    if (st == PlayerState::Error) {
        ui_.fillRect(0, 0, UiRenderer::kScreenW, UiRenderer::kScreenH, {10, 10, 13, 225});
        ui_.drawTextCentered("Eroare la redarea fluxului video", UiRenderer::kScreenW / 2, UiRenderer::kScreenH / 2 - 54, 34, true, Palette::Red);
        ui_.drawTextCentered(info.errorMessage, UiRenderer::kScreenW / 2, UiRenderer::kScreenH / 2, 22, false, Palette::Text, 1200);
        ui_.drawTextCentered("Apasă □ pentru a încerca cealaltă sursă (Direct ↔ Proxy) sau O pentru a reveni",
                             UiRenderer::kScreenW / 2, UiRenderer::kScreenH / 2 + 54, 20, false, Palette::Muted);
        return;
    }

    double curSec = player_.currentTimeSec();
    double durSec = player_.durationSec();

    // Romanian Subtitles rendering (multi-cue overlapping support, exact 0-based sync with zonafilme.com)
    size_t cueCount = 0;
    if (settings_.subtitlesEnabled) {
        std::vector<std::string> activeLines;
        {
            std::lock_guard<std::mutex> lock(subtitleMutex_);
            cueCount = subtitleTrack_.count();
            activeLines = subtitleTrack_.findActiveLines(curSec, subtitleOffsetSec_);
        }
        if (!activeLines.empty()) {
            ui_.drawSubtitles(activeLines, settings_.subtitleSize);
        }
    } else {
        std::lock_guard<std::mutex> lock(subtitleMutex_);
        cueCount = subtitleTrack_.count();
    }

    // OSD overlay — strictly hidden during normal playback unless user triggers it
    if (osdVisible_) {
        std::string subHeader;
        if (playingKind_ == "series") {
            subHeader = formatSeasonEp(playingSeason_, playingEpisodeNum_);
            if (!playingEpisodeTitle_.empty()) subHeader += " — " + playingEpisodeTitle_;
        }
        ui_.drawPlayerOsd(
            playingTitle_,
            subHeader,
            curSec,
            durSec,
            player_.isPaused(),
            info,
            settings_.subtitlesEnabled,
            settings_.subtitleSize,
            subtitleOffsetSec_,
            cueCount,
            osdDetailsExpanded_
        );
    }
}

} // namespace zonafilme
