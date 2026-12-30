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

    // Deferred network + local HTTP bridge + persistent controller thread startup (AFTER SDL_Init on PS4).
    void init();

    // Non-blocking: immediately cancels any active session and queues the new stream.
    void open(const std::string& directUrl, const std::string& proxyUrl, bool preferProxy, double startPositionSec = 0.0);

    // Non-blocking: returns immediately (< 0.1ms) so PS4 UI never freezes when exiting player!
    void stop();

    void togglePause();
    void setPaused(bool paused);
    bool isPaused() const { return paused_.load(std::memory_order_relaxed); }

    void seekRelative(double deltaSec);
    void seekAbsolute(double targetSec);

    // Switches live between Direct and Proxy HLS preserving playback position.
    void toggleProxySource();

    // Called from main render thread every frame to upload latest YUV frame and draw fullscreen 1920x1080.
    void render(SDL_Renderer* renderer, int screenW, int screenH);

    PlayerState state() const { return state_.load(std::memory_order_relaxed); }
    double currentTimeSec() const;
    double durationSec() const;
    bool hasFirstFrame() const { return hasFirstFrame_.load(std::memory_order_relaxed); }
    bool usingProxy() const { return usingProxy_.load(std::memory_order_relaxed); }
    StreamInfo streamInfo() const;

private:
    struct PendingPlay {
        uint64_t sessionId = 0;
        std::string directUrl;
        std::string proxyUrl;
        bool preferProxy = false;
        double startPositionSec = 0.0;
    };

    struct FrameBuffer {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> yPlane;
        std::vector<uint8_t> uPlane;
        std::vector<uint8_t> vPlane;
        double ptsSec = 0.0;
        bool dirty = false;
    };

    struct MasterClock {
        mutable std::mutex mtx;
        bool valid = false;
        double basePts = 0.0;
        double baseWallSec = 0.0;

        void reset();
        void update(double ptsSec, double nowSec);
        void freeze(double nowSec);
        void resume(double nowSec);
        bool get(bool paused, double nowSec, double& outPts) const;
    };

    void controllerLoop();
    void runSession(const PendingPlay& req);
    bool openAndPlayUrl(uint64_t sessionId, const std::string& url, bool isProxy, double startPos, std::string& errOut);

    void abortActiveQueues();
    bool initAudioOutput();
    void closeAudioOutput();
    void flushAudioOutput();
    void clearFrameBuffer();

    std::atomic<uint64_t> sessionCounter_{0};
    std::atomic<bool> shuttingDown_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> hasFirstFrame_{false};
    std::atomic<bool> usingProxy_{false};
    std::atomic<PlayerState> state_{PlayerState::Idle};

    std::atomic<bool> seekRequested_{false};
    std::atomic<double> seekTargetSec_{0.0};

    std::atomic<double> videoClockSec_{0.0};
    std::atomic<double> durationSec_{0.0};
    MasterClock masterClock_;

    std::string directUrl_;
    std::string proxyUrl_;

    // Command queue for persistent controller thread (non-blocking open/stop)
    std::mutex cmdMutex_;
    std::condition_variable cmdCv_;
    bool hasPendingPlay_ = false;
    PendingPlay pendingPlay_;
    std::thread controllerThread_;

    // Active PacketQueue pointers for instant non-blocking abort from stop()
    std::mutex queueRegMutex_;
    void* activeVideoQ_ = nullptr;
    void* activeAudioQ_ = nullptr;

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

    LocalHttpBridge bridge_;
    bool initialized_ = false;

    // Unified SDL audio backend protected by audioDevMutex_
    std::mutex audioDevMutex_;
    SDL_AudioDeviceID sdlAudioDev_ = 0;
};

} // namespace zonafilme
