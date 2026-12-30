#pragma once

#include <cstdint>
#include <ctime>

#if defined(__PS4__) || defined(__ORBIS__)
extern "C" {
int __wrap_clock_gettime(clockid_t clk_id, struct timespec* tp);
}
#endif

namespace zonafilme {

// High-precision monotonic clock in microseconds, safe on PS4 OpenOrbis.
uint64_t monotonicNowUs();

// High-precision monotonic clock in seconds, safe on PS4 OpenOrbis.
double monotonicNowSec();

// High-precision monotonic clock in milliseconds, safe on PS4 OpenOrbis.
uint64_t nowMs();

// Current UTC wall-clock Unix timestamp in seconds.
int64_t nowUnixSec();

} // namespace zonafilme
