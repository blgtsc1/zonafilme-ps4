#pragma once

#include <SDL2/SDL.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace zonafilme {

class ImageCache {
public:
    explicit ImageCache(const std::string& cacheDir, size_t maxTextures = 160);
    ~ImageCache();

    void start();
    void stop();

    // Pause background image fetches while playing video so CPU/network stay 100% dedicated to playback.
    void setPaused(bool paused);

    // Must be called on the main SDL rendering thread once per frame.
    void pumpUploads(SDL_Renderer* renderer, int maxPerFrame = 2);

    // Returns texture if already loaded, or enqueues async fetch/decode and returns nullptr.
    SDL_Texture* getTexture(const std::string& url);

    // Frees all GPU textures (e.g. when clearing cache or shutting down).
    void clearMemory();

    size_t loadedCount() const;

private:
    struct DecodedItem {
        std::string url;
        SDL_Surface* surface = nullptr;
    };

    struct CacheNode {
        std::string url;
        SDL_Texture* texture = nullptr;
    };

    void workerLoop();
    static SDL_Surface* convertAndDownscale(SDL_Surface* raw);
    static SDL_Surface* decodeFromBytes(const uint8_t* data, size_t size);
    static std::string hashUrl(const std::string& url);
    std::string diskPathForUrl(const std::string& url) const;

    std::string cacheDir_;
    size_t maxTextures_;

    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<int> diagOkCount_{0};
    std::atomic<int> diagFailCount_{0};
    std::vector<std::thread> workers_;

    mutable std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<std::string> pendingUrls_;
    std::unordered_set<std::string> inFlight_;
    std::unordered_map<std::string, double> failedUntil_;

    // Main-thread lock-free fast path to avoid taking queueMutex_ on every card every frame
    std::unordered_map<std::string, double> mainRequested_;

    std::mutex readyMutex_;
    std::deque<DecodedItem> readySurfaces_;

    // Main-thread LRU map
    std::list<CacheNode> lruList_;
    std::unordered_map<std::string, std::list<CacheNode>::iterator> lruMap_;
};

} // namespace zonafilme
