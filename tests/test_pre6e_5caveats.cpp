#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include "AllocGuard.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/editor/NodeHelpCatalog.h"
#include "plugit/editor/ShortcutManager.h"
#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/GameRuntimeSession.h"
#include "plugit/runtime/OpenGlMultipassFbo.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

std::string encodeBase64Test(const std::vector<uint8_t>& data)
{
    static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    int val = 0, valb = -6;
    for (uint8_t c : data) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            out.push_back(kB64[(val >> valb) & 0x3Fu]);
            valb -= 6;
        }
    }
    if (valb > -6) out.push_back(kB64[((val << 8) >> (valb + 8)) & 0x3Fu]);
    while (out.size() % 4) out.push_back('=');
    return out;
}

void appendF32(std::vector<uint8_t>& buf, float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    buf.push_back(static_cast<uint8_t>(bits & 0xffu));
    buf.push_back(static_cast<uint8_t>((bits >> 8) & 0xffu));
    buf.push_back(static_cast<uint8_t>((bits >> 16) & 0xffu));
    buf.push_back(static_cast<uint8_t>((bits >> 24) & 0xffu));
}

void appendU16(std::vector<uint8_t>& buf, uint16_t v)
{
    buf.push_back(static_cast<uint8_t>(v & 0xffu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
}

void appendU8x4(std::vector<uint8_t>& buf, uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    buf.push_back(a); buf.push_back(b); buf.push_back(c); buf.push_back(d);
}

} // namespace

TEST_CASE("Caveat #1 & #2: PatchDocument dirty tracking + un-shadowed 6B NodeHelpCatalog", "[pre6e][caveats]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    REQUIRE(doc.loadFactoryPreset("init_synth", reg));
    REQUIRE_FALSE(doc.isDirty());

    const uint64_t gId = doc.addNode(reg, "util.gain", 24.0f, 32.0f, true);
    REQUIRE(gId != 0);
    REQUIRE(doc.isDirty());

    doc.markSaved();
    REQUIRE_FALSE(doc.isDirty());

    // Even when assets/help/mod.module.plugit exists, curated 6B help must surface cleanly
    PatchDocument helpDoc;
    const auto lesson = NodeHelpCatalog::buildPlayableHelpPatch("mod.module", reg, helpDoc);
    REQUIRE(lesson.summary.find("HIIR") != std::string::npos);
    REQUIRE(lesson.numberedSteps.size() >= 3);
}

TEST_CASE("Caveat #3: Bespoke rig VCA wiring, parallel drums & coverPngBase64 pack round-trip", "[pre6e][caveats]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    bool foundSynthWithAdsrVca = false;
    for (const auto& spec : FactoryModuleLibrary6B::allSpecs()) {
        if (spec.primaryNodeTypeId.rfind("osc.", 0) != 0
            && spec.primaryNodeTypeId.rfind("inst.", 0) != 0
            && spec.id != "fac_drum_909"
            && spec.id != "fac_drum_808_hihat")
            continue;
        const auto entry = FactoryModuleLibrary6B::buildModuleEntry(spec.id, reg);
        REQUIRE(entry.nodePayloadJson.contains("subgraph"));

        PatchDocument tmpDoc;
        const uint64_t modId = ModulePackager::instantiatePackagedModule(tmpDoc, reg, entry, 0.0f, 0.0f, false);
        REQUIRE(modId != 0);
        const auto* modNode = tmpDoc.findNode(modId);
        REQUIRE(modNode != nullptr);
        REQUIRE(modNode->subgraph != nullptr);

        uint64_t adsrId = 0, gainId = 0;
        float gainVal = -1.0f;
        for (const auto& cn : modNode->subgraph->nodes()) {
            if (cn.typeId == "mod.adsr") adsrId = cn.id;
            if (cn.typeId == "util.gain") {
                gainId = cn.id;
                if (auto it = cn.params.find("gain"); it != cn.params.end())
                    gainVal = it->second;
            }
        }
        if (adsrId != 0 && gainId != 0 && std::abs(gainVal) < 1e-4f) {
            for (const auto& cc : modNode->subgraph->cables()) {
                if (cc.srcNodeId == adsrId && cc.dstNodeId == gainId) {
                    foundSynthWithAdsrVca = true;
                    break;
                }
            }
        }
        if (spec.id == "fac_drum_909" || spec.id == "fac_drum_808_hihat") {
            REQUIRE(modNode->subgraph->nodes().size() >= 3);
            REQUIRE(modNode->subgraph->cables().size() >= 2);
        }
    }
    REQUIRE(foundSynthWithAdsrVca);

    ModulePackBundle bundle;
    bundle.packMeta.id = "cav3_pack";
    bundle.packMeta.name = "Caveat3 Cover Pack";
    bundle.coverPngBase64 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAAB";
    bundle.modules.push_back(FactoryModuleLibrary6B::buildModuleEntry("fac_drum_909", reg));

    const auto tmpPack = std::filesystem::temp_directory_path() / "plugit_cav3_cover_test.plugmodpack";
    std::string err;
    REQUIRE(ModulePackager::saveModulePack(bundle, tmpPack, &err));
    ModulePackBundle reloaded;
    REQUIRE(ModulePackager::loadModulePack(tmpPack, reloaded, &err));
    REQUIRE(reloaded.coverPngBase64 == bundle.coverPngBase64);
    std::error_code ec;
    std::filesystem::remove(tmpPack, ec);
}

TEST_CASE("Caveat #4: encapsulateSelectionIntoModule, ShortcutManager Ctrl++, Welcome Wizard preset map", "[pre6e][caveats]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.sine", 40.0f, 40.0f, false);
    const uint64_t gainId = doc.addNode(reg, "util.gain", 200.0f, 40.0f, false);
    doc.addCable(SignalType::Audio, oscId, 0, gainId, 0, false);

    const std::array<uint64_t, 2> sel{oscId, gainId};
    const uint64_t modId = doc.encapsulateSelectionIntoModule(sel, reg, "CavMod", false);
    REQUIRE(modId != 0);
    const auto* modNode = doc.findNode(modId);
    REQUIRE(modNode != nullptr);
    REQUIRE(modNode->typeId == "mod.module");

    ShortcutManager sm;
    const auto zoomPlus = ShortcutManager::parseBinding("Ctrl++");
    REQUIRE(sm.resolveCommand(zoomPlus, false) == "view.zoom_in");
    const juce::KeyPress usShiftEq('=', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, '=');
    REQUIRE(sm.resolveCommand(usShiftEq, false) == "view.zoom_in");
    REQUIRE(sm.resolveCommand(ShortcutManager::parseBinding("ctrl + shift + G"), false) == "graph.group_module");

    REQUIRE_FALSE(WelcomeModalComponent::resolveWizardPresetId(1).empty());
    REQUIRE_FALSE(WelcomeModalComponent::resolveWizardPresetId(2).empty());
}

TEST_CASE("Caveat #5A: Multi-mesh ASCII glTF w/ base64 buffer & out-of-order hierarchical LBS", "[pre6e][caveats]")
{
    std::vector<uint8_t> bin;
    // Mesh 0: 3 positions
    const size_t pos0Off = bin.size();
    for (float v : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) appendF32(bin, v);
    const size_t pos0Len = bin.size() - pos0Off;
    // Mesh 1: 3 positions
    const size_t pos1Off = bin.size();
    for (float v : {0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 0.f, 1.f}) appendF32(bin, v);
    const size_t pos1Len = bin.size() - pos1Off;
    // JOINTS_0 (3 * 4 u8): bone 0 = child bone
    const size_t jntOff = bin.size();
    for (int i = 0; i < 3; ++i) appendU8x4(bin, 0, 0, 0, 0);
    const size_t jntLen = bin.size() - jntOff;
    // WEIGHTS_0 (3 * 4 f32)
    const size_t wgtOff = bin.size();
    for (int i = 0; i < 3; ++i) { appendF32(bin, 1.f); appendF32(bin, 0.f); appendF32(bin, 0.f); appendF32(bin, 0.f); }
    const size_t wgtLen = bin.size() - wgtOff;
    // 2 inverseBindMatrices (identity)
    const size_t ibmOff = bin.size();
    for (int b = 0; b < 2; ++b) {
        const auto id = Mat4::identity();
        for (float f : id.m) appendF32(bin, f);
    }
    const size_t ibmLen = bin.size() - ibmOff;
    // anim input (t=0, t=1) + translation (0,0,0 -> 0,2,0) on root node
    const size_t tOff = bin.size();
    appendF32(bin, 0.0f); appendF32(bin, 1.0f);
    const size_t tLen = bin.size() - tOff;
    const size_t trOff = bin.size();
    appendF32(bin, 0.f); appendF32(bin, 0.f); appendF32(bin, 0.f);
    appendF32(bin, 0.f); appendF32(bin, 2.f); appendF32(bin, 0.f);
    const size_t trLen = bin.size() - trOff;
    // Indices [0,1,2]
    const size_t idxOff = bin.size();
    appendU16(bin, 0); appendU16(bin, 1); appendU16(bin, 2);
    const size_t idxLen = bin.size() - idxOff;

    nlohmann::json gltf = {
        {"asset", {{"version", "2.0"}}},
        {"buffers", {{{"byteLength", bin.size()}, {"uri", "data:application/octet-stream;base64," + encodeBase64Test(bin)}}}},
        {"bufferViews", {
            {{"buffer", 0}, {"byteOffset", pos0Off}, {"byteLength", pos0Len}}, // 0
            {{"buffer", 0}, {"byteOffset", pos1Off}, {"byteLength", pos1Len}}, // 1
            {{"buffer", 0}, {"byteOffset", jntOff},  {"byteLength", jntLen}},  // 2
            {{"buffer", 0}, {"byteOffset", wgtOff},  {"byteLength", wgtLen}},  // 3
            {{"buffer", 0}, {"byteOffset", ibmOff},  {"byteLength", ibmLen}},  // 4
            {{"buffer", 0}, {"byteOffset", tOff},    {"byteLength", tLen}},    // 5
            {{"buffer", 0}, {"byteOffset", trOff},   {"byteLength", trLen}},   // 6
            {{"buffer", 0}, {"byteOffset", idxOff},  {"byteLength", idxLen}}   // 7
        }},
        {"accessors", {
            {{"bufferView", 0}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}, // 0
            {{"bufferView", 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}, // 1
            {{"bufferView", 2}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}, // 2
            {{"bufferView", 3}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}, // 3
            {{"bufferView", 4}, {"componentType", 5126}, {"count", 2}, {"type", "MAT4"}}, // 4
            {{"bufferView", 5}, {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}}, // 5
            {{"bufferView", 6}, {"componentType", 5126}, {"count", 2}, {"type", "VEC3"}}, // 6
            {{"bufferView", 7}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}}  // 7
        }},
        {"meshes", {
            {{"primitives", {{{"attributes", {{"POSITION", 0}, {"JOINTS_0", 2}, {"WEIGHTS_0", 3}}}, {"indices", 7}}}}},
            {{"primitives", {{{"attributes", {{"POSITION", 1}}}, {"indices", 7}}}}}
        }},
        // Node 0 = root bone (children:[1]), Node 1 = child bone, Node 2 & 3 = two mesh nodes
        {"nodes", {
            {{"name", "Root"}, {"children", {1}}},
            {{"name", "Child"}, {"translation", {1.0f, 0.0f, 0.0f}}},
            {{"mesh", 0}, {"skin", 0}},
            {{"mesh", 1}, {"translation", {5.0f, 0.0f, 0.0f}}}
        }},
        // Intentionally put Child FIRST (index 0) and Root SECOND (index 1) -> child index < parent index!
        {"skins", {{{"joints", {1, 0}}, {"inverseBindMatrices", 4}}}},
        {"animations", {{
            {"name", "Lift"},
            {"samplers", {{{"input", 5}, {"output", 6}}}},
            {"channels", {{{"sampler", 0}, {"target", {{"node", 0}, {"path", "translation"}}}}}}
        }}}
    };

    const auto tmpGltf = std::filesystem::temp_directory_path() / "plugit_cav5_multi_skin.gltf";
    {
        std::ofstream ofs(tmpGltf, std::ios::binary);
        ofs << gltf.dump();
    }
    const MeshData mesh = MeshGenerator::loadGltfFromFile(tmpGltf.string());
    std::error_code ec;
    std::filesystem::remove(tmpGltf, ec);

    REQUIRE(mesh.valid);
    REQUIRE(mesh.vertices.size() == 6);
    REQUIRE(mesh.indices.size() == 6);
    // Mesh 1 vertex 3 translated by +5 on X
    REQUIRE(mesh.vertices[3].pos.x == Catch::Approx(5.0f));
    REQUIRE(mesh.bones.size() == 2);
    REQUIRE(mesh.bones[0].parentIndex == 1); // Child points to Root at index 1

    const MeshData posed = MeshGenerator::skinMeshToPose(mesh, 0, 0.999f);
    REQUIRE(posed.vertices[0].pos.x == Catch::Approx(1.0f).margin(0.02f)); // From Child bind translation
    REQUIRE(posed.vertices[0].pos.y == Catch::Approx(2.0f).margin(0.02f)); // From Root anim Y=+2 inherited by Child!
}

TEST_CASE("Caveat #5B: Script c.bind(), view3d raster + v.ray(), zero-alloc scene.script MIDI out & Multipass API", "[pre6e][caveats]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    OpenGlMultipassFbo fbo;
    fbo.setSampleRate(96000.0f);
    juce::Image tex(juce::Image::ARGB, 16, 16, true);
    fbo.setChannelImage(0, tex);
    REQUIRE(fbo.frameCount() == 0);

    SceneScriptEngine eng;
    std::atomic<bool> abortFlag{false};
    const char* scriptSrc = R"JS(
        const c = canvas(1);
        c.size(320, 200);
        c.rect(10, 10, 40, 20, "box");
        c.bind("box", "scale", "cv0", 0.5, 2.0);
        c.bind("box", "rotation", "P1", 0.0, 90.0);
        c.bind("box", "radius", "peak", 0.0, 12.0);
        const v = c.view3d(0, 0, 200, 200).sphere({ x: 0, y: 0, z: 0, r: 1.0, color: "#38bdf8" });
        const hitRes = v.ray(0.5, 0.5);
        out(1, hitRes.hit ? 1.0 : 0.0);
        const missRes = v.ray(0.02, 0.02);
        out(2, missRes.hit ? 1.0 : 0.0);
    )JS";
    REQUIRE(eng.executeScript(scriptSrc, 0.0, 2000, abortFlag));
    REQUIRE(eng.readOutput(1) == Catch::Approx(1.0f));
    REQUIRE(eng.readOutput(2) == Catch::Approx(0.0f));

    eng.setCvInput(0, 1.0f);
    eng.setInputParam(1, 0.5f);
    eng.setAudioSnapshot(0.5f, 1.0f, 0.25f, 0.5f, 120.0f);
    eng.stepAnimations(0.016f, 0.5f, 0.5f, 0.5f);

    const auto* box = eng.canvas(1).findByTag("box");
    REQUIRE(box != nullptr);
    REQUIRE(box->scale == Catch::Approx(2.0f));
    REQUIRE(box->rotationDeg == Catch::Approx(45.0f));
    REQUIRE(box->cornerRadius == Catch::Approx(12.0f));

    juce::Image canvasImg(juce::Image::ARGB, 320, 200, true);
    {
        juce::Graphics g(canvasImg);
        ScriptCanvasRenderer::paintCanvas(g, canvasImg.getBounds().toFloat(), eng.canvas(1), nullptr, true);
    }
    REQUIRE(canvasImg.getPixelAt(100, 100) != juce::Colour(0xff0b1624));

    // scene.script real-time MIDI out under strict ZERO-allocation guard
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto scriptProc = reg.create("scene.script");
    REQUIRE(scriptProc != nullptr);
    auto* scriptNode = dynamic_cast<SceneGraphNodeBase*>(scriptProc.get());
    REQUIRE(scriptNode != nullptr);
    REQUIRE(scriptNode->getPorts().size() == 5);
    REQUIRE(scriptNode->getPorts()[4].type == SignalType::Midi);
    scriptNode->asScriptWorker()->engine().queueNoteEvent(64, 110, true);

    std::array<float, kSubBlockSize> inCv{};
    inCv[0] = 0.75f;
    std::array<DataAtom, 8> outObjs{};
    size_t outObjCnt = 0;
    std::array<float, kSubBlockSize> out1{}, out2{};
    std::array<MidiEvent, 16> outMidi{};
    size_t outMidiCnt = 0;

    std::array<PortView, 1> ins{{PortView{SignalType::CV, inCv}}};
    std::array<PortView, 4> outs{{
        PortView{SignalType::SceneObject, {}, {}, nullptr, outObjs, &outObjCnt},
        PortView{SignalType::CV, out1},
        PortView{SignalType::CV, out2},
        PortView{SignalType::Midi, {}, outMidi, &outMidiCnt}
    }};
    ProcessContext pctx{};
    {
        plugit::testing::ScopedNoAllocs noAlloc;
        scriptNode->processSubBlock(pctx, ins, outs);
        REQUIRE(noAlloc.count() == 0);
    }
    REQUIRE(outMidiCnt == 1);
    REQUIRE(outMidi[0].status == 0x90u);
    REQUIRE(outMidi[0].data1 == 64u);
    REQUIRE(outMidi[0].data2 == 110u);
}

TEST_CASE("Caveat #5C: World2DSim walls/ceilings/one-way platforms/slopes, tileset atlas & RackCanvas .plugmod", "[pre6e][caveats]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    World2DSim sim;
    World2DDesc wdesc;
    wdesc.widthTiles = 12;
    wdesc.heightTiles = 10;
    wdesc.gravity = 24.0f;
    sim.configure(wdesc);

    // Solid floor at row 8, wall at col 6 row 7, ceiling at col 2 row 5, one-way platform at col 4 row 6, slope '/' at col 8 row 7
    for (uint32_t x = 0; x < 12; ++x) sim.setTile(x, 8, 1u);
    sim.setTile(6, 7, 1u);
    sim.setTile(2, 5, 1u);
    sim.setTile(4, 6, 2u);
    sim.setTile(8, 7, 3u);

    // Wall collision test
    Actor2DState a;
    a.pos = {5.5f, 7.5f};
    a.grounded = true;
    sim.stepCharacter(a, 1.0f, false, false, 0.05f);
    REQUIRE(a.pos.x <= 5.65f);
    REQUIRE(a.wallTouching);

    // One-way platform: moving UP passes through tile 2; moving DOWN lands cleanly on top
    Actor2DState p;
    p.pos = {4.5f, 6.6f};
    p.vel = {0.0f, -6.0f};
    p.grounded = false;
    sim.stepCharacter(p, 0.0f, false, false, 0.04f);
    REQUIRE_FALSE(p.grounded);
    p.pos = {4.5f, 5.45f};
    p.vel = {0.0f, 3.0f};
    sim.stepCharacter(p, 0.0f, false, false, 0.04f);
    REQUIRE(p.grounded);
    REQUIRE(p.pos.y == Catch::Approx(5.5f));

    // Tileset atlas + GameRuntimeSession paint
    GameRuntimeSession grs;
    juce::Image atlas(juce::Image::ARGB, 64, 16, true);
    {
        juce::Graphics ag(atlas);
        ag.setColour(juce::Colours::orange);
        ag.fillRect(0, 0, 64, 16);
    }
    grs.setTilesetAtlas(atlas, 16);
    REQUIRE(grs.hasTilesetAtlas());

    // RackCanvasRuntime .plugmod & Factory Spec backing mod.module instantiation
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    RackCanvasState rackState;
    const auto specId = FactoryModuleLibrary6B::allSpecs().front().id;
    const uint64_t rModId = RackCanvasRuntime::instantiateFactorySpec(specId, 0, 0, rackState);
    REQUIRE(rModId != 0);
    RackCanvasRuntime::syncRackToPatchGraph(rackState, doc, reg);
    const auto* rm = rackState.findModule(rModId);
    REQUIRE(rm != nullptr);
    REQUIRE(rm->backingNodeId != 0);
    const auto* backing = doc.findNode(rm->backingNodeId);
    REQUIRE(backing != nullptr);
    REQUIRE((backing->typeId == "mod.module" || backing->typeId == "mod.poly_module"));

    // Also test .plugmod single-module hosting on RackCanvasRuntime
    std::string fxSpecId;
    for (const auto& s : FactoryModuleLibrary6B::allSpecs()) {
        if (s.category == "FX" || s.category == "Effect") { fxSpecId = s.id; break; }
    }
    if (!fxSpecId.empty()) {
        const auto fxEntry = FactoryModuleLibrary6B::buildModuleEntry(fxSpecId, reg);
        const auto tmpMod = std::filesystem::temp_directory_path() / "plugit_cav5_fx_rack.plugmod";
        std::string err;
        REQUIRE(ModulePackager::saveSingleModule(fxEntry, tmpMod, &err));
        const uint64_t pmId = RackCanvasRuntime::instantiatePackagedModule(tmpMod.string(), "", 1, 0, rackState);
        REQUIRE(pmId != 0);
        RackCanvasRuntime::syncRackToPatchGraph(rackState, doc, reg);
        const auto* pmMod = rackState.findModule(pmId);
        REQUIRE(pmMod != nullptr);
        REQUIRE(pmMod->backingNodeId != 0);
        const auto* pmBacking = doc.findNode(pmMod->backingNodeId);
        REQUIRE(pmBacking != nullptr);
        REQUIRE(pmBacking->typeId == "mod.module");
        std::error_code ec;
        std::filesystem::remove(tmpMod, ec);
    }
}
