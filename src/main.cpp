#include "app.hpp"
#include "http_client.hpp"
#include "ps4_clock.hpp"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>

#if defined(__PS4__) || defined(__ORBIS__)
#include <orbis/Sysmodule.h>
#include <orbis/libkernel.h>

extern "C" int sceSystemServiceLoadExec(const char* path, const char* args[]);
extern "C" int __real_clock_gettime(clockid_t clk_id, struct timespec* tp);

// Fix critical PacBrew musl/libc++ vs PS4 Orbis/FreeBSD kernel ABI mismatch:
// musl headers define Linux CLOCK_MONOTONIC = 1, which fails on PS4 libkernel.
// Route all clock IDs through __real_clock_gettime(0, tp) with a lock-free
// monotonic clamp for FFmpeg, libcurl, libc++, and our MediaPlayer.
extern "C" int __wrap_clock_gettime(clockid_t clk_id, struct timespec* tp) {
    if (!tp) return -1;
    int ret = __real_clock_gettime(static_cast<clockid_t>(0), tp);
    if (ret != 0) return ret;
    if (clk_id != 0 && clk_id != 5 && tp->tv_sec >= 0 && tp->tv_nsec >= 0 && tp->tv_nsec < 1000000000L) {
        static std::atomic<int64_t> lastMonoNs{0};
        int64_t curNs = static_cast<int64_t>(tp->tv_sec) * 1000000000LL + static_cast<int64_t>(tp->tv_nsec);
        int64_t prev = lastMonoNs.load(std::memory_order_relaxed);
        while (curNs > prev && !lastMonoNs.compare_exchange_weak(prev, curNs, std::memory_order_relaxed)) {}
        if (curNs < prev) {
            tp->tv_sec = static_cast<time_t>(prev / 1000000000LL);
            tp->tv_nsec = static_cast<long>(prev % 1000000000LL);
        }
    }
    return 0;
}
#endif

namespace zonafilme {

uint64_t monotonicNowUs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000ULL + static_cast<uint64_t>(ts.tv_nsec) / 1000ULL;
}

double monotonicNowSec() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1000000000.0;
}

uint64_t nowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

int64_t nowUnixSec() {
    struct timeval tv{};
    gettimeofday(&tv, nullptr);
    return static_cast<int64_t>(tv.tv_sec);
}

} // namespace zonafilme

namespace {

void ps4BootLog(const char* fmt, ...) {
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

    ::mkdir("/data/zonafilme", 0777);
    FILE* f = std::fopen("/data/zonafilme/boot.log", "a");
    if (f) {
        std::fprintf(f, "[ZonaFilme] %s\n", buf);
        std::fclose(f);
    }
#endif
}

#if defined(__PS4__) || defined(__ORBIS__)
void initOrbisNetOnly() {
    // Only load NET here (matching proven SilTV PS4 / PacBrew pplay).
    // PacBrew SDL2's PS4_LoadModules() loads SYSTEM_SERVICE, USER_SERVICE, PAD,
    // AUDIOOUT, initializes UserService with valid params, hides the splash screen,
    // and loads libScePigletv2VSH.sprx. Calling sceUserServiceInitialize(nullptr)
    // before SDL_Init breaks PS4_LoadModules() with ALREADY_INITIALIZED (CE-34878-0).
    uint32_t ret = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
    ps4BootLog("LoadModuleInternal(NET) -> 0x%08x", ret);
}
#endif

} // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;

#if defined(__PS4__) || defined(__ORBIS__)
    ::mkdir("/data/zonafilme", 0777);
    if (FILE* f = std::fopen("/data/zonafilme/boot.log", "w")) {
        std::fprintf(f, "[ZonaFilme] === Boot start (v1.0.0 / ZNFL00001) ===\n");
        std::fclose(f);
    }
    initOrbisNetOnly();
    const std::string dataDir = "/data/zonafilme";
    const std::string assetsDir = "/app0/assets";
#else
    const std::string dataDir = "./data_zonafilme";
    const std::string assetsDir = "./assets";
#endif

    ps4BootLog("HttpClient::globalInit");
    zonafilme::HttpClient::globalInit(assetsDir + "/cacert.pem");

    try {
        ps4BootLog("App init (data=%s, assets=%s)", dataDir.c_str(), assetsDir.c_str());
        zonafilme::App app(dataDir, assetsDir);
        if (app.init()) {
            ps4BootLog("App::init OK -> entering main loop");
            app.run();
        } else {
            ps4BootLog("App::init FAILED");
        }
        app.shutdown();
    } catch (const std::exception& ex) {
        ps4BootLog("Unhandled std::exception: %s", ex.what());
    } catch (...) {
        ps4BootLog("Unhandled unknown C++ exception");
    }

    zonafilme::HttpClient::globalCleanup();

#if defined(__PS4__) || defined(__ORBIS__)
    ps4BootLog("Exiting via sceSystemServiceLoadExec");
    sceSystemServiceLoadExec("exit", nullptr);
    while (true) {
        sceKernelUsleep(100000);
    }
#endif
    return 0;
}
