#include <catch2/catch_test_macros.hpp>
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/model/McpbArchiveWriter.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/mcp/McpServer.h"
#include <array>
#include <filesystem>
#include <fstream>

using namespace plugit;
using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::mcp;

namespace plugit::model::detail {
bool decodeHeadlessPngRgba(const std::vector<uint8_t>& bytes, uint32_t& outW, uint32_t& outH, std::vector<uint8_t>& outRgba);
}

TEST_CASE("Phase 6C Rectify: StyleProfile # comments, brushed_cap, software/vector/hardware, light palette & prose rules", "[phase6c][rectify][style]")
{
    const std::string md =
        "background: #141820 # dark slate backdrop\n"
        "plates: #1E2430 # elevated plate tone\n"
        "knobs: brushed_cap #00B4D8 # brushed cap cyan ring\n"
        "meters: needle_vu # backlit VU\n"
        "wood: walnut\n"
        "font: Space Grotesk\n"
        "look: hardware\n\n"
        "Use no section badges, only one accent, uppercase labels, short control labels, max 5 knobs per section, and a safety limiter.\n";

    const auto p = StyleProfileParser::parseStyleMarkdown(md);
    REQUIRE(p.hasExplicitBackground);
    REQUIRE((p.backgroundColor & 0xFFFFFFu) == 0x141820u);
    REQUIRE(p.hasExplicitPlates);
    REQUIRE((p.platesColor & 0xFFFFFFu) == 0x1E2430u);
    REQUIRE(p.hasExplicitKnobs);
    REQUIRE((p.knobsColor & 0xFFFFFFu) == 0x00B4D8u);
    REQUIRE(p.knobStyle == "brushed_cap");
    REQUIRE(p.meterStyle == "needle_vu");
    REQUIRE(p.hasWoodCheeks);
    REQUIRE(p.lookMode == "hardware");
    REQUIRE(p.fontName == "Space Grotesk");
    REQUIRE(p.noSectionBadges);
    REQUIRE(p.singleAccentOnly);
    REQUIRE(p.uppercaseLabels);
    REQUIRE(p.preferShortLabels);
    REQUIRE(p.preferLimiter);
    REQUIRE(p.maxKnobsPerSection == 5);

    const auto lightOnly = StyleProfileParser::parseStyleMarkdown("background: #F4F6F9\n\nLight airy studio look.\n");
    REQUIRE(lightOnly.hasExplicitBackground);
    REQUIRE(lightOnly.lookMode == "Day");
    REQUIRE((lightOnly.textColor & 0xFFFFFFu) == 0x0F172Au);

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_style_examples_verify";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    REQUIRE(StyleProfileParser::createStyleFolderWithExample(tmpDir, "warm_hardware"));
    REQUIRE(std::filesystem::exists(tmpDir / "style.md", ec));
    REQUIRE(std::filesystem::exists(tmpDir / "examples" / "dark_studio.md", ec));
    REQUIRE(std::filesystem::exists(tmpDir / "examples" / "warm_hardware.md", ec));
    REQUIRE(std::filesystem::exists(tmpDir / "examples" / "light_and_flat.md", ec));
    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 6C Rectify: Pure C++20 Headless PNG decoder decodes RGBA image without JUCE", "[phase6c][rectify][png]")
{
    // Construct valid 2x2 uncompressed RGBA PNG with real zlib Adler-32 + CRC-32
    auto pushU32BE = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<uint8_t>(v & 0xFFu));
    };
    auto addChunk = [&](std::vector<uint8_t>& png, const char tag[4], const std::vector<uint8_t>& payload) {
        pushU32BE(png, static_cast<uint32_t>(payload.size()));
        const size_t crcStart = png.size();
        png.insert(png.end(), tag, tag + 4);
        png.insert(png.end(), payload.begin(), payload.end());
        const uint32_t c = McpbArchiveWriter::crc32(png.data() + crcStart, 4 + payload.size());
        pushU32BE(png, c);
    };

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr = {0, 0, 0, 2, 0, 0, 0, 2, 8, 6, 0, 0, 0}; // 2x2 RGBA8
    addChunk(png, "IHDR", ihdr);

    // 2 scanlines x (1 filter byte + 8 RGBA bytes) = 18 raw bytes
    std::vector<uint8_t> raw = {
        0, 255, 0, 0, 255,   0, 255, 0, 255,
        0, 0, 0, 255, 255,   240, 200, 40, 255
    };
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) { s1 = (s1 + b) % 65521u; s2 = (s2 + s1) % 65521u; }
    const uint32_t adler = (s2 << 16) | s1;
    std::vector<uint8_t> zlib = {0x78, 0x01, 0x01, 18, 0, static_cast<uint8_t>(~18u & 0xFFu), 0xFF};
    zlib.insert(zlib.end(), raw.begin(), raw.end());
    pushU32BE(zlib, adler);
    addChunk(png, "IDAT", zlib);
    addChunk(png, "IEND", {});

    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    REQUIRE(plugit::model::detail::decodeHeadlessPngRgba(png, w, h, rgba));
    REQUIRE(w == 2);
    REQUIRE(h == 2);
    REQUIRE(rgba.size() == 16);
    REQUIRE(rgba[0] == 255);
    REQUIRE(rgba[1] == 0);
    REQUIRE(rgba[5] == 255);
    REQUIRE(rgba[10] == 255);
}

TEST_CASE("Phase 6C Rectify: Assist Quick vs Crafted states, expose param, assistHistory round-trip & SceneModel fields", "[phase6c][rectify][assist]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    AssistExecutionOptions qOpts;
    qOpts.effort = AssistEffortTier::Quick;
    qOpts.applyStyle = true;
    qOpts.activeStyle = StyleProfileParser::parseStyleMarkdown("background: #10151E\nknobs: brushed_cap #22D3EE\nmeters: needle_vu\nwood: true\nlook: hardware\nfont: Space Grotesk\n\nuppercase labels\n");

    PatchDocument qDoc;
    const auto qTurn = AssistEngine::executeOffline(qDoc, "Build a warm subtractive synth with expose cutoff", qOpts, reg);
    REQUIRE(qTurn.validation.valid);
    REQUIRE_FALSE(qDoc.scene().gpuShaderEnabled);
    REQUIRE(qDoc.scene().knobStyle == "brushed_cap");
    REQUIRE(qDoc.scene().meterStyle == "needle_vu");
    REQUIRE(qDoc.scene().hasWoodCheeks);
    REQUIRE(qDoc.scene().uppercaseLabels);
    REQUIRE(qDoc.scene().lookMode == "hardware");
    REQUIRE(qDoc.scene().fontName == "Space Grotesk");
    REQUIRE(qDoc.assistHistory().size() == 1);

    AssistExecutionOptions cOpts = qOpts;
    cOpts.effort = AssistEffortTier::Crafted;
    PatchDocument cDoc;
    const auto cTurn = AssistEngine::executeOffline(cDoc, "Build a crafted 8-voice FM bell synth with chorus", cOpts, reg);
    REQUIRE(cTurn.validation.valid);
    REQUIRE(cDoc.scene().states.size() >= 3);
    // Verify Crafted 3 states actually contain distinct widget values!
    REQUIRE(cDoc.scene().states[0].widgetValues != cDoc.scene().states[1].widgetValues);

    // Save -> Load round-trip preserves assistHistory_ & SceneModel extended fields
    const auto tmpPath = std::filesystem::temp_directory_path() / "plugit_roundtrip_6c.plugit";
    std::string err;
    REQUIRE(cDoc.saveToFile(tmpPath.string(), &err));
    PatchDocument reloaded;
    REQUIRE(reloaded.loadFromFile(tmpPath.string(), reg, &err));
    REQUIRE(reloaded.assistHistory().size() == cDoc.assistHistory().size());
    REQUIRE(reloaded.scene().knobStyle == "brushed_cap");
    REQUIRE(reloaded.scene().meterStyle == "needle_vu");
    REQUIRE(reloaded.scene().hasWoodCheeks);
    REQUIRE(reloaded.scene().uppercaseLabels);
    std::error_code ec;
    std::filesystem::remove(tmpPath, ec);
}

TEST_CASE("Phase 6C Rectify: Validator detects & repairs stopped clocks, modCv bleed, customShader GLSL, indirect 3D & Bang pulse", "[phase6c][rectify][validator]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t osc = doc.addNode(reg, "osc.basic", 40.0f, 100.0f, false);
    const uint64_t env = doc.addNode(reg, "mod.adsr", 200.0f, 220.0f, false);
    const uint64_t vca = doc.addNode(reg, "util.gain", 360.0f, 100.0f, false);
    doc.setNodeParam(vca, "gain", 0.40f, false); // Bleed even WITH modCv connected!
    const uint64_t seq = doc.addNode(reg, "seq.step_seq16", 40.0f, 220.0f, false); // unwired clockIn!
    const uint64_t clk = doc.addNode(reg, "seq.master_clock", 40.0f, 280.0f, false);
    doc.setNodeParam(clk, "bpmOrRatio", 0.0f, false);
    const uint64_t met = doc.addNode(reg, "data.metro", 40.0f, 310.0f, false);
    doc.setNodeParam(met, "enabled", 0.0f, false);
    const uint64_t out = doc.addNode(reg, "core.audio_out", 540.0f, 100.0f, false);

    doc.addCable(SignalType::Audio, osc, 0, vca, 0, false);
    doc.addCable(SignalType::CV, env, 0, vca, 1, false);
    doc.addCable(SignalType::Audio, vca, 0, out, 0, false);
    doc.addCable(SignalType::Audio, vca, 0, out, 1, false);

    // Indirect unreachable 3D sub-chain + invalid customFragmentShader
    const uint64_t s3d = doc.addNode(reg, "scene3d.shape", 40.0f, 340.0f, false);
    const uint64_t grp = doc.addNode(reg, "scene3d.group", 200.0f, 340.0f, false);
    doc.addNode(reg, "scene3d.view", 420.0f, 340.0f, false);
    doc.addCable(SignalType::SceneObject, s3d, 0, grp, 0, false);
    doc.scene().customFragmentShader = "void mainImage(out vec4 c, in vec2 u) { c = vec4(1.0; "; // unclosed!

    const auto pre = PatchValidator::inspectOnly(doc, reg);
    bool hasStop = false, hasBleed = false, hasOrph = false, hasGlsl = false;
    for (const auto& d : pre.diagnostics) {
        if (d.code == "STOPPED_CLOCK") hasStop = true;
        if (d.code == "UNCLOSED_ENV") hasBleed = true;
        if (d.code == "ORPHAN_3D_OBJECT") hasOrph = true;
        if (d.code == "GLSL_SYNTAX") hasGlsl = true;
    }
    REQUIRE(hasStop);
    REQUIRE(hasBleed);
    REQUIRE(hasOrph);
    REQUIRE(hasGlsl);

    doc.scene().customFragmentShader = "void mainImage(out vec4 c, in vec2 u) { c = vec4(u, 0.5, 1.0); }";
    const auto rep = PatchValidator::validateAndRepair(doc, reg, true, 3);
    REQUIRE(doc.findNode(vca)->params.at("gain") == 0.0f);
    REQUIRE(doc.findNode(met)->params.at("enabled") >= 0.5f);
    REQUIRE(doc.findNode(clk)->params.at("bpmOrRatio") >= 60.0f);
    (void) seq;
    REQUIRE_FALSE(rep.toCopyableString().empty());

    // ConvDataToCvNode Bang 15ms pulse test -> must go HIGH on Bang and drop to 0.0 after ~15ms
    auto conv = reg.create("conv.data_to_cv");
    REQUIRE(conv != nullptr);
    conv->prepare(48000.0, 64);
    std::array<DataAtom, 2> inAtoms = {DataAtom{DataAtom::Kind::Bang, 1.0, 0}};
    std::array<float, 64> outBuf{};
    size_t dc = 1;
    PortView inPv{SignalType::Data, {}, {}, nullptr, inAtoms, &dc};
    PortView outPv{SignalType::CV, outBuf, {}, nullptr, {}, nullptr};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = 64;
    conv->processSubBlock(ctx, std::span<const PortView>(&inPv, 1), std::span<PortView>(&outPv, 1));
    REQUIRE(outBuf[0] == 1.0f);
    dc = 0;
    for (int blk = 0; blk < 25; ++blk)
        conv->processSubBlock(ctx, std::span<const PortView>(&inPv, 1), std::span<PortView>(&outPv, 1));
    REQUIRE(outBuf[63] < 0.05f);
}

TEST_CASE("Phase 6C Rectify: All 73 Runnable Datit programs compile, execute & MCP/Tutorials/Pitfalls meet full spec", "[phase6c][rectify][datit73][mcp]")
{
    const auto& progs = McpDocsIndex::datit73Programs();
    REQUIRE(progs.size() == 73);

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    std::string datitErrors;
    for (const auto& prog : progs) {
        const auto fe = core::datit::DatitCompilerFrontend::compileSource(prog.source);
        if (!fe.success) {
            datitErrors += "#" + std::to_string(prog.number) + " " + prog.id + ": " + fe.diagnostics.format(prog.source) + "\n";
        }
    }
    INFO(datitErrors);
    REQUIRE(datitErrors.empty());

    for (const auto& prog : progs) {
        INFO("Datit #" << prog.number << " (" << prog.id << " / " << prog.name << ")");
        const auto fe = core::datit::DatitCompilerFrontend::compileSource(prog.source);
        REQUIRE(fe.success);

        auto vm = reg.create("datit.vm");
        REQUIRE(vm != nullptr);
        std::string err;
        REQUIRE(vm->setProgramSource(prog.source, &err));
        vm->prepare(48000.0, 64);

        std::array<float, 64> inL{}, inR{}, cv1{}, cv2{}, outL{}, outR{};
        for (size_t i = 0; i < 64; ++i) {
            inL[i] = 0.25f * std::sin(static_cast<float>(i) * 0.1f);
            inR[i] = 0.25f * std::cos(static_cast<float>(i) * 0.1f);
            cv1[i] = 0.8f;
            cv2[i] = 0.0f;
        }
        std::array<PortView, 4> ins = {
            PortView{SignalType::Audio, inL, {}, nullptr, {}, nullptr},
            PortView{SignalType::Audio, inR, {}, nullptr, {}, nullptr},
            PortView{SignalType::CV, cv1, {}, nullptr, {}, nullptr},
            PortView{SignalType::CV, cv2, {}, nullptr, {}, nullptr}
        };
        std::array<PortView, 2> outs = {
            PortView{SignalType::Audio, outL, {}, nullptr, {}, nullptr},
            PortView{SignalType::Audio, outR, {}, nullptr, {}, nullptr}
        };
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = 64;
        ctx.isPlaying = true;
        ctx.bpm = 120.0;
        vm->processSubBlock(ctx, ins, outs);
        for (float v : outL) REQUIRE(std::isfinite(v));
        for (float v : outR) REQUIRE(std::isfinite(v));
    }

    const auto& tuts = McpDocsIndex::tutorialCatalog();
    REQUIRE(tuts.size() == 74);
    REQUIRE(tuts.front().id == "L01_sine_out");
    REQUIRE(tuts.back().id == "L74_export_l10");
    REQUIRE(McpDocsIndex::pitfallCatalog().size() >= 12);

    // MCP non-overwriting _edited, unknown URI -32602, dryRun reveal, & schema_v2 inside .mcpb
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_mcp_rectify_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    McpServerSession session(tmpDir / "dl", tmpDir / "inbox");

    const auto badRes = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 901}, {"method", "resources/read"}, {"params", {{"uri", "plugit://docs/nonexistent"}}}});
    REQUIRE(badRes.contains("error"));
    REQUIRE(badRes["error"]["code"].get<int>() == -32602);

    const auto cInst = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 902}, {"method", "tools/call"},
        {"params", {{"name", "plugit_create_instrument"}, {"arguments", {{"prompt", "warm pad"}, {"name", "EditSeqTest"}, {"voices", 6}, {"topology", "West Coast"}}}}}
    });
    const auto p0 = cInst["result"]["structuredContent"]["path"].get<std::string>();
    const auto e1 = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 903}, {"method", "tools/call"}, {"params", {{"name", "plugit_edit_patch"}, {"arguments", {{"path", p0}, {"instruction", "add shimmer reverb"}}}}}});
    const auto e2 = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 904}, {"method", "tools/call"}, {"params", {{"name", "plugit_edit_patch"}, {"arguments", {{"path", p0}, {"instruction", "add chorus"}}}}}});
    REQUIRE(e1["result"]["structuredContent"]["editedPath"].get<std::string>() != e2["result"]["structuredContent"]["editedPath"].get<std::string>());

    const auto rev = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 905}, {"method", "tools/call"}, {"params", {{"name", "plugit_reveal_file"}, {"arguments", {{"path", p0}, {"dryRun", true}}}}}});
    REQUIRE(rev["result"]["structuredContent"]["revealed"].get<bool>());

    const auto outMcpb = tmpDir / "verify.mcpb";
    REQUIRE(McpbArchiveWriter::buildPlugitDocsMcpb(outMcpb, session.registry(), "plugit-mcp"));
    std::ifstream ifs(outMcpb, std::ios::binary);
    const std::string zipBytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    REQUIRE(zipBytes.find("docs/schema_v2.json") != std::string::npos);
    REQUIRE(zipBytes.find("inputSchema") != std::string::npos);

    std::filesystem::remove_all(tmpDir, ec);
}
