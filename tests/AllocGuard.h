#pragma once
#include <cstddef>

namespace plugit::testing {

inline thread_local bool g_trackAudioAllocs = false;
inline thread_local size_t g_audioAllocCount = 0;

struct ScopedNoAllocs {
    ScopedNoAllocs() noexcept
    {
        g_audioAllocCount = 0;
        g_trackAudioAllocs = true;
    }
    ~ScopedNoAllocs() noexcept
    {
        g_trackAudioAllocs = false;
    }
    [[nodiscard]] size_t count() const noexcept { return g_audioAllocCount; }
};

} // namespace plugit::testing
