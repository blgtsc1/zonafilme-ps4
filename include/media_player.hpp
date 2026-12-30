#pragma once

#include "local_http_bridge.hpp"

#include <SDL2/SDL.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace zonafilme {

enum class PlayerState {
    Idle,
    Opening,
    Playing,
    Paused,
    Ended,
    Error
};

struct StreamInfo {
    int width = 0;
    int height = 0;
    double durationSec = 0.0;
    bool usingProxy = false;
    std::string activeUrl;
    std::string videoCodec;
    std::string audioCodec;
    std::string errorMessage;
};

class MediaPlayer {
public:
    MediaPlayer();
    ~MediaPlayer();

    // Deferred network + local HTTP bridge startup (must be called AFTER SDL_Init on PS4).
    void init();

    // Starts opening a stream asynchronously.
    // If preferProxy is false, tries direct watchUrl first and falls back automatically to proxyUrl on failure/timeout (>8s).
    void open(const std::string& directUrl, const std::string& proxyUrl, bool preferProxy, double startPositionSec = 0.0);
    void stop();

    void togglePause();
    void setPaused(bool paused);
    bool isPaused() const { return paused_.load(); }

    void seekRelative(double deltaSec);
    void seekAbsolute(double targetSec);

    // Switches live between Direct and Proxy HLS preserving playback position.
    void toggleProxySource();

    // Called from main render thread every frame to upload latest YUV frame and draw fullscreen 1920x1080.
    void render(SDL_Renderer* renderer, int screenW, int screenH);

    PlayerState state() const { return state_.load(); }
    double currentTimeSec() const;
    double durationSec() const;
    bool hasFirstFrame() const { return hasFirstFrame_.load(); }
    bool usingProxy() const { return usingProxy_.load(); }
    StreamInfo streamInfo() const;

private:
    struct FrameBuffer {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> yPlane;
        std::vector<uint8_t> uPlane;
        std::vector<uint8_t> vPlane;
        double ptsSec = 0.0;
        bool dirty = false;
    };

    void decodeLoop(uint64_t sessionId, std::string directUrl, std::string proxyUrl, bool preferProxy, double startPos);
    bool openAndPlayUrl(uint64_t sessionId, const std::string& url, bool isProxy, double startPos, std::string& errOut);

    bool initAudioOutput();
    void closeAudioOutput();
    void pushAudioPcm(const int16_t* samples, int numStereoFrames);
    void flushAudioOutput();

    std::atomic<uint64_t> sessionCounter_{0};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> hasFirstFrame_{false};
    std::atomic<bool> usingProxy_{false};
    std::atomic<PlayerState> state_{PlayerState::Idle};

    std::atomic<bool> seekRequested_{false};
    std::atomic<double> seekTargetSec_{0.0};

    std::atomic<double> audioClockSec_{0.0};
    std::atomic<double> videoClockSec_{0.0};
    std::atomic<double> durationSec_{0.0};

    std::string directUrl_;
    std::string proxyUrl_;

    mutable std::mutex infoMutex_;
    StreamInfo info_;

    std::mutex frameMutex_;
    FrameBuffer frameBuf_;

    // Main-thread staging planes for O(1) swap out of frameMutex_ before GPU upload
    std::vector<uint8_t> uploadY_;
    std::vector<uint8_t> uploadU_;
    std::vector<uint8_t> uploadV_;

    SDL_Texture* yuvTexture_ = nullptr;
    int texW_ = 0;
    int texH_ = 0;

    std::thread decodeThread_;

    LocalHttpBridge bridge_;
    bool initialized_ = false;

    // Unified SDL audio backend (avoids colliding with PacBrew SDL2 SceAudioOut ownership on PS4)
    SDL_AudioDeviceID sdlAudioDev_ = 0;
};

} // namespace zonafilme
