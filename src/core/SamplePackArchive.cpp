#include "plugit/core/dsp/SamplePackArchive.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace plugit::core::dsp {

namespace {

constexpr char kMagic[4] = {'P', 'G', 'S', 'P'};

struct PackFileHeader {
    char magic[4]{'P', 'G', 'S', 'P'};
    uint32_t version = 1;
    uint64_t manifestOffset = 0;
    uint64_t manifestSize = 0;
    uint64_t manifestFnv1a64 = 0;
    uint32_t entryCount = 0;
    uint32_t reserved = 0;
};
static_assert(sizeof(PackFileHeader) == 40);

std::string normalizeRelKey(std::string s)
{
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

} // namespace

uint64_t SamplePackArchive::fnv1a64Bytes(const uint8_t* data, size_t size) noexcept
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < size; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

bool SamplePackArchive::packFromBank(
    const MultisampleBank& bank,
    const std::filesystem::path& outPackPath,
    std::string* errOut)
{
    std::unordered_map<std::string, size_t> seenByKey;
    struct PendingEntry {
        std::string relPath;
        std::vector<uint8_t> bytes;
        uint64_t hash = 0;
    };
    std::vector<PendingEntry> entries;

    MultisampleBank cleanBank = bank;
    for (auto& reg : cleanBank.regions) {
        std::string key = normalizeRelKey(reg.samplePath.empty() ? reg.resolvedPath : reg.samplePath);
        if (key.empty())
            continue;
        reg.samplePath = key;
        if (seenByKey.contains(key))
            continue;

        std::vector<uint8_t> payload;
        if (reg.resolvedPath.rfind("embedded://", 0) == 0) {
            const auto span = EmbeddedAudioRegistry::findAsset(reg.resolvedPath);
            if (span.empty()) {
                if (errOut) *errOut = "Missing embedded asset during pack: " + reg.resolvedPath;
                return false;
            }
            payload.assign(span.begin(), span.end());
        } else {
            const std::filesystem::path srcPath = utf8ToPath(!reg.resolvedPath.empty() ? reg.resolvedPath : key);
            std::ifstream ifs(srcPath, std::ios::binary | std::ios::ate);
            if (!ifs) {
                if (errOut) *errOut = "Missing sample file during pack: " + pathToUtf8(srcPath);
                return false;
            }
            const auto fsz = ifs.tellg();
            if (fsz <= 0) {
                if (errOut) *errOut = "Empty sample file during pack: " + pathToUtf8(srcPath);
                return false;
            }
            payload.resize(static_cast<size_t>(fsz));
            ifs.seekg(0, std::ios::beg);
            if (!ifs.read(reinterpret_cast<char*>(payload.data()), fsz)) {
                if (errOut) *errOut = "Read failure during pack: " + pathToUtf8(srcPath);
                return false;
            }
        }

        const uint64_t hash = fnv1a64Bytes(payload.data(), payload.size());
        seenByKey.emplace(key, entries.size());
        entries.push_back(PendingEntry{std::move(key), std::move(payload), hash});
    }

    if (entries.empty()) {
        if (errOut) *errOut = "Cannot pack an empty multisample bank";
        return false;
    }

    std::error_code ec;
    if (outPackPath.has_parent_path())
        std::filesystem::create_directories(outPackPath.parent_path(), ec);

    std::ofstream ofs(outPackPath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Failed to open output .plugsamplepack: " + pathToUtf8(outPackPath);
        return false;
    }

    PackFileHeader hdr;
    ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

    nlohmann::json jManifest;
    jManifest["version"] = kFormatVersion;
    jManifest["bankName"] = cleanBank.bankName.empty() ? pathToUtf8(outPackPath.stem()) : cleanBank.bankName;
    jManifest["sfzText"] = cleanBank.exportToSfz();
    nlohmann::json jEntries = nlohmann::json::array();

    uint64_t cursor = sizeof(PackFileHeader);
    for (const auto& pe : entries) {
        ofs.write(reinterpret_cast<const char*>(pe.bytes.data()), static_cast<std::streamsize>(pe.bytes.size()));
        nlohmann::json je;
        je["relPath"] = pe.relPath;
        je["offset"] = cursor;
        je["size"] = pe.bytes.size();
        je["fnv1a64"] = pe.hash;
        jEntries.push_back(std::move(je));
        cursor += static_cast<uint64_t>(pe.bytes.size());

        const size_t pad = (4u - (pe.bytes.size() % 4u)) % 4u;
        if (pad > 0) {
            static constexpr uint8_t kZero[4] = {};
            ofs.write(reinterpret_cast<const char*>(kZero), static_cast<std::streamsize>(pad));
            cursor += static_cast<uint64_t>(pad);
        }
    }
    jManifest["entries"] = std::move(jEntries);

    const std::string mStr = jManifest.dump();
    hdr.manifestOffset = cursor;
    hdr.manifestSize = static_cast<uint64_t>(mStr.size());
    hdr.manifestFnv1a64 = fnv1a64Bytes(reinterpret_cast<const uint8_t*>(mStr.data()), mStr.size());
    hdr.entryCount = static_cast<uint32_t>(entries.size());

    ofs.write(mStr.data(), static_cast<std::streamsize>(mStr.size()));
    ofs.seekp(0, std::ios::beg);
    ofs.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!ofs.good()) {
        if (errOut) *errOut = "Write failed while sealing .plugsamplepack";
        return false;
    }
    return true;
}

bool SamplePackArchive::verifyAndOpen(
    const std::filesystem::path& packPath,
    SamplePackManifest& outManifest,
    std::string* errOut)
{
    outManifest = SamplePackManifest{};
    std::ifstream ifs(packPath, std::ios::binary | std::ios::ate);
    if (!ifs) {
        if (errOut) *errOut = "Unable to open .plugsamplepack: " + pathToUtf8(packPath);
        return false;
    }
    const auto fileSize = static_cast<uint64_t>(ifs.tellg());
    if (fileSize < sizeof(PackFileHeader)) {
        if (errOut) *errOut = "Corrupt .plugsamplepack (truncated header)";
        return false;
    }

    PackFileHeader hdr{};
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (std::memcmp(hdr.magic, kMagic, 4) != 0 || hdr.version != kFormatVersion) {
        if (errOut) *errOut = "Invalid .plugsamplepack magic/version";
        return false;
    }
    if (hdr.manifestOffset < sizeof(PackFileHeader) || hdr.manifestOffset > fileSize
        || hdr.manifestSize > fileSize - hdr.manifestOffset || hdr.manifestSize == 0) {
        if (errOut) *errOut = "Corrupt .plugsamplepack manifest bounds";
        return false;
    }

    std::string mStr(static_cast<size_t>(hdr.manifestSize), '\0');
    ifs.seekg(static_cast<std::streamoff>(hdr.manifestOffset), std::ios::beg);
    if (!ifs.read(mStr.data(), static_cast<std::streamsize>(hdr.manifestSize))) {
        if (errOut) *errOut = "Failed to read .plugsamplepack manifest";
        return false;
    }
    if (fnv1a64Bytes(reinterpret_cast<const uint8_t*>(mStr.data()), mStr.size()) != hdr.manifestFnv1a64) {
        if (errOut) *errOut = "Checksum mismatch on .plugsamplepack manifest";
        return false;
    }

    nlohmann::json jm;
    try {
        jm = nlohmann::json::parse(mStr);
    } catch (...) {
        if (errOut) *errOut = "Invalid JSON manifest inside .plugsamplepack";
        return false;
    }

    outManifest.version = jm.value("version", 1u);
    outManifest.bankName = jm.value("bankName", std::string{});
    outManifest.sfzText = jm.value("sfzText", std::string{});
    if (!jm.contains("entries") || !jm["entries"].is_array()) {
        if (errOut) *errOut = "Missing entries in .plugsamplepack";
        return false;
    }

    std::vector<uint8_t> scratch;
    for (const auto& je : jm["entries"]) {
        SamplePackEntryInfo info;
        info.relPath = je.value("relPath", std::string{});
        info.dataOffset = je.value("offset", uint64_t{0});
        info.dataSize = je.value("size", uint64_t{0});
        info.fnv1a64 = je.value("fnv1a64", uint64_t{0});
        if (info.relPath.empty() || PathSandbox::containsTraversal(info.relPath)
            || info.dataOffset < sizeof(PackFileHeader)
            || info.dataOffset > hdr.manifestOffset
            || info.dataSize > hdr.manifestOffset - info.dataOffset) {
            if (errOut) *errOut = "Unsafe or out-of-bounds entry in .plugsamplepack: " + info.relPath;
            return false;
        }
        scratch.resize(static_cast<size_t>(info.dataSize));
        ifs.seekg(static_cast<std::streamoff>(info.dataOffset), std::ios::beg);
        if (!ifs.read(reinterpret_cast<char*>(scratch.data()), static_cast<std::streamsize>(info.dataSize))) {
            if (errOut) *errOut = "Read failure verifying entry: " + info.relPath;
            return false;
        }
        if (fnv1a64Bytes(scratch.data(), scratch.size()) != info.fnv1a64) {
            if (errOut) *errOut = "Tamper/checksum mismatch in .plugsamplepack entry: " + info.relPath;
            return false;
        }
        outManifest.entries.push_back(std::move(info));
    }

    outManifest.integrityOk = (outManifest.entries.size() == hdr.entryCount);
    if (!outManifest.integrityOk && errOut)
        *errOut = "Entry count mismatch inside .plugsamplepack";
    return outManifest.integrityOk;
}

bool SamplePackArchive::readEntryBytes(
    const std::filesystem::path& packPath,
    const SamplePackEntryInfo& entry,
    std::vector<uint8_t>& outBytes,
    std::string* errOut)
{
    std::ifstream ifs(packPath, std::ios::binary);
    if (!ifs) {
        if (errOut) *errOut = "Failed to open .plugsamplepack";
        return false;
    }
    outBytes.resize(static_cast<size_t>(entry.dataSize));
    ifs.seekg(static_cast<std::streamoff>(entry.dataOffset), std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(entry.dataSize))) {
        if (errOut) *errOut = "Failed to read .plugsamplepack entry";
        return false;
    }
    if (fnv1a64Bytes(outBytes.data(), outBytes.size()) != entry.fnv1a64) {
        if (errOut) *errOut = "Entry checksum mismatch";
        return false;
    }
    return true;
}

} // namespace plugit::core::dsp
