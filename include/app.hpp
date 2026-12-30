#pragma once

#include "api_client.hpp"
#include "image_cache.hpp"
#include "media_player.hpp"
#include "models.hpp"
#include "storage.hpp"
#include "subtitle_parser.hpp"
#include "ui_renderer.hpp"
#include <SDL2/SDL.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace zonafilme {

enum class SidebarTab {
    Home = 0,
    Movies = 1,
    Series = 2,
    Search = 3,
    Favorites = 4,
    History = 5,
    Settings = 6
};

enum class ScreenMode {
    Browse,
    MovieDetail,
    SeriesDetail,
    Player
};

enum class NavAction {
    None,
    Up,
    Down,
    Left,
    Right,
    Cross,
    Circle,
    Square,
    Triangle,
    L1,
    R1,
    L2,
    R2,
    Options
};

class App {
public:
    App(const std::string& dataDir, const std::string& assetsDir);
    ~App();

    bool init();
    void run();
    void shutdown();

private:
    struct HomeRow {
        std::string title;
        std::vector<MediaCard> items;
    };

    // Input & auto-repeat
    void pollEvents();
    void handleAction(NavAction action);
    void handleMenuAction(NavAction action);
    void handleBrowseAction(NavAction action);
    void handleMovieDetailAction(NavAction action);
    void handleSeriesDetailAction(NavAction action);
    void handlePlayerAction(NavAction action);
    void updateAnalogAndRepeat();

    // Data loading
    void startCatalogReload();
    void rebuildDerivedLists();
    void triggerSearch(const std::string& query);
    void openMediaCard(const MediaCard& card);
    void startPlaybackMovie(const Movie& movie, bool resume);
    void startPlaybackEpisode(const Series& series, const Episode& ep, bool resume);
    void fetchSubtitleAsync(const std::string& movieSlug, const std::string& directSubUrl);
    void enqueueBgTask(std::function<void()> task);
    void startBgWorker();
    void stopBgWorker();
    void ensureVisitorIdentity();

    // Favorites & History
    bool isFavorite(const std::string& kind, const std::string& slug) const;
    void toggleFavoriteCurrent();
    void toggleFavoriteCard(const MediaCard& card);
    const HistoryItem* findHistory(const std::string& kind, const std::string& slug, const std::string& episodeId = "") const;
    void saveCurrentPlaybackProgress(bool force);
    void showToast(const std::string& msg, uint64_t durationMs = 2800);

    // Rendering
    void renderFrame();
    void renderHomeScreen();
    void renderMoviesScreen();
    void renderSeriesScreen();
    void renderSearchScreen();
    void renderFavoritesScreen();
    void renderHistoryScreen();
    void renderSettingsScreen();
    void renderMovieDetailScreen();
    void renderSeriesDetailScreen();
    void renderPlayerScreen();

    // Helpers
    const Movie* findMovieBySlug(const std::string& slug) const;
    const Series* findSeriesBySlug(const std::string& slug) const;
    MediaCard movieToCard(const Movie& m) const;
    MediaCard seriesToCard(const Series& s) const;
    void rebuildFilteredMovies();
    void rebuildFilteredSeries();
    const std::vector<MediaCard>& currentFilteredMovies() const;
    const std::vector<MediaCard>& currentFilteredSeries() const;
    void updatePlayerOsdLifecycle();

    std::string dataDir_;
    std::string assetsDir_;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_GameController* controller_ = nullptr;

    ApiClient api_;
    Storage storage_;
    ImageCache imageCache_;
    MediaPlayer player_;
    UiRenderer ui_;

    bool running_ = false;
    ScreenMode screen_ = ScreenMode::Browse;
    SidebarTab tab_ = SidebarTab::Home;
    bool sidebarFocused_ = false;
    int sidebarIndex_ = 0;

    // Catalog data (guarded when background fetch writes)
    mutable std::mutex dataMutex_;
    std::vector<Movie> movies_;
    std::vector<Series> seriesList_;
    std::vector<std::string> movieGenres_;
    std::vector<std::string> seriesGenres_;
    std::vector<HomeRow> homeRows_;
    std::atomic<bool> catalogLoading_{false};
    std::string catalogStatus_;
    std::vector<Movie> pendingMovies_;
    std::vector<Series> pendingSeries_;
    bool pendingMoviesOk_ = false;
    bool pendingSeriesOk_ = false;
    std::string pendingCatalogStatus_;
    std::string pendingAnnouncementTitle_;
    std::string pendingAnnouncementMsg_;
    std::string activeAnnouncementTitle_;
    std::string activeAnnouncementMsg_;
    std::thread catalogThread_;
    bool catalogDirty_ = false;
    std::vector<MediaCard> cachedFilteredMovies_;
    std::vector<MediaCard> cachedFilteredSeries_;

    // Persistent user state
    std::vector<FavoriteItem> favorites_;
    std::vector<HistoryItem> history_;
    AppSettings settings_;

    // Home navigation
    bool heroFocused_ = true;
    int heroButtonIndex_ = 0; // 0: Reda acum, 1: Detalii, 2: Favorite
    int homeRowIndex_ = 0;
    std::vector<int> homeColIndices_;

    // Movies / Series / Favorites / History grids (6 posters per row)
    static constexpr int kGridCols = 6;
    bool genreBarFocused_ = false;
    int movieGenreIndex_ = 0;
    int movieGridIndex_ = 0;
    int movieGridScrollRow_ = 0;

    int seriesGenreIndex_ = 0;
    int seriesGridIndex_ = 0;
    int seriesGridScrollRow_ = 0;

    int favGridIndex_ = 0;
    int favGridScrollRow_ = 0;

    int histGridIndex_ = 0;
    int histGridScrollRow_ = 0;

    // Search screen & virtual keyboard
    std::string searchQuery_;
    bool searchInResults_ = false;
    int kbRow_ = 0;
    int kbCol_ = 0;
    int searchResultIndex_ = 0;
    int searchScrollRow_ = 0;
    std::vector<MediaCard> searchResults_;
    std::atomic<bool> searchLoading_{false};
    std::thread searchThread_;
    std::mutex searchMutex_;
    bool searchDirty_ = false;
    std::vector<MediaCard> pendingSearchResults_;

    // Settings screen
    int settingsIndex_ = 0;

    // Detail views
    Movie activeMovie_;
    int movieDetailBtn_ = 0; // 0: Play/Resume, 1: Favorite, 2: Back

    Series activeSeries_;
    std::vector<int> activeSeasons_;
    int selectedSeasonIdx_ = 0;
    int selectedEpisodeIdx_ = 0;
    int episodeScrollOffset_ = 0;
    bool seriesFocusSeasonBar_ = false;
    std::thread detailThread_;
    std::mutex detailMutex_;
    bool detailSeriesPending_ = false;
    Series pendingSeriesDetail_;

    // Active playback context
    std::string playingKind_; // "movie" or "series"
    std::string playingId_;
    std::string playingSlug_;
    std::string playingTitle_;
    std::string playingPoster_;
    std::string playingEpisodeId_;
    int playingSeason_ = 0;
    int playingEpisodeNum_ = 0;
    std::string playingEpisodeTitle_;

    // Player OSD & subtitles
    bool osdVisible_ = false;
    bool osdDetailsExpanded_ = false;
    bool osdInitialHidden_ = false;
    uint64_t osdHideAtMs_ = 0;
    uint64_t playbackStartMs_ = 0;
    uint64_t lastProgressSaveMs_ = 0;
    uint64_t lastLivePingMs_ = 0;

    std::string visitorId_;
    std::string sessionId_;

    std::mutex subtitleMutex_;
    SubtitleTrack subtitleTrack_;
    double subtitleOffsetSec_ = 0.0;
    std::atomic<uint64_t> subtitleReqId_{0};

    // Single persistent background worker for non-blocking subtitles & live-stats/views pings
    std::mutex bgMutex_;
    std::condition_variable bgCv_;
    std::deque<std::function<void()>> bgQueue_;
    std::atomic<bool> bgStop_{false};
    std::thread bgWorker_;

    // Toast notification
    std::string toastMsg_;
    uint64_t toastUntilMs_ = 0;

    // Directional auto-repeat
    NavAction heldDir_ = NavAction::None;
    uint64_t heldSinceMs_ = 0;
    uint64_t lastRepeatMs_ = 0;
    bool stickNeutral_ = true;
};

} // namespace zonafilme
