#pragma once
#include "plugit/core/dsp/MultisampleModel.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::core::dsp {

struct SamplePackEntryInfo {
    std::string relPath;
    uint64_t dataOffset = 0;
    uint64_t dataSize = 0;
    uint64_t fnv1a64 = 0;
};

struct SamplePackManifest {
    uint32_t version = 1;
    std::string bankName;
    std::string sfzText;
    std::vector<SamplePackEntryInfo> entries;
    bool integrityOk = false;
};

class SamplePackArchive {
public:
    static constexpr uint32_t kFormatVersion = 1;

    [[nodiscard]] static uint64_t fnv1a64Bytes(const uint8_t* data, size_t size) noexcept;

    [[nodiscard]] static bool packFromBank(
        const MultisampleBank& bank,
        const std::filesystem::path& outPackPath,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool verifyAndOpen(
        const std::filesystem::path& packPath,
        SamplePackManifest& outManifest,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool readEntryBytes(
        const std::filesystem::path& packPath,
        const SamplePackEntryInfo& entry,
        std::vector<uint8_t>& outBytes,
        std::string* errOut = nullptr);
};

} // namespace plugit::core::dsp
