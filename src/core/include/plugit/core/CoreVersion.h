#pragma once
#include <cstdint>

namespace plugit::core {

inline constexpr uint32_t kCoreAbiVersion = 1;
inline constexpr size_t kSubBlockSize = 64;
inline constexpr size_t kMaxPolyVoices = 128;
inline constexpr size_t kMaxStudioDawParameters = 128;

uint32_t getCoreAbiVersion() noexcept;

} // namespace plugit::core
