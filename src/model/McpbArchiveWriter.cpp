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
        const uint32_t sz = static_cast<uint32_t>(e.contentBytes.size());
        const uint16_t nameLen = static_cast<uint16_t>(e.archivePath.size());

        // Local file header (30 bytes + filename + STORED payload)
        appendU32(archive, 0x04034b50u);
        appendU16(archive, 20);        // version needed
        appendU16(archive, 0x0800u);   // UTF-8 filename flag
        appendU16(archive, 0);         // compression = STORED
        appendU16(archive, 0);         // mod time
        appendU16(archive, 0x5421u);   // mod date
        appendU32(archive, c32);
        appendU32(archive, sz);
        appendU32(archive, sz);
        appendU16(archive, nameLen);
        appendU16(archive, 0);         // extra len
        archive.append(e.archivePath);
        archive.append(e.contentBytes);

        // Central directory header (46 bytes + filename)
        appendU32(centralDir, 0x02014b50u);
        appendU16(centralDir, 20);      // made by
        appendU16(centralDir, 20);      // needed
        appendU16(centralDir, 0x0800u); // UTF-8
        appendU16(centralDir, 0);       // STORED
        appendU16(centralDir, 0);
        appendU16(centralDir, 0x5421u);
        appendU32(centralDir, c32);
        appendU32(centralDir, sz);
        appendU32(centralDir, sz);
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

    const nlohmann::json manifest = {
        {"dxt_version", "0.2"},
        {"manifest_version", "0.2"},
        {"name", "plugit-docs"},
        {"display_name", "Plugit Studio Local Docs & Patch Builder"},
        {"version", "1.0.0"},
        {"description", "Zero-key offline MCP documentation (599 nodes, 73 runnable Datit programs, 74 Learn tutorials) and local Plugit Patch Builder/Validator."},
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
            {{"name", "plugit_search_docs"}, {"description", "Search 599 Plugit nodes, 73 Datit programs, and 74 Learn tutorials"},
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
            {{"name", "plugit_export_plugin"}, {"description", "Export .plugit to native Standalone/VST3/CLAP/AU via plugit-cli"},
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
            {"README.md", "# Plugit Offline Docs & MCP Server\n\nZero Node.js or cloud API key required. Bundles 599 nodes, 73 runnable Datit programs, 10 Modular Cookbooks, schema_v2, and 74 Learn lessons.\n"}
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
