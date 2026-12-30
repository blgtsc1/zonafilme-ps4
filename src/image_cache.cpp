#include "image_cache.hpp"

#include "direct_http_engine.hpp"
#include "http_client.hpp"
#include "ps4_clock.hpp"
#include <SDL2/SDL_image.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <sys/stat.h>

#if defined(__PS4__) || defined(__ORBIS__)
#include <orbis/libkernel.h>
#endif

namespace zonafilme {

namespace {

constexpr size_t kMaxPendingQueue = 64;
constexpr size_t kMaxReadySurfaces = 24;
constexpr int kMaxThumbW = 480;
constexpr int kMaxThumbH = 480;
constexpr double kRetryCooldownSec = 30.0;
constexpr uint64_t kUploadBudgetUs = 4000; // Strict 4ms/frame cap so UI stays locked at 60 FPS!
constexpr const char* kZonaBase = "https://zonafilme.com";

void imgLog(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    std::fprintf(stderr, "[ZonaFilme Img] %s\n", buf);
#if defined(__PS4__) || defined(__ORBIS__)
    char dbg[560];
    std::snprintf(dbg, sizeof(dbg), "[ZonaFilme Img] %s\n", buf);
    sceKernelDebugOutText(0, dbg);
    FILE* f = std::fopen("/data/zonafilme/boot.log", "a");
    if (f) {
        std::fprintf(f, "[ZonaFilme Img] %s\n", buf);
        std::fclose(f);
    }
#endif
}

bool fileExistsNonEmpty(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 16;
}

bool readFileBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > 16 * 1024 * 1024) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

void writeFileBytesAtomic(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::string tmp = path + ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return;
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ofs.close();
    if (ofs) {
        std::remove(path.c_str());
        std::rename(tmp.c_str(), path.c_str());
    } else {
        std::remove(tmp.c_str());
    }
}

// Fast bilinear ARGB8888 software downscaler (runs exclusively on background worker thread).
SDL_Surface* downscaleRgbaSurface(SDL_Surface* src, int dstW, int dstH) {
    SDL_Surface* dst = SDL_CreateRGBSurfaceWithFormat(0, dstW, dstH, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!dst) return nullptr;

    const int srcW = src->w;
    const int srcH = src->h;
    const uint8_t* srcPixels = static_cast<const uint8_t*>(src->pixels);
    uint8_t* dstPixels = static_cast<uint8_t*>(dst->pixels);
    const int srcPitch = src->pitch;
    const int dstPitch = dst->pitch;

    const float scaleX = static_cast<float>(srcW) / static_cast<float>(dstW);
    const float scaleY = static_cast<float>(srcH) / static_cast<float>(dstH);

    for (int y = 0; y < dstH; ++y) {
        float sy = (static_cast<float>(y) + 0.5f) * scaleY - 0.5f;
        int y0 = std::clamp(static_cast<int>(sy), 0, srcH - 1);
        int y1 = std::min(y0 + 1, srcH - 1);
        int wy = std::clamp(static_cast<int>((sy - static_cast<float>(y0)) * 256.0f), 0, 256);
        int iwy = 256 - wy;

        const uint8_t* row0 = srcPixels + y0 * srcPitch;
        const uint8_t* row1 = srcPixels + y1 * srcPitch;
        uint8_t* outRow = dstPixels + y * dstPitch;

        for (int x = 0; x < dstW; ++x) {
            float sx = (static_cast<float>(x) + 0.5f) * scaleX - 0.5f;
            int x0 = std::clamp(static_cast<int>(sx), 0, srcW - 1);
            int x1 = std::min(x0 + 1, srcW - 1);
            int wx = std::clamp(static_cast<int>((sx - static_cast<float>(x0)) * 256.0f), 0, 256);
            int iwx = 256 - wx;

            const uint8_t* p00 = row0 + x0 * 4;
            const uint8_t* p10 = row0 + x1 * 4;
            const uint8_t* p01 = row1 + x0 * 4;
            const uint8_t* p11 = row1 + x1 * 4;

            for (int c = 0; c < 4; ++c) {
                int top = p00[c] * iwx + p10[c] * wx;
                int bot = p01[c] * iwx + p11[c] * wx;
                outRow[x * 4 + c] = static_cast<uint8_t>((top * iwy + bot * wy + 32768) >> 16);
            }
        }
    }
    return dst;
}

} // namespace

ImageCache::ImageCache(const std::string& cacheDir, size_t maxTextures)
    : cacheDir_(cacheDir), maxTextures_(maxTextures) {}

ImageCache::~ImageCache() {
    stop();
    clearMemory();
}

void ImageCache::start() {
    if (running_.exchange(true)) return;
    paused_.store(false);
    constexpr int kWorkerCount = 2;
    workers_.reserve(kWorkerCount);
    for (int i = 0; i < kWorkerCount; ++i) {
        workers_.emplace_back(&ImageCache::workerLoop, this);
    }
}

void ImageCache::stop() {
    if (!running_.exchange(false)) return;
    paused_.store(false);
    queueCv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();

    std::lock_guard<std::mutex> lock(readyMutex_);
    for (auto& item : readySurfaces_) {
        if (item.surface) SDL_FreeSurface(item.surface);
    }
    readySurfaces_.clear();
}

void ImageCache::setPaused(bool paused) {
    bool prev = paused_.exchange(paused);
    if (paused) {
        DirectHttpEngine::abortGroup(DirectAbortGroup::Image);
    } else if (prev) {
        queueCv_.notify_all();
    }
}

std::string ImageCache::hashUrl(const std::string& url) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : url) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

std::string ImageCache::diskPathForUrl(const std::string& url) const {
    return cacheDir_ + "/" + hashUrl(url) + ".img";
}

SDL_Surface* ImageCache::convertAndDownscale(SDL_Surface* raw) {
    if (!raw) return nullptr;
    // Match proven SilTV PS4 format (ARGB8888)
    SDL_Surface* rgba = (raw->format && raw->format->format == SDL_PIXELFORMAT_ARGB8888)
                            ? raw
                            : SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
    if (rgba != raw) {
        SDL_FreeSurface(raw);
    }
    if (!rgba) return nullptr;

    if (rgba->w <= kMaxThumbW && rgba->h <= kMaxThumbH) {
        return rgba;
    }

    float scale = std::min(
        static_cast<float>(kMaxThumbW) / static_cast<float>(rgba->w),
        static_cast<float>(kMaxThumbH) / static_cast<float>(rgba->h)
    );
    int dstW = std::max(2, static_cast<int>(rgba->w * scale));
    int dstH = std::max(2, static_cast<int>(rgba->h * scale));
    SDL_Surface* small = downscaleRgbaSurface(rgba, dstW, dstH);
    SDL_FreeSurface(rgba);
    return small;
}

SDL_Surface* ImageCache::decodeFromBytes(const uint8_t* data, size_t size) {
    if (!data || size < 16) return nullptr;
    SDL_RWops* rw = SDL_RWFromConstMem(data, static_cast<int>(size));
    if (!rw) return nullptr;
    SDL_Surface* raw = IMG_Load_RW(rw, 1);
    if (!raw) return nullptr;
    return convertAndDownscale(raw);
}

SDL_Texture* ImageCache::getTexture(const std::string& url) {
    if (url.empty()) return nullptr;

    auto it = lruMap_.find(url);
    if (it != lruMap_.end()) {
        lruList_.splice(lruList_.begin(), lruList_, it->second);
        return it->second->texture;
    }

    // Lock-free fast path on main thread for already-queued or cooling-down URLs
    const double nowSec = monotonicNowSec();
    auto mit = mainRequested_.find(url);
    if (mit != mainRequested_.end() && nowSec < mit->second) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(queueMutex_);
    if (inFlight_.find(url) != inFlight_.end()) {
        mainRequested_[url] = nowSec + 5.0;
        return nullptr;
    }
    auto fit = failedUntil_.find(url);
    if (fit != failedUntil_.end() && nowSec < fit->second) {
        mainRequested_[url] = fit->second;
        return nullptr;
    }
    if (pendingUrls_.size() >= kMaxPendingQueue) {
        std::string dropped = pendingUrls_.back();
        pendingUrls_.pop_back();
        inFlight_.erase(dropped);
    }
    inFlight_.insert(url);
    mainRequested_[url] = nowSec + 10.0;
    pendingUrls_.push_front(url);
    queueCv_.notify_one();
    return nullptr;
}

void ImageCache::pumpUploads(SDL_Renderer* renderer, int maxPerFrame) {
    if (!renderer) return;
    const uint64_t startUs = monotonicNowUs();

    int uploaded = 0;
    bool poppedAny = false;
    while (uploaded < maxPerFrame) {
        if (uploaded > 0 && (monotonicNowUs() - startUs) >= kUploadBudgetUs) {
            break;
        }

        DecodedItem item;
        {
            std::lock_guard<std::mutex> lock(readyMutex_);
            if (readySurfaces_.empty()) break;
            item = std::move(readySurfaces_.front());
            readySurfaces_.pop_front();
            poppedAny = true;
        }

        if (!item.surface) continue;

        SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, item.surface);
        SDL_FreeSurface(item.surface);
        mainRequested_.erase(item.url);
        if (!tex) {
            if (diagFailCount_.fetch_add(1) < 5) {
                imgLog("SDL_CreateTextureFromSurface failed (%s) for %s", SDL_GetError(), item.url.c_str());
            }
            continue;
        }

        SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);

        auto existing = lruMap_.find(item.url);
        if (existing != lruMap_.end()) {
            if (existing->second->texture) {
                SDL_DestroyTexture(existing->second->texture);
            }
            existing->second->texture = tex;
            lruList_.splice(lruList_.begin(), lruList_, existing->second);
        } else {
            lruList_.push_front(CacheNode{item.url, tex});
            lruMap_[item.url] = lruList_.begin();
            while (lruList_.size() > maxTextures_) {
                CacheNode& oldest = lruList_.back();
                if (oldest.texture) {
                    SDL_DestroyTexture(oldest.texture);
                }
                mainRequested_.erase(oldest.url);
                lruMap_.erase(oldest.url);
                lruList_.pop_back();
            }
        }
        ++uploaded;
    }

    if (poppedAny) {
        queueCv_.notify_all();
    }
}

void ImageCache::clearMemory() {
    for (auto& node : lruList_) {
        if (node.texture) {
            SDL_DestroyTexture(node.texture);
        }
    }
    lruList_.clear();
    lruMap_.clear();
    mainRequested_.clear();

    std::lock_guard<std::mutex> lock(queueMutex_);
    failedUntil_.clear();
}

size_t ImageCache::loadedCount() const {
    return lruList_.size();
}

void ImageCache::workerLoop() {
    while (running_.load()) {
        std::string url;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueCv_.wait(lock, [this]() {
                if (!running_.load()) return true;
                if (paused_.load() || pendingUrls_.empty()) return false;
                return true;
            });
            if (!running_.load()) break;
            if (paused_.load() || pendingUrls_.empty()) continue;
            url = std::move(pendingUrls_.front());
            pendingUrls_.pop_front();
        }

        // Throttle worker softly if ready queue is full
        {
            std::lock_guard<std::mutex> rlock(readyMutex_);
            if (readySurfaces_.size() >= kMaxReadySurfaces) {
                std::lock_guard<std::mutex> qlock(queueMutex_);
                pendingUrls_.push_front(std::move(url));
                SDL_Delay(8);
                continue;
            }
        }

        std::vector<uint8_t> bytes;
        std::string diskPath = diskPathForUrl(url);
        SDL_Surface* decoded = nullptr;
        std::string errMsg;
        bool usedProxy = false;

        // 1. Fast disk cache hit
        if (fileExistsNonEmpty(diskPath)) {
            if (readFileBytes(diskPath, bytes)) {
                decoded = decodeFromBytes(bytes.data(), bytes.size());
                if (!decoded) {
                    std::remove(diskPath.c_str());
                    bytes.clear();
                }
            }
        }

        // 2 & 3. Network download: on PS4, route image.tmdb.org through zonafilme.com/api/hls-proxy FIRST
        //        (mbedtls 2.16.6 on PS4 connects reliably/instantly to zonafilme.com, avoiding TMDB TLS hangs).
        const bool isAlreadyZona = (url.rfind(kZonaBase, 0) == 0);
        const bool preferProxyFirst =
#if defined(__PS4__) || defined(__ORBIS__)
            !isAlreadyZona && (url.find("image.tmdb.org") != std::string::npos);
#else
            false;
#endif
        const std::string proxyUrl = std::string(kZonaBase) + "/api/hls-proxy?url=" + HttpClient::urlEncode(url);

        auto tryFetch = [&](const std::string& fetchUrl, bool isProxyAttempt, std::string& outErr) -> bool {
            bytes.clear();
            if (HttpClient::downloadBytes(fetchUrl, bytes, isProxyAttempt ? 10 : 8, &outErr) && !bytes.empty()) {
                decoded = decodeFromBytes(bytes.data(), bytes.size());
                if (decoded) {
                    usedProxy = isProxyAttempt;
                    writeFileBytesAtomic(diskPath, bytes);
                    return true;
                }
                const char* ie = IMG_GetError();
                outErr = std::string(isProxyAttempt ? "proxy IMG_Load_RW: " : "IMG_Load_RW: ") +
                         (ie && ie[0] ? ie : "decode_fail");
            }
            return false;
        };

        if (!decoded && !paused_.load() && running_.load()) {
            if (preferProxyFirst) {
                std::string pErr;
                if (!tryFetch(proxyUrl, true, pErr)) {
                    std::string dErr;
                    if (!paused_.load() && running_.load() && !tryFetch(url, false, dErr)) {
                        errMsg = "proxy(" + pErr + ") direct(" + dErr + ")";
                    }
                }
            } else {
                if (!tryFetch(url, false, errMsg) && !isAlreadyZona && !paused_.load() && running_.load()) {
                    std::string pErr;
                    if (!tryFetch(proxyUrl, true, pErr) && !pErr.empty()) {
                        errMsg = "direct(" + errMsg + ") proxy(" + pErr + ")";
                    }
                }
            }
        }

        if (paused_.load() && !decoded && running_.load()) {
            std::lock_guard<std::mutex> qlock(queueMutex_);
            pendingUrls_.push_front(std::move(url));
            continue;
        }

        if (decoded) {
            if (diagOkCount_.fetch_add(1) < 5) {
                imgLog("OK (%s %dx%d %zuB) %s", usedProxy ? "proxy" : "direct",
                       decoded->w, decoded->h, bytes.size(), url.c_str());
            }
            {
                std::lock_guard<std::mutex> rlock(readyMutex_);
                readySurfaces_.push_back(DecodedItem{url, decoded});
            }
            std::lock_guard<std::mutex> qlock(queueMutex_);
            inFlight_.erase(url);
        } else {
            if (diagFailCount_.fetch_add(1) < 5) {
                imgLog("FAIL (%s) %s", errMsg.empty() ? "unknown" : errMsg.c_str(), url.c_str());
            }
            std::lock_guard<std::mutex> qlock(queueMutex_);
            inFlight_.erase(url);
            failedUntil_[url] = monotonicNowSec() + kRetryCooldownSec;
        }
    }
}

} // namespace zonafilme
