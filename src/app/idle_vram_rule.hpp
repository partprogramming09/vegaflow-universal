#pragma once
// When the window re-reads the VRAM numbers itself (the daemon sends none at rest). Pure, so the unit tests reach it.

#include <chrono>
#include <cstdint>

namespace vegaflow::app {

inline constexpr std::chrono::milliseconds kIdleVramMaxAge{2000};

/// True when the cached sample cannot be reused: none yet, taken for another adapter (the local hardware read ends after the first
/// ticks, so the first sample may be for luid 0 = adapter 0, and the real luid must not wait out the 2 s), or older than 2 s.
inline bool IdleVramNeedsRead(bool have_sample, uint64_t sampled_luid, uint64_t luid, std::chrono::milliseconds age) {
    return !have_sample || sampled_luid != luid || age >= kIdleVramMaxAge;
}

} // namespace vegaflow::app
