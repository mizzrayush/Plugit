#include "plugit/runtime/ShaderCache.h"
#include <algorithm>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace plugit::runtime {

namespace {

uint64_t fnv1a64(std::string_view data, uint64_t seed) noexcept
{
    uint64_t h = seed;
    for (unsigned char c : data) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

juce::File ShaderCache::defaultCacheDirectory()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("ShaderCache")
        .getChildFile("v1");
}

ShaderCache::ShaderCache(juce::File customDir)
    : dir_(customDir == juce::File{} ? defaultCacheDirectory() : std::move(customDir))
{
    dir_.createDirectory();
}

std::string ShaderCache::computeKey(
    std::string_view vertSource,
    std::string_view fragSource,
    std::string_view glVendor,
    std::string_view glRenderer,
    std::string_view glVersion)
{
    uint64_t h1 = 14695981039346656037ull;
    uint64_t h2 = 0x9e3779b97f4a7c15ull;
    auto mix = [&](std::string_view s) {
        h1 = fnv1a64(s, h1 ^ 0x243f6a8885a308d3ull);
        h2 = fnv1a64(s, (h2 << 7) ^ (h2 >> 3) ^ 0x13198a2e03707344ull);
    };
    mix(vertSource);
    mix("\x1f");
    mix(fragSource);
    mix("\x1f");
    mix(glVendor);
    mix("\x1f");
    mix(glRenderer);
    mix("\x1f");
    mix(glVersion);

    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << h1 << std::setw(16) << h2;
    return oss.str();
}

bool ShaderCache::tryLoad(
    const std::string& key,
    uint32_t& outBinaryFormat,
    std::vector<uint8_t>& outBytes) const
{
    if (key.empty())
        return false;
    const auto f = dir_.getChildFile(juce::String(key) + ".bin");
    if (!f.existsAsFile())
        return false;

    juce::MemoryBlock mb;
    if (!f.loadFileAsData(mb) || mb.getSize() < 16)
        return false;

    const auto* raw = static_cast<const uint8_t*>(mb.getData());
    uint32_t magic = 0, ver = 0, fmt = 0, sz = 0;
    std::memcpy(&magic, raw + 0, 4);
    std::memcpy(&ver, raw + 4, 4);
    std::memcpy(&fmt, raw + 8, 4);
    std::memcpy(&sz, raw + 12, 4);

    if (magic != kFormatMagic || ver != kCacheVersion || sz == 0 || mb.getSize() != 16 + static_cast<size_t>(sz))
        return false;

    outBinaryFormat = fmt;
    outBytes.assign(raw + 16, raw + 16 + sz);
    // Touch mtime for LRU freshness
    f.setLastModificationTime(juce::Time::getCurrentTime());
    return true;
}

bool ShaderCache::store(
    const std::string& key,
    uint32_t binaryFormat,
    const void* bytes,
    size_t numBytes) const
{
    if (key.empty() || bytes == nullptr || numBytes == 0 || numBytes > (64ull * 1024ull * 1024ull))
        return false;
    dir_.createDirectory();

    const auto f = dir_.getChildFile(juce::String(key) + ".bin");
    juce::MemoryBlock mb(16 + numBytes, false);
    auto* raw = static_cast<uint8_t*>(mb.getData());
    const uint32_t magic = kFormatMagic;
    const uint32_t ver = kCacheVersion;
    const uint32_t sz = static_cast<uint32_t>(numBytes);
    std::memcpy(raw + 0, &magic, 4);
    std::memcpy(raw + 4, &ver, 4);
    std::memcpy(raw + 8, &binaryFormat, 4);
    std::memcpy(raw + 12, &sz, 4);
    std::memcpy(raw + 16, bytes, numBytes);

    const bool ok = f.replaceWithData(mb.getData(), mb.getSize());
    if (ok)
        pruneIfExceedsBytes(kDefaultMaxBytes);
    return ok;
}

size_t ShaderCache::pruneIfExceedsBytes(uint64_t maxBytes) const
{
    if (!dir_.isDirectory())
        return 0;
    auto files = dir_.findChildFiles(juce::File::findFiles, false, "*.bin");
    uint64_t sum = 0;
    struct Entry { juce::File f; int64_t mtime; uint64_t size; };
    std::vector<Entry> list;
    list.reserve(static_cast<size_t>(files.size()));
    for (const auto& f : files) {
        const auto sz = static_cast<uint64_t>(std::max<juce::int64>(0, f.getSize()));
        sum += sz;
        list.push_back({f, f.getLastModificationTime().toMilliseconds(), sz});
    }
    if (sum <= maxBytes)
        return 0;

    std::sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) { return a.mtime < b.mtime; });
    size_t removed = 0;
    for (const auto& e : list) {
        if (sum <= maxBytes) break;
        if (e.f.deleteFile()) {
            sum = (sum >= e.size) ? (sum - e.size) : 0;
            ++removed;
        }
    }
    return removed;
}

size_t ShaderCache::entryCount() const
{
    if (!dir_.isDirectory()) return 0;
    return static_cast<size_t>(dir_.findChildFiles(juce::File::findFiles, false, "*.bin").size());
}

uint64_t ShaderCache::totalBytes() const
{
    if (!dir_.isDirectory()) return 0;
    uint64_t sum = 0;
    for (const auto& f : dir_.findChildFiles(juce::File::findFiles, false, "*.bin"))
        sum += static_cast<uint64_t>(std::max<juce::int64>(0, f.getSize()));
    return sum;
}

} // namespace plugit::runtime
