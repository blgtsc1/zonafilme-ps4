#include "ui_renderer.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace zonafilme {

UiRenderer::UiRenderer() = default;

UiRenderer::~UiRenderer() {
    shutdown();
}

bool UiRenderer::init(SDL_Renderer* renderer, const std::string& fontRegularPath, const std::string& fontBoldPath) {
    renderer_ = renderer;
    fontRegularPath_ = fontRegularPath;
    fontBoldPath_ = fontBoldPath;

    // Create 1x64 vertical & 64x1 horizontal alpha-ramp textures for single-draw GPU gradients
    {
        uint32_t vPixels[64];
        uint32_t hPixels[64];
        for (int i = 0; i < 64; ++i) {
            uint8_t a = static_cast<uint8_t>((i * 255) / 63);
            uint32_t px = (static_cast<uint32_t>(a) << 24) | 0x00FFFFFFU;
            vPixels[i] = px;
            hPixels[i] = px;
        }
        gradVTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 64);
        if (gradVTex_) {
            SDL_UpdateTexture(gradVTex_, nullptr, vPixels, sizeof(uint32_t));
            SDL_SetTextureBlendMode(gradVTex_, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(gradVTex_, SDL_ScaleModeLinear);
        }
        gradHTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 64, 1);
        if (gradHTex_) {
            SDL_UpdateTexture(gradHTex_, nullptr, hPixels, 64 * sizeof(uint32_t));
            SDL_SetTextureBlendMode(gradHTex_, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(gradHTex_, SDL_ScaleModeLinear);
        }
    }

    // Pre-warm common UI font sizes
    const int sizes[] = {16, 18, 20, 22, 24, 28, 32, 36, 42, 46, 52};
    for (int sz : sizes) {
        getFont(sz, false);
        getFont(sz, true);
    }
    return !fonts_.empty();
}

void UiRenderer::shutdown() {
    for (auto& kv : textCache_) {
        if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
    }
    textCache_.clear();
    widthCache_.clear();
    wrappedCache_.clear();

    if (gradVTex_) {
        SDL_DestroyTexture(gradVTex_);
        gradVTex_ = nullptr;
    }
    if (gradHTex_) {
        SDL_DestroyTexture(gradHTex_);
        gradHTex_ = nullptr;
    }

    for (auto& kv : fonts_) {
        if (kv.second) TTF_CloseFont(kv.second);
    }
    fonts_.clear();
    renderer_ = nullptr;
}

TTF_Font* UiRenderer::getFont(int sizePx, bool bold) {
    int key = (sizePx << 1) | (bold ? 1 : 0);
    auto it = fonts_.find(key);
    if (it != fonts_.end()) return it->second;

    const std::string& primary = bold ? fontBoldPath_ : fontRegularPath_;
    TTF_Font* font = TTF_OpenFont(primary.c_str(), sizePx);
    if (!font && bold) {
        font = TTF_OpenFont(fontRegularPath_.c_str(), sizePx);
        if (font) TTF_SetFontStyle(font, TTF_STYLE_BOLD);
    }
    if (font) {
        fonts_[key] = font;
    }
    return font;
}

void UiRenderer::clearTextCacheIfOversized() {
    if (textCache_.size() > 1024) {
        for (auto& kv : textCache_) {
            if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
        }
        textCache_.clear();
    }
}

void UiRenderer::fillRect(int x, int y, int w, int h, SDL_Color color) {
    if (!renderer_ || w <= 0 || h <= 0) return;
    SDL_SetRenderDrawBlendMode(renderer_, (color.a < 255) ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_Rect r{x, y, w, h};
    SDL_RenderFillRect(renderer_, &r);
}

void UiRenderer::strokeRect(int x, int y, int w, int h, int thickness, SDL_Color color) {
    if (!renderer_ || w <= 0 || h <= 0 || thickness <= 0) return;
    fillRect(x, y, w, thickness, color);
    fillRect(x, y + h - thickness, w, thickness, color);
    fillRect(x, y, thickness, h, color);
    fillRect(x + w - thickness, y, thickness, h, color);
}

void UiRenderer::drawHorizontalGradient(int x, int y, int w, int h, SDL_Color left, SDL_Color right) {
    if (!renderer_ || w <= 0 || h <= 0) return;
    if (gradHTex_) {
        SDL_Rect dst{x, y, w, h};
        if (left.a > 0) {
            SDL_SetTextureColorMod(gradHTex_, left.r, left.g, left.b);
            SDL_SetTextureAlphaMod(gradHTex_, left.a);
            SDL_RenderCopyEx(renderer_, gradHTex_, nullptr, &dst, 0.0, nullptr, SDL_FLIP_HORIZONTAL);
        }
        if (right.a > 0) {
            SDL_SetTextureColorMod(gradHTex_, right.r, right.g, right.b);
            SDL_SetTextureAlphaMod(gradHTex_, right.a);
            SDL_RenderCopy(renderer_, gradHTex_, nullptr, &dst);
        }
        return;
    }
    fillRect(x, y, w, h, left);
}

void UiRenderer::drawVerticalGradient(int x, int y, int w, int h, SDL_Color top, SDL_Color bottom) {
    if (!renderer_ || w <= 0 || h <= 0) return;
    if (gradVTex_) {
        SDL_Rect dst{x, y, w, h};
        if (top.a > 0) {
            SDL_SetTextureColorMod(gradVTex_, top.r, top.g, top.b);
            SDL_SetTextureAlphaMod(gradVTex_, top.a);
            SDL_RenderCopyEx(renderer_, gradVTex_, nullptr, &dst, 0.0, nullptr, SDL_FLIP_VERTICAL);
        }
        if (bottom.a > 0) {
            SDL_SetTextureColorMod(gradVTex_, bottom.r, bottom.g, bottom.b);
            SDL_SetTextureAlphaMod(gradVTex_, bottom.a);
            SDL_RenderCopy(renderer_, gradVTex_, nullptr, &dst);
        }
        return;
    }
    fillRect(x, y, w, h, bottom);
}

int UiRenderer::measureTextWidth(const std::string& text, int sizePx, bool bold) {
    if (text.empty()) return 0;
    char keyBuf[32];
    std::snprintf(keyBuf, sizeof(keyBuf), "%d|%d|", sizePx, bold ? 1 : 0);
    std::string key = std::string(keyBuf) + text;
    auto it = widthCache_.find(key);
    if (it != widthCache_.end()) return it->second;

    TTF_Font* font = getFont(sizePx, bold);
    int w = 0, h = 0;
    if (!font) {
        w = static_cast<int>(text.size()) * (sizePx / 2);
    } else {
        TTF_SizeUTF8(font, text.c_str(), &w, &h);
    }
    if (widthCache_.size() > 1024) widthCache_.clear();
    widthCache_.emplace(std::move(key), w);
    return w;
}

void UiRenderer::drawText(const std::string& text, int x, int y, int sizePx, bool bold, SDL_Color color, int maxWidth) {
    if (!renderer_ || text.empty()) return;

    // Cache-first lookup BEFORE calling FreeType measurement / truncation!
    char keyBuf[80];
    std::snprintf(keyBuf, sizeof(keyBuf), "%d|%d|%u,%u,%u,%u|%d|",
                  sizePx, bold ? 1 : 0, color.r, color.g, color.b, color.a, maxWidth);
    std::string cacheKey = std::string(keyBuf) + text;

    auto it = textCache_.find(cacheKey);
    if (it == textCache_.end()) {
        TTF_Font* font = getFont(sizePx, bold);
        if (!font) return;

        std::string display = text;
        if (maxWidth > 0 && measureTextWidth(display, sizePx, bold) > maxWidth) {
            while (!display.empty() && measureTextWidth(display + "...", sizePx, bold) > maxWidth) {
                do {
                    display.pop_back();
                } while (!display.empty() && (static_cast<unsigned char>(display.back()) & 0xC0) == 0x80);
            }
            display += "...";
        }

        clearTextCacheIfOversized();
        SDL_Surface* surf = TTF_RenderUTF8_Blended(font, display.c_str(), color);
        if (!surf) return;
        SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, surf);
        TextCacheEntry entry{tex, surf->w, surf->h};
        SDL_FreeSurface(surf);
        if (!tex) return;
        it = textCache_.emplace(std::move(cacheKey), entry).first;
    }

    SDL_Rect dst{x, y, it->second.w, it->second.h};
    SDL_RenderCopy(renderer_, it->second.tex, nullptr, &dst);
}

void UiRenderer::drawTextCentered(const std::string& text, int cx, int y, int sizePx, bool bold, SDL_Color color, int maxWidth) {
    int w = measureTextWidth(text, sizePx, bold);
    if (maxWidth > 0 && w > maxWidth) w = maxWidth;
    drawText(text, cx - w / 2, y, sizePx, bold, color, maxWidth);
}

void UiRenderer::drawTextWrapped(const std::string& text, int x, int y, int w, int maxLines, int sizePx, bool bold, SDL_Color color, int lineSpacing) {
    if (text.empty() || w <= 0 || maxLines <= 0) return;

    char keyBuf[64];
    std::snprintf(keyBuf, sizeof(keyBuf), "%d|%d|%d|%d|", sizePx, bold ? 1 : 0, w, maxLines);
    std::string wrapKey = std::string(keyBuf) + text;

    auto wit = wrappedCache_.find(wrapKey);
    if (wit == wrappedCache_.end()) {
        std::vector<std::string> lines;
        std::istringstream iss(text);
        std::string word;
        std::string currentLine;
        int lineIdx = 0;

        while (iss >> word) {
            std::string candidate = currentLine.empty() ? word : (currentLine + " " + word);
            if (measureTextWidth(candidate, sizePx, bold) <= w) {
                currentLine = candidate;
            } else {
                lines.push_back(currentLine);
                if (lineIdx == maxLines - 1) {
                    currentLine.clear();
                    break;
                }
                ++lineIdx;
                currentLine = word;
            }
        }
        if (!currentLine.empty() && static_cast<int>(lines.size()) < maxLines) {
            lines.push_back(currentLine);
        }

        if (wrappedCache_.size() > 512) wrappedCache_.clear();
        wit = wrappedCache_.emplace(std::move(wrapKey), std::move(lines)).first;
    }

    const auto& lines = wit->second;
    for (size_t i = 0; i < lines.size(); ++i) {
        drawText(lines[i], x, y + static_cast<int>(i) * (sizePx + lineSpacing), sizePx, bold, color, w);
    }
}

void UiRenderer::drawSidebarIcon(int index, int x, int y, int size, SDL_Color color) {
    // Clean geometric icons tailored for 10-foot TV legibility
    switch (index) {
        case 0: // Acasa (House)
            fillRect(x + size / 4, y + size / 2, size / 2, size / 2, color);
            fillRect(x + size / 6, y + size / 3, size * 2 / 3, size / 5, color);
            fillRect(x + size / 3, y + size / 6, size / 3, size / 5, color);
            break;
        case 1: // Filme (Clapperboard / Film frame)
            strokeRect(x + 2, y + 4, size - 4, size - 8, 2, color);
            fillRect(x + 2, y + 4, size - 4, 6, color);
            fillRect(x + size / 3, y + 10, 2, size - 14, color);
            break;
        case 2: // Seriale (TV monitor)
            strokeRect(x + 2, y + 4, size - 4, size - 10, 2, color);
            fillRect(x + size / 3, y + size - 5, size / 3, 3, color);
            break;
        case 3: // Cautare (Magnifier)
            strokeRect(x + 3, y + 3, size - 10, size - 10, 2, color);
            fillRect(x + size - 8, y + size - 8, 6, 6, color);
            break;
        case 4: // Favorite (Star / Bookmark)
            fillRect(x + 5, y + 2, size - 10, size - 5, color);
            fillRect(x + size / 2 - 2, y + size - 6, 4, 4, Palette::Sidebar);
            break;
        case 5: // Istoric (Clock)
            strokeRect(x + 3, y + 3, size - 6, size - 6, 2, color);
            fillRect(x + size / 2 - 1, y + 6, 2, size / 2 - 5, color);
            fillRect(x + size / 2 - 1, y + size / 2 - 1, size / 4, 2, color);
            break;
        case 6: // Setari (Sliders)
            fillRect(x + 3, y + 5, size - 6, 2, color);
            fillRect(x + 7, y + 3, 5, 6, color);
            fillRect(x + 3, y + size / 2, size - 6, 2, color);
            fillRect(x + size - 12, y + size / 2 - 2, 5, 6, color);
            fillRect(x + 3, y + size - 6, size - 6, 2, color);
            fillRect(x + 9, y + size - 8, 5, 6, color);
            break;
        default:
            fillRect(x + 4, y + 4, size - 8, size - 8, color);
            break;
    }
}

void UiRenderer::drawSidebar(int activeIndex, bool sidebarFocused, int focusedIndex) {
    // Full height left sidebar (240px wide) with safe-area padding inside
    fillRect(0, 0, kSidebarW, kScreenH, Palette::Sidebar);
    fillRect(kSidebarW - 1, 0, 1, kScreenH, Palette::Border);

    // Brand mark: ZonaFilme
    drawText("ZONA", kSafeMargin, kSafeMargin, 30, true, Palette::Red);
    drawText("FILME", kSafeMargin + 90, kSafeMargin, 30, true, Palette::Text);
    drawText("PS4 1080p", kSafeMargin, kSafeMargin + 38, 16, false, Palette::Muted);

    static const char* kLabels[7] = {
        "Acasă",
        "Filme",
        "Seriale",
        "Căutare",
        "Favorite",
        "Istoric",
        "Setări"
    };

    int startY = 148;
    int itemH = 68;
    for (int i = 0; i < 7; ++i) {
        int y = startY + i * itemH;
        bool isActive = (i == activeIndex);
        bool isFocused = sidebarFocused && (i == focusedIndex);

        if (isFocused) {
            fillRect(20, y, kSidebarW - 40, 56, {38, 18, 22, 255});
            strokeRect(20, y, kSidebarW - 40, 56, 3, Palette::Red);
        } else if (isActive) {
            fillRect(20, y, kSidebarW - 40, 56, Palette::Card);
            fillRect(20, y + 10, 4, 36, Palette::Red);
        }

        SDL_Color fg = (isFocused || isActive) ? Palette::Text : Palette::Muted;
        SDL_Color iconCol = isFocused ? Palette::Red : (isActive ? Palette::Red : Palette::Muted);
        drawSidebarIcon(i, 38, y + 16, 24, iconCol);
        drawText(kLabels[i], 76, y + 14, 22, isFocused || isActive, fg, kSidebarW - 104);
    }

    // Quiet bottom brand identity inside safe area
    drawText("zonafilme.com", kSafeMargin, kScreenH - kSafeMargin - 42, 16, false, Palette::Muted);
    drawText("ZNFL00001 • v1.0", kSafeMargin, kScreenH - kSafeMargin - 20, 14, false, {110, 110, 122, 255});
}

void UiRenderer::drawPosterCard(const MediaCard& card, int x, int y, int w, int h, bool focused, bool isFav, ImageCache& cache) {
    // Slight scale pop on focus (10-foot TV feedback)
    int drawX = focused ? x - 6 : x;
    int drawY = focused ? y - 8 : y;
    int drawW = focused ? w + 12 : w;
    int drawH = focused ? h + 16 : h;

    if (focused) {
        // Soft red ambient glow behind focused card
        fillRect(drawX - 6, drawY - 6, drawW + 12, drawH + 12, {229, 9, 20, 55});
    }

    fillRect(drawX, drawY, drawW, drawH, Palette::Card);

    SDL_Texture* tex = cache.getTexture(card.posterUrl);
    if (tex) {
        SDL_Rect dst{drawX, drawY, drawW, drawH};
        SDL_RenderCopy(renderer_, tex, nullptr, &dst);
    } else {
        // Clean dark poster placeholder while async image loads
        drawVerticalGradient(drawX, drawY, drawW, drawH, {32, 32, 42, 255}, {18, 18, 24, 255});
        drawTextWrapped(card.title, drawX + 14, drawY + drawH / 2 - 28, drawW - 28, 3, 20, true, Palette::Muted);
    }

    // Bottom contrast scrim for title/year legibility
    drawVerticalGradient(drawX, drawY + drawH - 115, drawW, 115, {10, 10, 13, 0}, {10, 10, 13, 238});

    // Top-left gold rating badge (#F5C518)
    if (card.rating > 0.0) {
        std::string rStr = formatRating(card.rating);
        fillRect(drawX + 10, drawY + 10, 54, 26, {10, 10, 13, 210});
        strokeRect(drawX + 10, drawY + 10, 54, 26, 1, Palette::Gold);
        drawText(rStr, drawX + 20, drawY + 13, 16, true, Palette::Gold);
    }

    // Top-right quality / SUB / Fav indicator
    int rightCursor = drawX + drawW - 10;
    if (isFav) {
        rightCursor -= 28;
        fillRect(rightCursor, drawY + 10, 28, 26, {229, 9, 20, 225});
        drawText("★", rightCursor + 6, drawY + 12, 16, true, Palette::Text);
        rightCursor -= 6;
    }
    if (!card.quality.empty()) {
        int bw = std::max(38, measureTextWidth(card.quality, 14, true) + 14);
        rightCursor -= bw;
        fillRect(rightCursor, drawY + 10, bw, 26, {10, 10, 13, 210});
        drawText(card.quality, rightCursor + 7, drawY + 14, 14, true, Palette::Text);
    }

    // Title and metadata at bottom of poster
    drawText(card.title, drawX + 12, drawY + drawH - 58, 19, true, Palette::Text, drawW - 24);
    std::string meta;
    if (card.year > 0) meta += std::to_string(card.year);
    if (!card.subtitleLabel.empty()) {
        if (!meta.empty()) meta += " • ";
        meta += card.subtitleLabel;
    } else if (card.hasSubtitle) {
        if (!meta.empty()) meta += " • ";
        meta += "SUB RO";
    }
    if (!meta.empty()) {
        drawText(meta, drawX + 12, drawY + drawH - 30, 15, false, Palette::Muted, drawW - 24);
    }

    // Red watch progress bar for Continue Watching & History
    if (card.progress > 0.01f) {
        fillRect(drawX, drawY + drawH - 6, drawW, 6, {60, 60, 72, 220});
        int fillW = static_cast<int>(drawW * std::min(1.0f, card.progress));
        fillRect(drawX, drawY + drawH - 6, fillW, 6, Palette::Red);
    }

    // Sharp 4px red focus ring (#E50914)
    if (focused) {
        strokeRect(drawX, drawY, drawW, drawH, 4, Palette::Red);
    } else {
        strokeRect(drawX, drawY, drawW, drawH, 1, Palette::Border);
    }
}

void UiRenderer::drawButton(const std::string& label, int x, int y, int w, int h, bool focused, bool primary) {
    SDL_Color bg = primary ? Palette::Red : Palette::Card;
    if (focused && primary) bg = {245, 25, 36, 255};
    if (focused && !primary) bg = Palette::CardHover;

    if (focused) {
        fillRect(x - 4, y - 4, w + 8, h + 8, {229, 9, 20, 70});
    }
    fillRect(x, y, w, h, bg);
    if (focused) {
        strokeRect(x, y, w, h, 3, primary ? Palette::Text : Palette::Red);
    } else {
        strokeRect(x, y, w, h, 1, primary ? Palette::Red : Palette::Border);
    }
    drawTextCentered(label, x + w / 2, y + (h - 24) / 2, 22, true, Palette::Text, w - 20);
}

void UiRenderer::drawFooterHints(const std::vector<std::pair<std::string, std::string>>& hints) {
    int y = kScreenH - kSafeMargin - 30;
    int x = kSidebarW + 40;
    for (const auto& h : hints) {
        int keyW = measureTextWidth(h.first, 16, true) + 16;
        fillRect(x, y, keyW, 28, Palette::Card);
        strokeRect(x, y, keyW, 28, 1, Palette::Border);
        drawText(h.first, x + 8, y + 4, 16, true, Palette::Text);
        x += keyW + 8;

        int lblW = measureTextWidth(h.second, 16, false);
        drawText(h.second, x, y + 4, 16, false, Palette::Muted);
        x += lblW + 26;
        if (x > kScreenW - kSafeMargin - 120) break;
    }
}

void UiRenderer::drawToast(const std::string& message) {
    if (message.empty()) return;
    int w = std::min(880, measureTextWidth(message, 22, true) + 56);
    int h = 52;
    int x = (kScreenW - w) / 2;
    int y = kSafeMargin;
    fillRect(x, y, w, h, {18, 18, 24, 240});
    strokeRect(x, y, w, h, 2, Palette::Red);
    drawTextCentered(message, kScreenW / 2, y + 12, 22, true, Palette::Text, w - 24);
}

void UiRenderer::drawSubtitles(const SubtitleCue* cue, SubtitleSize size) {
    if (!cue || cue->lines.empty()) return;
    drawSubtitles(cue->lines, size);
}

void UiRenderer::drawSubtitles(const std::vector<std::string>& lines, SubtitleSize size) {
    if (lines.empty()) return;

    int fontSize = 36;
    if (size == SubtitleSize::Small) fontSize = 28;
    else if (size == SubtitleSize::Large) fontSize = 46;

    int lineH = fontSize + 10;
    int totalH = static_cast<int>(lines.size()) * lineH;
    int baseY = kScreenH - kSafeMargin - 38 - totalH;

    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        int tw = std::min(kScreenW - 220, measureTextWidth(line, fontSize, true));
        int ly = baseY + static_cast<int>(i) * lineH;

        // Semi-transparent black backing box for TV readability
        fillRect((kScreenW - tw) / 2 - 18, ly - 4, tw + 36, fontSize + 10, {0, 0, 0, 175});

        // Subtle 2px outline shadow
        int cx = kScreenW / 2;
        drawTextCentered(line, cx - 2, ly, fontSize, true, Palette::Black, kScreenW - 220);
        drawTextCentered(line, cx + 2, ly, fontSize, true, Palette::Black, kScreenW - 220);
        drawTextCentered(line, cx, ly - 2, fontSize, true, Palette::Black, kScreenW - 220);
        drawTextCentered(line, cx, ly + 2, fontSize, true, Palette::Black, kScreenW - 220);
        drawTextCentered(line, cx, ly, fontSize, true, Palette::Text, kScreenW - 220);
    }
}

void UiRenderer::drawPlayerOsd(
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
) {
    // Top bar gradient scrim
    drawVerticalGradient(0, 0, kScreenW, 160, {0, 0, 0, 220}, {0, 0, 0, 0});
    drawText(title, kSafeMargin, kSafeMargin, 34, true, Palette::Text, kScreenW - 420);
    if (!subtitleInfo.empty()) {
        drawText(subtitleInfo, kSafeMargin, kSafeMargin + 44, 20, false, Palette::Muted, kScreenW - 420);
    }

    // Source badge top-right
    std::string srcLabel = streamInfo.usingProxy ? "SURSĂ: PROXY HLS" : "SURSĂ: DIRECT";
    int sw = measureTextWidth(srcLabel, 18, true) + 28;
    fillRect(kScreenW - kSafeMargin - sw, kSafeMargin + 4, sw, 36, {22, 22, 28, 225});
    strokeRect(kScreenW - kSafeMargin - sw, kSafeMargin + 4, sw, 36, 2, streamInfo.usingProxy ? Palette::Gold : Palette::Red);
    drawText(srcLabel, kScreenW - kSafeMargin - sw + 14, kSafeMargin + 11, 18, true, Palette::Text);

    // Optional stream diagnostic panel (toggled via Options)
    if (showDetailsPanel) {
        int px = kScreenW - kSafeMargin - 430;
        int py = kSafeMargin + 56;
        fillRect(px, py, 430, 168, {14, 14, 18, 230});
        strokeRect(px, py, 430, 168, 1, Palette::Border);

        char line1[128];
        std::snprintf(line1, sizeof(line1), "Video: %dx%d (%s)  |  Audio: %s",
            streamInfo.width, streamInfo.height,
            streamInfo.videoCodec.empty() ? "?" : streamInfo.videoCodec.c_str(),
            streamInfo.audioCodec.empty() ? "?" : streamInfo.audioCodec.c_str());

        const char* szTxt = (subSize == SubtitleSize::Small) ? "Mic" : (subSize == SubtitleSize::Large ? "Mare" : "Mediu");
        char line2[128];
        std::snprintf(line2, sizeof(line2), "Subtitrare: %s (%s) • %zu replici",
            subtitlesEnabled ? "Pornită" : "Oprită", szTxt, cueCount);

        char line3[128];
        std::snprintf(line3, sizeof(line3), "Sincronizare subtitrare: %+.2fs", subOffsetSec);

        drawText("INFORMAȚII STREAM", px + 18, py + 14, 16, true, Palette::Gold);
        drawText(line1, px + 18, py + 44, 17, false, Palette::Text, 394);
        drawText(line2, px + 18, py + 76, 17, false, Palette::Text, 394);
        drawText(line3, px + 18, py + 106, 17, false, Palette::Muted, 394);
        drawText("D-Pad Stânga/Dreapta: sync ±0.25s", px + 18, py + 134, 15, false, Palette::Muted, 394);
    }

    // Bottom OSD bar gradient scrim
    int barTop = kScreenH - 210;
    drawVerticalGradient(0, barTop, kScreenW, 210, {0, 0, 0, 0}, {0, 0, 0, 235});

    // Status + Timestamp row
    int innerX = kSafeMargin;
    int innerW = kScreenW - kSafeMargin * 2;
    int trackY = kScreenH - kSafeMargin - 76;

    std::string stateStr = paused ? "PAUZĂ" : "REDARE";
    fillRect(innerX, trackY - 46, 108, 32, paused ? Palette::Gold : Palette::Red);
    drawTextCentered(stateStr, innerX + 54, trackY - 42, 18, true, paused ? Palette::Black : Palette::Text);

    std::string timeStr = formatDurationSeconds(currentSec) + " / " + formatDurationSeconds(durationSec);
    drawText(timeStr, innerX + 126, trackY - 43, 22, true, Palette::Text);

    // Progress bar
    fillRect(innerX, trackY, innerW, 12, {72, 72, 86, 210});
    double ratio = (durationSec > 1.0) ? std::clamp(currentSec / durationSec, 0.0, 1.0) : 0.0;
    int fillW = static_cast<int>(innerW * ratio);
    fillRect(innerX, trackY, fillW, 12, Palette::Red);
    fillRect(innerX + fillW - 7, trackY - 5, 14, 22, Palette::Text);

    // Controls legend
    int hintY = kScreenH - kSafeMargin - 38;
    drawText(
        "X: Play/Pauză   •   O: Ascunde/Ieșire   •   L1/R1: ±15s   •   L2/R2: ±60s   •   △: Subtitrări   •   □: Direct/Proxy   •   Options: Info",
        innerX, hintY, 18, false, Palette::Muted, innerW
    );
}

} // namespace zonafilme
