#include "media_player.hpp"

#include "http_client.hpp"
#include "ps4_clock.hpp"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace zonafilme {

namespace {

constexpr int kOutSampleRate = 48000;
constexpr int kOutChannels = 2;
constexpr double kAudioBytesPerSec = static_cast<double>(kOutSampleRate * kOutChannels * sizeof(int16_t));
constexpr uint64_t kOpenTimeoutMs = 8000; // 8s timeout before automatic fallback to HLS proxy
constexpr size_t kVideoQueueMax = 96;
constexpr size_t kAudioQueueMax = 192;
constexpr Uint32 kMaxQueuedAudioBytes = 76800; // ~400ms @ 48kHz stereo S16

struct InterruptCtx {
    std::atomic<bool>* stopFlag = nullptr;
    uint64_t deadlineMs = 0;
    bool timedOut = false;
};

int avInterruptCallback(void* opaque) {
    auto* ctx = static_cast<InterruptCtx*>(opaque);
    if (!ctx) return 0;
    if (ctx->stopFlag && ctx->stopFlag->load(std::memory_order_relaxed)) return 1;
    if (ctx->deadlineMs > 0 && nowMs() >= ctx->deadlineMs) {
        ctx->timedOut = true;
        return 1;
    }
    return 0;
}

std::string ffErrorStr(int errnum) {
    char buf[128];
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

void copyPlaneRows(uint8_t* dst, int dstStride, const uint8_t* src, int srcStride, int width, int height) {
    if (dstStride == srcStride && dstStride == width) {
        std::memcpy(dst, src, static_cast<size_t>(width) * static_cast<size_t>(height));
        return;
    }
    for (int y = 0; y < height; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * dstStride,
                    src + static_cast<size_t>(y) * srcStride,
                    static_cast<size_t>(width));
    }
}

// Thread-safe bounded AVPacket queue decoupling network demuxing from audio & video decoding
class PacketQueue {
public:
    explicit PacketQueue(size_t maxPackets) : maxPackets_(maxPackets) {}

    ~PacketQueue() {
        flush();
    }

    bool push(AVPacket* srcPkt, const std::atomic<bool>& stopFlag, const std::atomic<bool>& sessionStop) {
        std::unique_lock<std::mutex> lock(mtx_);
        cvNotFull_.wait(lock, [&]() {
            return aborted_ || stopFlag.load(std::memory_order_relaxed) ||
                   sessionStop.load(std::memory_order_relaxed) || queue_.size() < maxPackets_;
        });
        if (aborted_ || stopFlag.load(std::memory_order_relaxed) || sessionStop.load(std::memory_order_relaxed)) {
            return false;
        }
        AVPacket* copy = av_packet_alloc();
        if (!copy) return false;
        if (av_packet_ref(copy, srcPkt) < 0) {
            av_packet_free(&copy);
            return false;
        }
        queue_.push_back(copy);
        cvNotEmpty_.notify_one();
        return true;
    }

    // Returns: 1 = got packet, 0 = EOF reached, -1 = aborted/stopped
    int pop(AVPacket*& outPkt, const std::atomic<bool>& stopFlag, const std::atomic<bool>& sessionStop) {
        std::unique_lock<std::mutex> lock(mtx_);
        cvNotEmpty_.wait(lock, [&]() {
            return aborted_ || eof_ || stopFlag.load(std::memory_order_relaxed) ||
                   sessionStop.load(std::memory_order_relaxed) || !queue_.empty();
        });
        if (aborted_ || stopFlag.load(std::memory_order_relaxed) || sessionStop.load(std::memory_order_relaxed)) {
            return -1;
        }
        if (queue_.empty()) {
            return 0; // EOF
        }
        outPkt = queue_.front();
        queue_.pop_front();
        cvNotFull_.notify_one();
        return 1;
    }

    void markEof() {
        std::lock_guard<std::mutex> lock(mtx_);
        eof_ = true;
        cvNotEmpty_.notify_all();
    }

    void abort() {
        std::lock_guard<std::mutex> lock(mtx_);
        aborted_ = true;
        cvNotEmpty_.notify_all();
        cvNotFull_.notify_all();
    }

    void flush() {
        std::lock_guard<std::mutex> lock(mtx_);
        while (!queue_.empty()) {
            AVPacket* p = queue_.front();
            queue_.pop_front();
            av_packet_free(&p);
        }
        eof_ = false;
        cvNotFull_.notify_all();
    }

private:
    size_t maxPackets_;
    std::mutex mtx_;
    std::condition_variable cvNotEmpty_;
    std::condition_variable cvNotFull_;
    std::deque<AVPacket*> queue_;
    bool aborted_ = false;
    bool eof_ = false;
};

} // namespace

MediaPlayer::MediaPlayer() = default;

void MediaPlayer::init() {
    if (initialized_) return;
    initialized_ = true;
    avformat_network_init();
    bridge_.start();
}

MediaPlayer::~MediaPlayer() {
    stop();
    bridge_.stop();
    if (yuvTexture_) {
        SDL_DestroyTexture(yuvTexture_);
        yuvTexture_ = nullptr;
    }
    if (initialized_) {
        avformat_network_deinit();
        initialized_ = false;
    }
}

void MediaPlayer::open(const std::string& directUrl, const std::string& proxyUrl, bool preferProxy, double startPositionSec) {
    init();
    stop();
    bridge_.cancelActiveStreams();

    directUrl_ = directUrl;
    proxyUrl_ = proxyUrl;
    stopRequested_.store(false);
    paused_.store(false);
    hasFirstFrame_.store(false);
    seekRequested_.store(false);
    usingProxy_.store(preferProxy);
    audioClockSec_.store(startPositionSec);
    videoClockSec_.store(startPositionSec);
    durationSec_.store(0.0);
    state_.store(PlayerState::Opening);

    {
        std::lock_guard<std::mutex> lock(infoMutex_);
        info_ = StreamInfo{};
        info_.usingProxy = preferProxy;
        info_.activeUrl = preferProxy ? proxyUrl : directUrl;
    }

    uint64_t sid = ++sessionCounter_;
    decodeThread_ = std::thread(&MediaPlayer::decodeLoop, this, sid, directUrl, proxyUrl, preferProxy, startPositionSec);
}

void MediaPlayer::stop() {
    stopRequested_.store(true);
    bridge_.cancelActiveStreams();
    if (decodeThread_.joinable()) {
        decodeThread_.join();
    }
    closeAudioOutput();
    state_.store(PlayerState::Idle);
    hasFirstFrame_.store(false);

    std::lock_guard<std::mutex> lock(frameMutex_);
    frameBuf_.dirty = false;
    frameBuf_.width = 0;
    frameBuf_.height = 0;
}

void MediaPlayer::togglePause() {
    setPaused(!paused_.load());
}

void MediaPlayer::setPaused(bool paused) {
    paused_.store(paused);
    PlayerState st = state_.load();
    if (st == PlayerState::Playing && paused) {
        state_.store(PlayerState::Paused);
    } else if (st == PlayerState::Paused && !paused) {
        state_.store(PlayerState::Playing);
    }
    if (sdlAudioDev_ != 0) {
        SDL_PauseAudioDevice(sdlAudioDev_, paused ? 1 : 0);
    }
}

void MediaPlayer::seekRelative(double deltaSec) {
    double target = currentTimeSec() + deltaSec;
    if (target < 0.0) target = 0.0;
    double dur = durationSec_.load();
    if (dur > 1.0 && target > dur - 1.0) target = dur - 1.0;
    seekAbsolute(target);
}

void MediaPlayer::seekAbsolute(double targetSec) {
    if (targetSec < 0.0) targetSec = 0.0;
    seekTargetSec_.store(targetSec);
    seekRequested_.store(true);
}

void MediaPlayer::toggleProxySource() {
    if (directUrl_.empty() && proxyUrl_.empty()) return;
    double pos = currentTimeSec();
    bool nextProxy = !usingProxy_.load();
    if (nextProxy && proxyUrl_.empty()) return;
    if (!nextProxy && directUrl_.empty()) return;
    open(directUrl_, proxyUrl_, nextProxy, pos);
}

double MediaPlayer::currentTimeSec() const {
    double a = audioClockSec_.load();
    double v = videoClockSec_.load();
    return a > 0.0 ? a : v;
}

double MediaPlayer::durationSec() const {
    return durationSec_.load();
}

StreamInfo MediaPlayer::streamInfo() const {
    std::lock_guard<std::mutex> lock(infoMutex_);
    return info_;
}

bool MediaPlayer::initAudioOutput() {
    closeAudioOutput();
    SDL_AudioSpec want{}, have{};
    want.freq = kOutSampleRate;
    want.format = AUDIO_S16LSB;
    want.channels = kOutChannels;
    want.samples = 1024;
    want.callback = nullptr; // Queue mode
    sdlAudioDev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (sdlAudioDev_ != 0) {
        SDL_PauseAudioDevice(sdlAudioDev_, paused_.load() ? 1 : 0);
        return true;
    }
    return false;
}

void MediaPlayer::closeAudioOutput() {
    if (sdlAudioDev_ != 0) {
        SDL_PauseAudioDevice(sdlAudioDev_, 1);
        SDL_ClearQueuedAudio(sdlAudioDev_);
        SDL_CloseAudioDevice(sdlAudioDev_);
        sdlAudioDev_ = 0;
    }
}

void MediaPlayer::flushAudioOutput() {
    if (sdlAudioDev_ != 0) {
        SDL_ClearQueuedAudio(sdlAudioDev_);
    }
}

void MediaPlayer::pushAudioPcm(const int16_t* samples, int numStereoFrames) {
    if (!samples || numStereoFrames <= 0 || sdlAudioDev_ == 0) return;
    while (SDL_GetQueuedAudioSize(sdlAudioDev_) > kMaxQueuedAudioBytes &&
           !stopRequested_.load() && !paused_.load()) {
        SDL_Delay(5);
    }
    SDL_QueueAudio(sdlAudioDev_, samples, static_cast<Uint32>(numStereoFrames * kOutChannels * sizeof(int16_t)));
}

void MediaPlayer::decodeLoop(uint64_t sessionId, std::string directUrl, std::string proxyUrl, bool preferProxy, double startPos) {
    std::string primaryUrl = preferProxy ? proxyUrl : directUrl;
    std::string fallbackUrl = preferProxy ? directUrl : proxyUrl;
    bool primaryIsProxy = preferProxy;

    if (primaryUrl.empty() && !fallbackUrl.empty()) {
        primaryUrl = fallbackUrl;
        fallbackUrl.clear();
        primaryIsProxy = !preferProxy;
    }

    std::string errMsg;
    bool ok = openAndPlayUrl(sessionId, primaryUrl, primaryIsProxy, startPos, errMsg);

    // Automatic fallback from Direct -> HLS Proxy if Direct failed before rendering frames
    if (!ok && !stopRequested_.load() && !fallbackUrl.empty() && !primaryIsProxy) {
        state_.store(PlayerState::Opening);
        usingProxy_.store(true);
        {
            std::lock_guard<std::mutex> lock(infoMutex_);
            info_.usingProxy = true;
            info_.activeUrl = fallbackUrl;
            info_.errorMessage = "Comutare automată pe Proxy HLS...";
        }
        std::string fallbackErr;
        ok = openAndPlayUrl(sessionId, fallbackUrl, true, startPos, fallbackErr);
        if (!ok) {
            errMsg = fallbackErr;
        }
    }

    if (!ok && !stopRequested_.load()) {
        {
            std::lock_guard<std::mutex> lock(infoMutex_);
            info_.errorMessage = errMsg.empty() ? "Nu s-a putut deschide fluxul video" : errMsg;
        }
        state_.store(PlayerState::Error);
    }
}

bool MediaPlayer::openAndPlayUrl(uint64_t sessionId, const std::string& url, bool isProxy, double startPos, std::string& errOut) {
    if (url.empty()) {
        errOut = "URL video gol";
        return false;
    }

    usingProxy_.store(isProxy);
    AVFormatContext* fmtCtx = avformat_alloc_context();
    if (!fmtCtx) {
        errOut = "Eroare alocare AVFormatContext";
        return false;
    }

    InterruptCtx ictx;
    ictx.stopFlag = &stopRequested_;
    ictx.deadlineMs = nowMs() + kOpenTimeoutMs;
    fmtCtx->interrupt_callback.callback = avInterruptCallback;
    fmtCtx->interrupt_callback.opaque = &ictx;

    if (!bridge_.isRunning()) {
        bridge_.start();
    }
    bridge_.clearLastError();
    const bool useBridge = bridge_.isRunning();
    const std::string openUrl = useBridge ? bridge_.wrapUrl(url) : url;

    AVDictionary* opts = nullptr;
    av_dict_set(&opts, "user_agent", "ZonaFilme-PS4/1.0 (PlayStation 4; OpenOrbis)", 0);
    if (!useBridge) {
        av_dict_set(&opts, "reconnect", "1", 0);
        av_dict_set(&opts, "reconnect_streamed", "1", 0);
        av_dict_set(&opts, "reconnect_delay_max", "3", 0);
    }
    av_dict_set(&opts, "rw_timeout", "8000000", 0);
    av_dict_set(&opts, "timeout", "8000000", 0);
    av_dict_set(&opts, "tls_verify", "0", 0);
    av_dict_set(&opts, "headers", "Referer: https://zonafilme.com/\r\nOrigin: https://zonafilme.com\r\n", 0);

    int ret = avformat_open_input(&fmtCtx, openUrl.c_str(), nullptr, &opts);
    av_dict_free(&opts);
    if (ret < 0) {
        std::string bErr = useBridge ? bridge_.lastError() : "";
        errOut = ictx.timedOut ? "Timeout (>8s) la conectare" : (!bErr.empty() ? bErr : ("Eroare deschidere: " + ffErrorStr(ret)));
        avformat_free_context(fmtCtx);
        return false;
    }

    ictx.deadlineMs = nowMs() + kOpenTimeoutMs;
    ret = avformat_find_stream_info(fmtCtx, nullptr);
    if (ret < 0) {
        errOut = ictx.timedOut ? "Timeout la analiza streamului" : ("Eroare stream info: " + ffErrorStr(ret));
        avformat_close_input(&fmtCtx);
        return false;
    }

    ictx.deadlineMs = 0;

    int videoIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    int audioIdx = av_find_best_stream(fmtCtx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (videoIdx < 0) {
        errOut = "Nu a fost găsit niciun flux video valid";
        avformat_close_input(&fmtCtx);
        return false;
    }

    AVStream* vStream = fmtCtx->streams[videoIdx];
    const AVCodec* vCodec = avcodec_find_decoder(vStream->codecpar->codec_id);
    if (!vCodec) {
        errOut = "Codec video nesuportat";
        avformat_close_input(&fmtCtx);
        return false;
    }

    AVCodecContext* vCtx = avcodec_alloc_context3(vCodec);
    avcodec_parameters_to_context(vCtx, vStream->codecpar);
    vCtx->thread_count = 4;
    vCtx->flags2 |= AV_CODEC_FLAG2_FAST;
    vCtx->skip_loop_filter = AVDISCARD_NONREF;
    if (avcodec_open2(vCtx, vCodec, nullptr) < 0) {
        errOut = "Nu s-a putut deschide decodorul video";
        avcodec_free_context(&vCtx);
        avformat_close_input(&fmtCtx);
        return false;
    }

    AVCodecContext* aCtx = nullptr;
    SwrContext* swrCtx = nullptr;
    bool audioReady = false;
    std::string audioCodecName = "N/A";

    if (audioIdx >= 0) {
        AVStream* aStream = fmtCtx->streams[audioIdx];
        const AVCodec* aCodec = avcodec_find_decoder(aStream->codecpar->codec_id);
        if (aCodec) {
            audioCodecName = aCodec->name ? aCodec->name : "audio";
            aCtx = avcodec_alloc_context3(aCodec);
            avcodec_parameters_to_context(aCtx, aStream->codecpar);
            aCtx->thread_count = 1;
            if (avcodec_open2(aCtx, aCodec, nullptr) == 0) {
#if LIBAVCODEC_VERSION_MAJOR >= 60
                AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
                if (swr_alloc_set_opts2(
                        &swrCtx,
                        &outLayout,
                        AV_SAMPLE_FMT_S16,
                        kOutSampleRate,
                        &aCtx->ch_layout,
                        aCtx->sample_fmt,
                        aCtx->sample_rate,
                        0,
                        nullptr) == 0 &&
                    swr_init(swrCtx) == 0) {
                    audioReady = initAudioOutput();
                }
#else
                uint64_t inLayout = aCtx->channel_layout
                    ? aCtx->channel_layout
                    : static_cast<uint64_t>(av_get_default_channel_layout(aCtx->channels));
                swrCtx = swr_alloc_set_opts(
                    nullptr,
                    AV_CH_LAYOUT_STEREO,
                    AV_SAMPLE_FMT_S16,
                    kOutSampleRate,
                    static_cast<int64_t>(inLayout),
                    aCtx->sample_fmt,
                    aCtx->sample_rate,
                    0,
                    nullptr
                );
                if (swrCtx && swr_init(swrCtx) == 0) {
                    audioReady = initAudioOutput();
                }
#endif
            }
        }
    }

    double dur = 0.0;
    if (fmtCtx->duration != AV_NOPTS_VALUE && fmtCtx->duration > 0) {
        dur = static_cast<double>(fmtCtx->duration) / static_cast<double>(AV_TIME_BASE);
    }
    durationSec_.store(dur);

    {
        std::lock_guard<std::mutex> lock(infoMutex_);
        info_.width = vCtx->width;
        info_.height = vCtx->height;
        info_.durationSec = dur;
        info_.usingProxy = isProxy;
        info_.activeUrl = url;
        info_.videoCodec = vCodec->name ? vCodec->name : "video";
        info_.audioCodec = audioCodecName;
        info_.errorMessage.clear();
    }

    if (startPos > 2.0 && (dur <= 0.0 || startPos < dur - 5.0)) {
        int64_t ts = static_cast<int64_t>(startPos * AV_TIME_BASE);
        av_seek_frame(fmtCtx, -1, ts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(vCtx);
        if (aCtx) avcodec_flush_buffers(aCtx);
        audioClockSec_.store(startPos);
        videoClockSec_.store(startPos);
    }

    const double vTimeBase = av_q2d(vStream->time_base);
    const double aTimeBase = (audioIdx >= 0) ? av_q2d(fmtCtx->streams[audioIdx]->time_base) : 0.0;

    // Decoupled 3-thread state
    PacketQueue videoQ(kVideoQueueMax);
    PacketQueue audioQ(kAudioQueueMax);
    std::atomic<bool> sessionStop{false};
    std::atomic<uint64_t> seekGen{0};
    std::atomic<bool> hasAudioPts{false};
    std::atomic<bool> audioFinished{!audioReady};
    std::atomic<bool> videoFinished{false};

    state_.store(paused_.load() ? PlayerState::Paused : PlayerState::Playing);

    // ------------------------------------------------------------------
    // Audio decode + resample + SDL queue thread
    // ------------------------------------------------------------------
    std::thread audioThread;
    if (audioReady && aCtx && swrCtx) {
        audioThread = std::thread([&]() {
            AVFrame* aFrame = av_frame_alloc();
            std::vector<int16_t> pcmScratch(kOutSampleRate * kOutChannels);
            uint64_t localSeekGen = seekGen.load(std::memory_order_acquire);

            while (!stopRequested_.load(std::memory_order_relaxed) &&
                   !sessionStop.load(std::memory_order_relaxed)) {
                uint64_t curGen = seekGen.load(std::memory_order_acquire);
                if (curGen != localSeekGen) {
                    avcodec_flush_buffers(aCtx);
                    flushAudioOutput();
                    hasAudioPts.store(false, std::memory_order_release);
                    localSeekGen = curGen;
                }

                if (paused_.load(std::memory_order_relaxed)) {
                    SDL_Delay(10);
                    continue;
                }

                if (sdlAudioDev_ != 0 && SDL_GetQueuedAudioSize(sdlAudioDev_) > kMaxQueuedAudioBytes) {
                    SDL_Delay(5);
                    continue;
                }

                AVPacket* pkt = nullptr;
                int pr = audioQ.pop(pkt, stopRequested_, sessionStop);
                if (pr < 0) break;
                if (pr == 0) {
                    // Wait until queued audio finishes draining before marking finished
                    while (sdlAudioDev_ != 0 && SDL_GetQueuedAudioSize(sdlAudioDev_) > 0 &&
                           !stopRequested_.load() && !sessionStop.load() &&
                           seekGen.load(std::memory_order_acquire) == localSeekGen) {
                        SDL_Delay(10);
                    }
                    if (seekGen.load(std::memory_order_acquire) != localSeekGen) continue;
                    break;
                }

                if (seekGen.load(std::memory_order_acquire) != localSeekGen) {
                    av_packet_free(&pkt);
                    continue;
                }

                if (avcodec_send_packet(aCtx, pkt) == 0) {
                    while (!stopRequested_.load(std::memory_order_relaxed) &&
                           !sessionStop.load(std::memory_order_relaxed) &&
                           avcodec_receive_frame(aCtx, aFrame) == 0) {
                        int64_t delay = swr_get_delay(swrCtx, aCtx->sample_rate);
                        int outSamples = static_cast<int>(av_rescale_rnd(
                            delay + aFrame->nb_samples, kOutSampleRate, aCtx->sample_rate, AV_ROUND_UP));
                        size_t needed = static_cast<size_t>(outSamples * kOutChannels);
                        if (pcmScratch.size() < needed) pcmScratch.resize(needed);

                        uint8_t* outPtr[1] = {reinterpret_cast<uint8_t*>(pcmScratch.data())};
                        int converted = swr_convert(
                            swrCtx,
                            outPtr,
                            outSamples,
                            const_cast<const uint8_t**>(aFrame->extended_data),
                            aFrame->nb_samples
                        );
                        if (converted > 0 && sdlAudioDev_ != 0) {
                            Uint32 outBytes = static_cast<Uint32>(converted * kOutChannels * sizeof(int16_t));
                            while (SDL_GetQueuedAudioSize(sdlAudioDev_) > kMaxQueuedAudioBytes &&
                                   !stopRequested_.load() && !sessionStop.load() && !paused_.load() &&
                                   seekGen.load(std::memory_order_acquire) == localSeekGen) {
                                SDL_Delay(5);
                            }
                            if (seekGen.load(std::memory_order_acquire) != localSeekGen) break;

                            SDL_QueueAudio(sdlAudioDev_, pcmScratch.data(), outBytes);
                            Uint32 queuedBytes = SDL_GetQueuedAudioSize(sdlAudioDev_);

                            int64_t pts = aFrame->best_effort_timestamp;
                            if (pts != AV_NOPTS_VALUE) {
                                double apts = static_cast<double>(pts) * aTimeBase;
                                double endPts = apts + static_cast<double>(converted) / static_cast<double>(kOutSampleRate);
                                double playClock = endPts - static_cast<double>(queuedBytes) / kAudioBytesPerSec;
                                if (playClock < 0.0) playClock = 0.0;
                                audioClockSec_.store(playClock, std::memory_order_release);
                                hasAudioPts.store(true, std::memory_order_release);
                            } else {
                                double nextClock = audioClockSec_.load(std::memory_order_relaxed) +
                                                   static_cast<double>(converted) / static_cast<double>(kOutSampleRate);
                                audioClockSec_.store(nextClock, std::memory_order_release);
                            }
                        }
                    }
                }
                av_packet_free(&pkt);
            }

            av_frame_free(&aFrame);
            audioFinished.store(true);
        });
    }

    // ------------------------------------------------------------------
    // Video decode + zero-sws_scale YUV420P fast path + adaptive skip
    // ------------------------------------------------------------------
    std::thread videoThread([&]() {
        AVFrame* vFrame = av_frame_alloc();
        AVFrame* scaledFrame = nullptr;
        SwsContext* swsCtx = nullptr;
        int swsInW = 0, swsInH = 0, swsOutW = 0, swsOutH = 0;
        AVPixelFormat swsInFmt = AV_PIX_FMT_NONE;
        std::vector<uint8_t> scaledBuf;

        std::vector<uint8_t> stageY;
        std::vector<uint8_t> stageU;
        std::vector<uint8_t> stageV;

        uint64_t localSeekGen = seekGen.load(std::memory_order_acquire);
        double wallOriginSec = monotonicNowSec();
        double ptsOriginSec = startPos;
        bool wallSynced = false;

        while (!stopRequested_.load(std::memory_order_relaxed) &&
               !sessionStop.load(std::memory_order_relaxed)) {
            uint64_t curGen = seekGen.load(std::memory_order_acquire);
            if (curGen != localSeekGen) {
                avcodec_flush_buffers(vCtx);
                vCtx->skip_frame = AVDISCARD_DEFAULT;
                wallSynced = false;
                localSeekGen = curGen;
            }

            if (paused_.load(std::memory_order_relaxed)) {
                wallSynced = false;
                SDL_Delay(12);
                continue;
            }

            AVPacket* pkt = nullptr;
            int pr = videoQ.pop(pkt, stopRequested_, sessionStop);
            if (pr < 0) break;
            if (pr == 0) break;

            if (seekGen.load(std::memory_order_acquire) != localSeekGen) {
                av_packet_free(&pkt);
                continue;
            }

            if (avcodec_send_packet(vCtx, pkt) == 0) {
                while (!stopRequested_.load(std::memory_order_relaxed) &&
                       !sessionStop.load(std::memory_order_relaxed) &&
                       avcodec_receive_frame(vCtx, vFrame) == 0) {
                    if (seekGen.load(std::memory_order_acquire) != localSeekGen) break;

                    const int fw = vFrame->width;
                    const int fh = vFrame->height;
                    if (fw <= 0 || fh <= 0) continue;

                    double pts = videoClockSec_.load(std::memory_order_relaxed);
                    if (vFrame->best_effort_timestamp != AV_NOPTS_VALUE) {
                        pts = static_cast<double>(vFrame->best_effort_timestamp) * vTimeBase;
                    }
                    videoClockSec_.store(pts, std::memory_order_release);

                    auto computeDelaySec = [&]() -> double {
                        double refClock = 0.0;
                        if (audioReady && hasAudioPts.load(std::memory_order_acquire)) {
                            refClock = audioClockSec_.load(std::memory_order_acquire);
                        } else {
                            if (!wallSynced) {
                                wallOriginSec = monotonicNowSec();
                                ptsOriginSec = pts;
                                wallSynced = true;
                            }
                            refClock = ptsOriginSec + (monotonicNowSec() - wallOriginSec);
                        }
                        return pts - refClock;
                    };

                    double delaySec = computeDelaySec();

                    // Adaptive catch-up prevents slow-motion video when decoding lags behind audio
                    if (delaySec < -0.12) {
                        vCtx->skip_frame = AVDISCARD_NONREF;
                        continue; // Skip pixel copy + upload to snap right back onto audio clock
                    } else if (delaySec >= -0.04) {
                        vCtx->skip_frame = AVDISCARD_DEFAULT;
                    }

                    // Zero-sws_scale YUV420P fast path for <= 1080p streams (vast majority of HLS/MP4 movies!)
                    const bool isDirectYuv420 =
                        (vFrame->format == AV_PIX_FMT_YUV420P || vFrame->format == AV_PIX_FMT_YUVJ420P) &&
                        fw <= 1920 && fh <= 1080;

                    int outW = fw & ~1;
                    int outH = fh & ~1;
                    const uint8_t* srcY = nullptr;
                    const uint8_t* srcU = nullptr;
                    const uint8_t* srcV = nullptr;
                    int strideY = 0, strideU = 0, strideV = 0;

                    if (isDirectYuv420) {
                        srcY = vFrame->data[0];
                        srcU = vFrame->data[1];
                        srcV = vFrame->data[2];
                        strideY = vFrame->linesize[0];
                        strideU = vFrame->linesize[1];
                        strideV = vFrame->linesize[2];
                    } else {
                        outW = std::max(2, std::min(fw, 1280) & ~1);
                        outH = std::max(2, std::min(fh, 720) & ~1);
                        const AVPixelFormat srcFmt = static_cast<AVPixelFormat>(vFrame->format);
                        if (!swsCtx || swsInW != fw || swsInH != fh ||
                            swsOutW != outW || swsOutH != outH || swsInFmt != srcFmt) {
                            if (swsCtx) sws_freeContext(swsCtx);
                            swsInW = fw;
                            swsInH = fh;
                            swsOutW = outW;
                            swsOutH = outH;
                            swsInFmt = srcFmt;
                            swsCtx = sws_getContext(
                                swsInW, swsInH, swsInFmt,
                                swsOutW, swsOutH, AV_PIX_FMT_YUV420P,
                                SWS_FAST_BILINEAR, nullptr, nullptr, nullptr
                            );
                            if (!scaledFrame) scaledFrame = av_frame_alloc();
                            int bufSz = av_image_get_buffer_size(AV_PIX_FMT_YUV420P, swsOutW, swsOutH, 1);
                            scaledBuf.resize(static_cast<size_t>(bufSz));
                            av_image_fill_arrays(
                                scaledFrame->data, scaledFrame->linesize,
                                scaledBuf.data(), AV_PIX_FMT_YUV420P, swsOutW, swsOutH, 1
                            );
                        }
                        if (!swsCtx || !scaledFrame) continue;
                        sws_scale(swsCtx, vFrame->data, vFrame->linesize, 0, swsInH,
                                  scaledFrame->data, scaledFrame->linesize);
                        srcY = scaledFrame->data[0];
                        srcU = scaledFrame->data[1];
                        srcV = scaledFrame->data[2];
                        strideY = scaledFrame->linesize[0];
                        strideU = scaledFrame->linesize[1];
                        strideV = scaledFrame->linesize[2];
                    }

                    // Copy rows into worker-local staging planes OUTSIDE frameMutex_
                    const int uvW = outW / 2;
                    const int uvH = outH / 2;
                    const size_t yBytes = static_cast<size_t>(outW) * static_cast<size_t>(outH);
                    const size_t uvBytes = static_cast<size_t>(uvW) * static_cast<size_t>(uvH);
                    if (stageY.size() != yBytes) stageY.resize(yBytes);
                    if (stageU.size() != uvBytes) stageU.resize(uvBytes);
                    if (stageV.size() != uvBytes) stageV.resize(uvBytes);

                    copyPlaneRows(stageY.data(), outW, srcY, strideY, outW, outH);
                    copyPlaneRows(stageU.data(), uvW, srcU, strideU, uvW, uvH);
                    copyPlaneRows(stageV.data(), uvW, srcV, strideV, uvW, uvH);

                    // Wait until presentation time (capped at 0.40s so initial offset snaps cleanly)
                    const double waitDeadline = monotonicNowSec() + 0.40;
                    while (!stopRequested_.load(std::memory_order_relaxed) &&
                           !sessionStop.load(std::memory_order_relaxed) &&
                           !paused_.load(std::memory_order_relaxed) &&
                           seekGen.load(std::memory_order_acquire) == localSeekGen) {
                        double rem = computeDelaySec();
                        if (rem <= 0.002 || rem > 1.5) break;
                        if (monotonicNowSec() >= waitDeadline) break;
                        SDL_Delay(2);
                    }

                    if (seekGen.load(std::memory_order_acquire) != localSeekGen) break;

                    // O(1) vector swap into shared frame slot (< 1 microsecond lock hold!)
                    {
                        std::lock_guard<std::mutex> lock(frameMutex_);
                        frameBuf_.width = outW;
                        frameBuf_.height = outH;
                        frameBuf_.yPlane.swap(stageY);
                        frameBuf_.uPlane.swap(stageU);
                        frameBuf_.vPlane.swap(stageV);
                        frameBuf_.ptsSec = pts;
                        frameBuf_.dirty = true;
                        hasFirstFrame_.store(true, std::memory_order_release);
                    }
                }
            }

            av_packet_free(&pkt);
        }

        if (swsCtx) sws_freeContext(swsCtx);
        if (scaledFrame) av_frame_free(&scaledFrame);
        av_frame_free(&vFrame);
        videoFinished.store(true);
    });

    // ------------------------------------------------------------------
    // Demux loop (runs on decodeThread_)
    // ------------------------------------------------------------------
    AVPacket* pkt = av_packet_alloc();
    bool eofReached = false;

    while (!stopRequested_.load(std::memory_order_relaxed) && sessionId == sessionCounter_.load()) {
        if (seekRequested_.exchange(false)) {
            double target = seekTargetSec_.load();
            int64_t ts = static_cast<int64_t>(target * AV_TIME_BASE);
            if (av_seek_frame(fmtCtx, -1, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
                videoQ.flush();
                audioQ.flush();
                audioClockSec_.store(target, std::memory_order_release);
                videoClockSec_.store(target, std::memory_order_release);
                hasAudioPts.store(false, std::memory_order_release);
                seekGen.fetch_add(1, std::memory_order_release);
            }
            continue;
        }

        if (paused_.load(std::memory_order_relaxed)) {
            SDL_Delay(12);
            continue;
        }

        int r = av_read_frame(fmtCtx, pkt);
        if (r < 0) {
            if (r == AVERROR_EOF) {
                eofReached = true;
                videoQ.markEof();
                audioQ.markEof();
                // Wait for video & audio queues to finish playing unless user seeks/stops
                while (!stopRequested_.load(std::memory_order_relaxed) &&
                       !seekRequested_.load(std::memory_order_relaxed) &&
                       sessionId == sessionCounter_.load() &&
                       (!videoFinished.load() || !audioFinished.load())) {
                    SDL_Delay(20);
                }
                if (seekRequested_.load(std::memory_order_relaxed)) {
                    eofReached = false;
                    continue;
                }
                break;
            }
            if (stopRequested_.load()) break;
            SDL_Delay(10);
            continue;
        }

        if (pkt->stream_index == videoIdx) {
            if (!videoQ.push(pkt, stopRequested_, sessionStop)) {
                av_packet_unref(pkt);
                break;
            }
        } else if (pkt->stream_index == audioIdx && audioReady) {
            if (!audioQ.push(pkt, stopRequested_, sessionStop)) {
                av_packet_unref(pkt);
                break;
            }
        }
        av_packet_unref(pkt);
    }

    sessionStop.store(true);
    videoQ.abort();
    audioQ.abort();
    bridge_.cancelActiveStreams();

    if (videoThread.joinable()) videoThread.join();
    if (audioThread.joinable()) audioThread.join();

    av_packet_free(&pkt);
    if (swrCtx) swr_free(&swrCtx);
    if (aCtx) avcodec_free_context(&aCtx);
    avcodec_free_context(&vCtx);
    avformat_close_input(&fmtCtx);
    closeAudioOutput();

    if (eofReached && !stopRequested_.load()) {
        state_.store(PlayerState::Ended);
        return true;
    }
    return hasFirstFrame_.load() || stopRequested_.load();
}

void MediaPlayer::render(SDL_Renderer* renderer, int screenW, int screenH) {
    if (!renderer) return;

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);

    int fw = 0;
    int fh = 0;
    bool hasNewFrame = false;
    {
        // O(1) swap out of frameMutex_ (< 1 microsecond!) so GPU upload never stalls videoThread
        std::lock_guard<std::mutex> lock(frameMutex_);
        if (frameBuf_.width > 0 && frameBuf_.height > 0) {
            fw = frameBuf_.width;
            fh = frameBuf_.height;
            if (frameBuf_.dirty) {
                uploadY_.swap(frameBuf_.yPlane);
                uploadU_.swap(frameBuf_.uPlane);
                uploadV_.swap(frameBuf_.vPlane);
                frameBuf_.dirty = false;
                hasNewFrame = true;
            }
        }
    }

    if (fw > 0 && fh > 0 && (!yuvTexture_ || texW_ != fw || texH_ != fh)) {
        if (yuvTexture_) SDL_DestroyTexture(yuvTexture_);
        yuvTexture_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_IYUV, SDL_TEXTUREACCESS_STREAMING, fw, fh);
        if (yuvTexture_) SDL_SetTextureScaleMode(yuvTexture_, SDL_ScaleModeLinear);
        texW_ = fw;
        texH_ = fh;
    }

    if (yuvTexture_ && hasNewFrame && fw == texW_ && fh == texH_ &&
        uploadY_.size() >= static_cast<size_t>(fw * fh)) {
        int uvW = fw / 2;
        SDL_UpdateYUVTexture(
            yuvTexture_,
            nullptr,
            uploadY_.data(), fw,
            uploadU_.data(), uvW,
            uploadV_.data(), uvW
        );
    }

    if (yuvTexture_ && texW_ > 0 && texH_ > 0) {
        double videoAspect = static_cast<double>(texW_) / static_cast<double>(texH_);
        double screenAspect = static_cast<double>(screenW) / static_cast<double>(screenH);
        SDL_Rect dst{};
        if (videoAspect > screenAspect) {
            dst.w = screenW;
            dst.h = static_cast<int>(screenW / videoAspect);
            dst.x = 0;
            dst.y = (screenH - dst.h) / 2;
        } else {
            dst.h = screenH;
            dst.w = static_cast<int>(screenH * videoAspect);
            dst.x = (screenW - dst.w) / 2;
            dst.y = 0;
        }
        SDL_RenderCopy(renderer, yuvTexture_, nullptr, &dst);
    }
}

} // namespace zonafilme
