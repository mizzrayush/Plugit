#pragma once
#include <juce_core/juce_core.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

/**
 * @brief Persistent Disk GLSL Binary ShaderCache (v1) under <AppData>/Plugit/ShaderCache/v1/.
 * Keys binaries by 128-bit dual FNV-1a hash of (vertSource, fragSource, glVendor, glRenderer, glVersion),
 * stores format + raw driver binary with magic/version validation, and enforces a 512 MB LRU budget.
 */
class ShaderCache {
public:
    static constexpr uint32_t kFormatMagic = 0x43534750u; // "PGSC"
    static constexpr uint32_t kCacheVersion = 1u;
    static constexpr uint64_t kDefaultMaxBytes = 512ull * 1024ull * 1024ull;

    explicit ShaderCache(juce::File customDir = {});

    [[nodiscard]] juce::File cacheDirectory() const { return dir_; }

    [[nodiscard]] static std::string computeKey(
        std::string_view vertSource,
        std::string_view fragSource,
        std::string_view glVendor,
        std::string_view glRenderer,
        std::string_view glVersion);

    [[nodiscard]] bool tryLoad(
        const std::string& key,
        uint32_t& outBinaryFormat,
        std::vector<uint8_t>& outBytes) const;

    bool store(
        const std::string& key,
        uint32_t binaryFormat,
        const void* bytes,
        size_t numBytes) const;

    size_t pruneIfExceedsBytes(uint64_t maxBytes = kDefaultMaxBytes) const;
    [[nodiscard]] size_t entryCount() const;
    [[nodiscard]] uint64_t totalBytes() const;

    static juce::File defaultCacheDirectory();

private:
    juce::File dir_;
};

} // namespace plugit::runtime
