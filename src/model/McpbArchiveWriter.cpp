#include "plugit/model/McpbArchiveWriter.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/McpDocsIndex.h"
#include <nlohmann/json.hpp>
#include <array>
#include <fstream>

namespace plugit::model {

namespace {

void appendU16(std::string& buf, uint16_t v)
{
    buf.push_back(static_cast<char>(v & 0xffu));
    buf.push_back(static_cast<char>((v >> 8) & 0xffu));
}

void appendU32(std::string& buf, uint32_t v)
{
    buf.push_back(static_cast<char>(v & 0xffu));
    buf.push_back(static_cast<char>((v >> 8) & 0xffu));
    buf.push_back(static_cast<char>((v >> 16) & 0xffu));
    buf.push_back(static_cast<char>((v >> 24) & 0xffu));
}

// Pure-C++20 RFC 1951 Fixed-Huffman + LZ77 DEFLATE encoder (no external zlib dependency).
class BitWriterLsb {
public:
    explicit BitWriterLsb(std::string& out) : out_(out) {}

    void writeBitsLsb(uint32_t val, int count)
    {
        for (int i = 0; i < count; ++i) {
            curByte_ |= static_cast<uint8_t>(((val >> i) & 1u) << bitPos_);
            if (++bitPos_ == 8) {
                out_.push_back(static_cast<char>(curByte_));
                curByte_ = 0;
                bitPos_ = 0;
            }
        }
    }

    void writeBitsMsb(uint32_t code, int count)
    {
        for (int i = count - 1; i >= 0; --i) {
            curByte_ |= static_cast<uint8_t>(((code >> i) & 1u) << bitPos_);
            if (++bitPos_ == 8) {
                out_.push_back(static_cast<char>(curByte_));
                curByte_ = 0;
                bitPos_ = 0;
            }
        }
    }

    void flush()
    {
        if (bitPos_ > 0) {
            out_.push_back(static_cast<char>(curByte_));
            curByte_ = 0;
            bitPos_ = 0;
        }
    }

private:
    std::string& out_;
    uint8_t curByte_ = 0;
    int bitPos_ = 0;
};

void emitFixedLitLen(BitWriterLsb& bw, uint32_t sym)
{
    if (sym <= 143u)      bw.writeBitsMsb(0x030u + sym, 8);
    else if (sym <= 255u) bw.writeBitsMsb(0x190u + (sym - 144u), 9);
    else if (sym <= 279u) bw.writeBitsMsb(sym - 256u, 7);
    else                  bw.writeBitsMsb(0x0C0u + (sym - 280u), 8);
}

std::string deflateFixedHuffman(std::string_view src)
{
    static constexpr std::array<uint16_t, 29> kLenBase = {
        3,4,5,6,7,8,9,10, 11,13,15,17, 19,23,27,31, 35,43,51,59,
        67,83,99,115, 131,163,195,227, 258
    };
    static constexpr std::array<uint8_t, 29> kLenExtra = {
        0,0,0,0,0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3, 4,4,4,4, 5,5,5,5, 0
    };
    static constexpr std::array<uint16_t, 30> kDistBase = {
        1,2,3,4, 5,7, 9,13, 17,25, 33,49, 65,97, 129,193,
        257,385, 513,769, 1025,1537, 2049,3073, 4097,6145, 8193,12289, 16385,24577
    };
    static constexpr std::array<uint8_t, 30> kDistExtra = {
        0,0,0,0, 1,1, 2,2, 3,3, 4,4, 5,5, 6,6, 7,7, 8,8, 9,9, 10,10, 11,11, 12,12, 13,13
    };

    std::string out;
    out.reserve(src.size() / 2 + 16);
    BitWriterLsb bw(out);
    bw.writeBitsLsb(1u, 1); // BFINAL = 1
    bw.writeBitsLsb(1u, 2); // BTYPE = 01 (Fixed Huffman)

    const size_t n = src.size();
    const auto* data = reinterpret_cast<const uint8_t*>(src.data());

    std::vector<int32_t> head(65536, -1);
    std::vector<int32_t> prev(32768, -1);

    auto hash3 = [data](size_t idx) noexcept -> uint32_t {
        return (static_cast<uint32_t>(data[idx]) * 2654435761u
              ^ (static_cast<uint32_t>(data[idx + 1]) << 8)
              ^ static_cast<uint32_t>(data[idx + 2])) & 0xFFFFu;
    };

    size_t pos = 0;
    while (pos < n) {
        size_t bestLen = 0;
        size_t bestDist = 0;

        if (pos + 3 <= n) {
            const uint32_t h = hash3(pos);
            int32_t cand = head[h];
            const size_t maxLen = std::min<size_t>(258, n - pos);
            for (int chain = 0; chain < 16 && cand >= 0; ++chain) {
                const size_t cPos = static_cast<size_t>(cand);
                if (pos - cPos > 32768u || pos == cPos)
                    break;
                if (data[cPos + bestLen] == data[pos + bestLen]) {
                    size_t l = 0;
                    while (l < maxLen && data[cPos + l] == data[pos + l])
                        ++l;
                    if (l >= 3 && l > bestLen) {
                        bestLen = l;
                        bestDist = pos - cPos;
                        if (l == maxLen)
                            break;
                    }
                }
                cand = prev[cPos & 32767u];
            }
            prev[pos & 32767u] = head[h];
            head[h] = static_cast<int32_t>(pos);
        }

        if (bestLen >= 3) {
            // Emit Length symbol 257..285
            size_t lenIdx = 28;
            for (size_t i = 0; i < kLenBase.size(); ++i) {
                if (i + 1 == kLenBase.size() || bestLen < kLenBase[i + 1]) {
                    lenIdx = i;
                    break;
                }
            }
            emitFixedLitLen(bw, 257u + static_cast<uint32_t>(lenIdx));
            if (kLenExtra[lenIdx] > 0)
                bw.writeBitsLsb(static_cast<uint32_t>(bestLen - kLenBase[lenIdx]), kLenExtra[lenIdx]);

            // Emit Distance symbol 0..29
            size_t distIdx = 29;
            for (size_t i = 0; i < kDistBase.size(); ++i) {
                if (i + 1 == kDistBase.size() || bestDist < kDistBase[i + 1]) {
                    distIdx = i;
                    break;
                }
            }
            bw.writeBitsMsb(static_cast<uint32_t>(distIdx), 5);
            if (kDistExtra[distIdx] > 0)
                bw.writeBitsLsb(static_cast<uint32_t>(bestDist - kDistBase[distIdx]), kDistExtra[distIdx]);

            // Insert intermediate positions into hash chain
            const size_t endMatch = pos + bestLen;
            ++pos;
            while (pos < endMatch) {
                if (pos + 3 <= n) {
                    const uint32_t h = hash3(pos);
                    prev[pos & 32767u] = head[h];
                    head[h] = static_cast<int32_t>(pos);
                }
                ++pos;
            }
        } else {
            emitFixedLitLen(bw, data[pos]);
            ++pos;
        }
    }

    emitFixedLitLen(bw, 256u); // End-of-block
    bw.flush();
    return out;
}

} // namespace

uint32_t McpbArchiveWriter::crc32(const void* data, size_t size) noexcept
{
    static constexpr auto kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int b = 0; b < 8; ++b)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();

    const auto* p = static_cast<const uint8_t*>(data);
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i)
        crc = kTable[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

bool McpbArchiveWriter::writeZipArchive(
    const std::filesystem::path& outPath,
    const std::vector<McpbFileEntry>& entries,
    std::string* errOut)
{
    std::error_code ec;
    if (outPath.has_parent_path())
        std::filesystem::create_directories(outPath.parent_path(), ec);

    std::string archive;
    std::string centralDir;

    for (const auto& e : entries) {
        const uint32_t localOffset = static_cast<uint32_t>(archive.size());
        const uint32_t c32 = crc32(e.contentBytes.data(), e.contentBytes.size());
        const uint32_t uncompSz = static_cast<uint32_t>(e.contentBytes.size());
        const std::string deflated = (e.contentBytes.size() >= 16384u)
            ? deflateFixedHuffman(e.contentBytes)
            : std::string{};
        const bool useDeflate = (!deflated.empty() && deflated.size() < e.contentBytes.size());
        const uint16_t method = useDeflate ? uint16_t{8} : uint16_t{0};
        const std::string_view payload = useDeflate ? std::string_view(deflated) : std::string_view(e.contentBytes);
        const uint32_t compSz = static_cast<uint32_t>(payload.size());
        const uint16_t nameLen = static_cast<uint16_t>(e.archivePath.size());

        // Local file header (30 bytes + filename + compressed/stored payload)
        appendU32(archive, 0x04034b50u);
        appendU16(archive, 20);        // version needed
        appendU16(archive, 0x0800u);   // UTF-8 filename flag
        appendU16(archive, method);    // 8 = DEFLATE, 0 = STORED fallback
        appendU16(archive, 0);         // mod time
        appendU16(archive, 0x5421u);   // mod date
        appendU32(archive, c32);
        appendU32(archive, compSz);
        appendU32(archive, uncompSz);
        appendU16(archive, nameLen);
        appendU16(archive, 0);         // extra len
        archive.append(e.archivePath);
        archive.append(payload);

        // Central directory header (46 bytes + filename)
        appendU32(centralDir, 0x02014b50u);
        appendU16(centralDir, 20);      // made by
        appendU16(centralDir, 20);      // needed
        appendU16(centralDir, 0x0800u); // UTF-8
        appendU16(centralDir, method);
        appendU16(centralDir, 0);
        appendU16(centralDir, 0x5421u);
        appendU32(centralDir, c32);
        appendU32(centralDir, compSz);
        appendU32(centralDir, uncompSz);
        appendU16(centralDir, nameLen);
        appendU16(centralDir, 0);       // extra len
        appendU16(centralDir, 0);       // comment len
        appendU16(centralDir, 0);       // disk
        appendU16(centralDir, 0);       // internal attrs
        appendU32(centralDir, 0);       // external attrs
        appendU32(centralDir, localOffset);
        centralDir.append(e.archivePath);
    }

    const uint32_t cdOffset = static_cast<uint32_t>(archive.size());
    const uint32_t cdSize = static_cast<uint32_t>(centralDir.size());
    archive.append(centralDir);

    // End of Central Directory (22 bytes)
    appendU32(archive, 0x06054b50u);
    appendU16(archive, 0);
    appendU16(archive, 0);
    appendU16(archive, static_cast<uint16_t>(entries.size()));
    appendU16(archive, static_cast<uint16_t>(entries.size()));
    appendU32(archive, cdSize);
    appendU32(archive, cdOffset);
    appendU16(archive, 0);

    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errOut) *errOut = "Cannot open output .mcpb file: " + outPath.string();
        return false;
    }
    ofs.write(archive.data(), static_cast<std::streamsize>(archive.size()));
    return ofs.good();
}

bool McpbArchiveWriter::buildPlugitDocsMcpb(
    const std::filesystem::path& outPath,
    const nodes::NodeRegistry& registry,
    std::string_view mcpExecutablePath,
    std::string* errOut)
{
    std::error_code binEc;
    const std::filesystem::path exeFsPath(mcpExecutablePath);
    const bool hasRealBinary = !mcpExecutablePath.empty()
        && std::filesystem::exists(exeFsPath, binEc)
        && std::filesystem::is_regular_file(exeFsPath, binEc);
    const std::string bundledRelPath = hasRealBinary
        ? ("server/" + exeFsPath.filename().string())
        : std::string(mcpExecutablePath);
    const std::string cmdEntry = hasRealBinary
        ? ("${__dirname}/" + bundledRelPath)
        : std::string(mcpExecutablePath);

    auto objSchema = [](std::initializer_list<const char*> props, std::initializer_list<const char*> reqs) {
        nlohmann::json p = nlohmann::json::object();
        for (const char* k : props) {
            const std::string_view sv(k);
            const char* typ = "string";
            if (sv == "limit" || sv == "voices") typ = "integer";
            else if (sv == "autoPlay" || sv == "syncToStudio" || sv == "customVm" || sv == "isFx"
                     || sv == "autoRepair" || sv == "dryRun" || sv == "codegenOnly")
                typ = "boolean";
            p[k] = nlohmann::json{{"type", typ}};
        }
        nlohmann::json r = nlohmann::json::array();
        for (const char* k : reqs) r.push_back(k);
        return nlohmann::json{{"type", "object"}, {"properties", p}, {"required", r}};
    };

    const std::string nodeCountStr = std::to_string(registry.count());
    const nlohmann::json manifest = {
        {"dxt_version", "0.2"},
        {"manifest_version", "0.2"},
        {"name", "plugit-docs"},
        {"display_name", "Plugit Studio Local Docs & Patch Builder"},
        {"version", "1.0.0"},
        {"description", "Zero-key offline MCP documentation (" + nodeCountStr + " nodes, 73 runnable Datit programs, 74 Learn tutorials) and local Plugit Patch Builder/Validator."},
        {"author", {{"name", "Plugit"}}},
        {"server", {
            {"type", "binary"},
            {"entry_point", bundledRelPath},
            {"mcp_config", {
                {"command", cmdEntry},
                {"args", {"--stdio"}}
            }}
        }},
        {"tools", nlohmann::json::array({
            {{"name", "plugit_search_docs"}, {"description", "Search " + nodeCountStr + " Plugit nodes, 73 Datit programs, and 74 Learn tutorials"},
             {"inputSchema", objSchema({"query", "kind", "limit"}, {"query"})}},
            {{"name", "plugit_get_node_spec"}, {"description", "Get exact port names, signal types, and parameter ranges for a Plugit node"},
             {"inputSchema", objSchema({"typeId"}, {"typeId"})}},
            {{"name", "plugit_inspect_patch"}, {"description", "Read structural outline of a .plugit patch"},
             {"inputSchema", objSchema({"path"}, {"path"})}},
            {{"name", "plugit_create_instrument"}, {"description", "Synthesize & validate a complete polyphonic synth .plugit into Downloads"},
             {"inputSchema", objSchema({"prompt", "name", "topology", "shape", "voices", "fx", "autoPlay", "styleFolder", "syncToStudio"}, {"prompt"})}},
            {{"name", "plugit_create_fx"}, {"description", "Synthesize & validate a multi-stage FX .plugit into Downloads"},
             {"inputSchema", objSchema({"prompt", "archetype", "stages", "name", "styleFolder", "syncToStudio"}, {"prompt"})}},
            {{"name", "plugit_create_scene_game"}, {"description", "Create & validate an Audio-Reactive 3D Physics Stage, Shader World, or 2D QuickJS Arcade .plugit"},
             {"inputSchema", objSchema({"prompt", "mode", "name", "styleFolder", "syncToStudio"}, {"prompt"})}},
            {{"name", "plugit_create_datit_patch"}, {"description", "Create & validate a custom Datit VM or Built-in Datit Library DSP .plugit rack or synth"},
             {"inputSchema", objSchema({"prompt", "program", "moduleTypeId", "customVm", "isFx", "name", "styleFolder", "syncToStudio"}, {"prompt"})}},
            {{"name", "plugit_inspect_style"}, {"description", "Parse active style.md + references/ palette images & examples"},
             {"inputSchema", objSchema({"styleFolder"}, {"styleFolder"})}},
            {{"name", "plugit_edit_patch"}, {"description", "Apply surgical deltas safely producing *_edited.plugit"},
             {"inputSchema", objSchema({"path", "instruction", "styleFolder", "syncToStudio"}, {"path", "instruction"})}},
            {{"name", "plugit_validate_patch"}, {"description", "Run PatchValidator, missed-clock-pulse detector, GLSL/QuickJS checks & 256-sample audio sanity render"},
             {"inputSchema", objSchema({"path", "autoRepair"}, {"path"})}},
            {{"name", "plugit_restyle_patch"}, {"description", "Apply style.md and references/ palette onto Front Panel widgets"},
             {"inputSchema", objSchema({"path", "styleFolder", "prompt"}, {"path"})}},
            {{"name", "plugit_diff_patches"}, {"description", "Compute structural patch diff"},
             {"inputSchema", objSchema({"pathA", "pathB"}, {"pathA", "pathB"})}},
            {{"name", "plugit_reveal_file"}, {"description", "Reveal generated patch or binary in OS file browser"},
             {"inputSchema", objSchema({"path", "dryRun"}, {"path"})}},
            {{"name", "plugit_export_plugin"}, {"description", "Export .plugit to native Windows Standalone/VST3/CLAP (or portable macOS/Linux source) via plugit-cli"},
             {"inputSchema", objSchema({"path", "outDir", "name", "formats", "codegenOnly"}, {"path", "outDir"})}},
            {{"name", "plugit_write_patch_json"}, {"description", "Write & validate a raw PatchDocument JSON object or string directly to .plugit"},
             {"inputSchema", objSchema({"patchJson", "name", "autoRepair", "syncToStudio"}, {"patchJson"})}}
        })}
    };

    nlohmann::json nodesArr = nlohmann::json::array();
    for (const auto* m : registry.allMetadata()) {
        const auto d = McpDocsIndex::describeNode(registry, m->typeId);
        nodesArr.push_back({
            {"typeId", d.typeId}, {"displayName", d.displayName}, {"category", d.category},
            {"ports", d.ports}, {"parameters", d.parameters}
        });
    }

    nlohmann::json tutorialsArr = nlohmann::json::array();
    for (const auto& t : McpDocsIndex::tutorialCatalog()) {
        tutorialsArr.push_back({
            {"number", t.number}, {"id", t.id}, {"track", t.track},
            {"title", t.title}, {"summary", t.summary}
        });
    }

    nlohmann::json pitfallsArr = nlohmann::json::array();
    for (const auto& [k, v] : McpDocsIndex::pitfallCatalog())
        pitfallsArr.push_back({{"code", k}, {"guidance", v}});

    nlohmann::json modulesArr = nlohmann::json::array();
    for (const auto& sp : FactoryModuleLibrary6B::allSpecs())
        modulesArr.push_back({{"id", sp.id}, {"name", sp.name}, {"category", sp.category}, {"primary", sp.primaryNodeTypeId}});

    nlohmann::json datitArr = nlohmann::json::array();
    const auto& cat73 = McpDocsIndex::datitCatalog();
    const auto& run73 = McpDocsIndex::datit73Programs();
    for (size_t i = 0; i < cat73.size(); ++i) {
        const auto& dp = cat73[i];
        nlohmann::json dj = {
            {"number", dp.number}, {"name", dp.name}, {"category", dp.category},
            {"params", dp.paramsSpec}, {"algorithm", dp.algorithm}
        };
        if (i < run73.size()) {
            dj["id"] = run73[i].id;
            dj["isFx"] = run73[i].isFx;
            dj["isInstrument"] = run73[i].isInstrument;
            dj["paramLabels"] = run73[i].paramLabels;
            dj["source"] = run73[i].source;
        }
        datitArr.push_back(std::move(dj));
    }

    nlohmann::json cookbooksArr = nlohmann::json::array();
    for (const auto& cb : McpDocsIndex::cookbookCatalog()) {
        cookbooksArr.push_back({
            {"id", cb.id}, {"title", cb.title}, {"category", cb.category},
            {"summary", cb.summary}, {"nodeChain", cb.nodeChain}, {"pitfallNote", cb.pitfallNote}
        });
    }

    const nlohmann::json schemaV2 = {
        {"schemaVersion", 1},
        {"formats", {"Standalone", "VST3", "CLAP", "AU"}},
        {"subBlockSamples", 64},
        {"requiredKeys", {"schemaVersion", "meta", "exportConfig", "graph", "scene", "assistHistory"}},
        {"graphStructure", {
            {"nodes", {"id", "typeId", "label", "pos", "params", "state", "subgraph"}},
            {"cables", {"id", "signalType", "srcNodeId", "srcPort", "dstNodeId", "dstPort"}}
        }},
        {"sceneLookFields", {"fontName", "lookMode", "knobStyle", "meterStyle", "knobsColor", "hasWoodCheeks", "noSectionBadges", "singleAccentOnly", "uppercaseLabels"}},
        {"datitContract", {
            {"classicPorts", {"inL", "inR", "cv1", "cv2", "outL", "outR"}},
            {"macroParams", "p0..p31 normalized [0..1] + mix"}
        }}
    };

    std::vector<McpbFileEntry> entries;
    try {
        entries = {
            {"manifest.json", manifest.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/schema_v2.json", schemaV2.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/nodes_599.json", nodesArr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/tutorials_74.json", tutorialsArr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/datit_73.json", datitArr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/cookbooks.json", cookbooksArr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/modules_factory.json", modulesArr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"docs/pitfalls.json", pitfallsArr.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)},
            {"README.md", "# Plugit Offline Docs & MCP Server\n\nZero Node.js or cloud API key required. Bundles " + nodeCountStr + " nodes, 73 runnable Datit programs, 10 Modular Cookbooks, schema_v2, and 74 Learn lessons.\n"}
        };
        if (hasRealBinary) {
            std::ifstream binIn(exeFsPath, std::ios::binary);
            if (binIn.is_open()) {
                std::string binBytes((std::istreambuf_iterator<char>(binIn)), std::istreambuf_iterator<char>());
                if (!binBytes.empty())
                    entries.push_back({bundledRelPath, std::move(binBytes)});
            }
        }
    } catch (const std::exception& ex) {
        if (errOut) *errOut = std::string("JSON serialization error while building .mcpb: ") + ex.what();
        return false;
    }

    return writeZipArchive(outPath, entries, errOut);
}

} // namespace plugit::model
