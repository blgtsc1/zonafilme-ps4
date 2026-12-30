#pragma once

#include "image_cache.hpp"
#include "media_player.hpp"
#include "models.hpp"
#include "subtitle_parser.hpp"
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace zonafilme {

struct Palette {
    static constexpr SDL_Color Bg        = {10, 10, 13, 255};    // #0A0A0D
    static constexpr SDL_Color Card      = {22, 22, 28, 255};    // #16161C
    static constexpr SDL_Color CardHover = {32, 32, 42, 255};
    static constexpr SDL_Color Sidebar   = {14, 14, 18, 255};
    static constexpr SDL_Color Border    = {42, 42, 52, 255};
    static constexpr SDL_Color Red       = {229, 9, 20, 255};    // #E50914
    static constexpr SDL_Color Gold      = {245, 197, 24, 255};  // #F5C518
    static constexpr SDL_Color Text      = {245, 245, 247, 255}; // #F5F5F7
    static constexpr SDL_Color Muted     = {161, 161, 170, 255}; // #A1A1AA
    static constexpr SDL_Color Black     = {0, 0, 0, 255};
};

class UiRenderer {
public:
    static constexpr int kScreenW = 1920;
    static constexpr int kScreenH = 1080;
    static constexpr int kSafeMargin = 48;
    static constexpr int kSidebarW = 240;

    UiRenderer();
    ~UiRenderer();

    bool init(SDL_Renderer* renderer, const std::string& fontRegularPath, const std::string& fontBoldPath);
    void shutdown();

    void fillRect(int x, int y, int w, int h, SDL_Color color);
    void strokeRect(int x, int y, int w, int h, int thickness, SDL_Color color);
    void drawHorizontalGradient(int x, int y, int w, int h, SDL_Color left, SDL_Color right);
    void drawVerticalGradient(int x, int y, int w, int h, SDL_Color top, SDL_Color bottom);

    void drawText(const std::string& text, int x, int y, int sizePx, bool bold, SDL_Color color, int maxWidth = 0);
    void drawTextCentered(const std::string& text, int cx, int y, int sizePx, bool bold, SDL_Color color, int maxWidth = 0);
    void drawTextWrapped(const std::string& text, int x, int y, int w, int maxLines, int sizePx, bool bold, SDL_Color color, int lineSpacing = 6);
    int measureTextWidth(const std::string& text, int sizePx, bool bold);

    void drawSidebar(int activeIndex, bool sidebarFocused, int focusedIndex);
    void drawSidebarIcon(int index, int x, int y, int size, SDL_Color color);

    void drawPosterCard(const MediaCard& card, int x, int y, int w, int h, bool focused, bool isFav, ImageCache& cache);
    void drawButton(const std::string& label, int x, int y, int w, int h, bool focused, bool primary);
    void drawFooterHints(const std::vector<std::pair<std::string, std::string>>& hints);

    void drawToast(const std::string& message);
    void drawSubtitles(const SubtitleCue* cue, SubtitleSize size);
    void drawSubtitles(const std::vector<std::string>& lines, SubtitleSize size);
    void drawPlayerOsd(
        const std::string& title,
        const std::string& subtitleInfo,
        double currentSec,
        double durationSec,
        bool paused,
        const StreamInfo& streamInfo,
        bool subtitlesEnabled,
        SubtitleSize subSize,
        double subOffsetSec,
        size_t cueCount,
        bool showDetailsPanel
    );

private:
    TTF_Font* getFont(int sizePx, bool bold);

    struct TextCacheEntry {
        SDL_Texture* tex = nullptr;
        int w = 0;
        int h = 0;
    };

    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* gradVTex_ = nullptr;
    SDL_Texture* gradHTex_ = nullptr;
    std::string fontRegularPath_;
    std::string fontBoldPath_;
    std::unordered_map<int, TTF_Font*> fonts_;
    std::unordered_map<std::string, TextCacheEntry> textCache_;
    std::unordered_map<std::string, int> widthCache_;
    std::unordered_map<std::string, std::vector<std::string>> wrappedCache_;

    void clearTextCacheIfOversized();
};

} // namespace zonafilme
