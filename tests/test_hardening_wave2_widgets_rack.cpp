#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include "AllocGuard.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/RackCanvasModel.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include "plugit/runtime/WidgetImageCache.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <vector>

using namespace plugit;

namespace {
struct OptionalJuceGuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    OptionalJuceGuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

[[nodiscard]] bool imageHasVariance(const juce::Image& img)
{
    if (!img.isValid()) return false;
    const juce::Colour first = img.getPixelAt(0, 0);
    for (int y = 0; y < img.getHeight(); y += 2) {
        for (int x = 0; x < img.getWidth(); x += 2) {
            if (img.getPixelAt(x, y) != first)
                return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE("Wave 2: UiWidgetKnobNode supports [-20000, 20000], step, curve & zero allocs", "[wave2][nodes]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    auto knob = reg.create("ui.widget_knob");
    REQUIRE(knob != nullptr);
    knob->prepare(48000.0, core::kSubBlockSize);

    // value=0.5, min=-20000, max=20000, default=0, step=100, curve=0 (linear)
    knob->setParameter(0, 0.503f);
    knob->setParameter(1, -20000.0f);
    knob->setParameter(2, 20000.0f);
    knob->setParameter(3, 0.0f);
    knob->setParameter(4, 100.0f);
    knob->setParameter(5, 0.0f);
    knob->reset();

    std::array<float, core::kSubBlockSize> inCv{}, outCv{};
    std::array<core::DataAtom, 4> inData{};
    size_t inDataCount = 0;
    std::array<core::PortView, 3> inputs = {{
        {core::SignalType::CV, inCv, {}, nullptr, {}, &inDataCount},
        {core::SignalType::Data, {}, {}, nullptr, inData, &inDataCount},
        {core::SignalType::Data, {}, {}, nullptr, inData, &inDataCount}
    }};
    std::array<core::PortView, 1> outputs = {{
        {core::SignalType::CV, outCv, {}, nullptr, {}, nullptr}
    }};
    core::ProcessContext ctx{48000.0, core::kSubBlockSize, 0};

    {
        plugit::testing::ScopedNoAllocs noAllocs;
        for (int i = 0; i < 64; ++i)
            knob->processSubBlock(ctx, inputs, outputs);
    }
    // 0.503 across [-20000, 20000] = +120, stepped by 100 -> 100
    REQUIRE(outCv.back() == Catch::Approx(100.0f).margin(0.5f));

    // Curve >0 (expP = 2^-1.5 = 0.3535) bends 0.5 upward (~782.65); curve <0 bends downward (~140.8)
    knob->setParameter(0, 0.5f);
    knob->setParameter(1, 0.0f);
    knob->setParameter(2, 1000.0f);
    knob->setParameter(4, 0.0f);
    knob->setParameter(5, 0.75f);
    knob->reset();
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        knob->processSubBlock(ctx, inputs, outputs);
    }
    REQUIRE(outCv.back() > 600.0f);
    REQUIRE(outCv.back() < 950.0f);

    knob->setParameter(5, -0.75f);
    knob->reset();
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        knob->processSubBlock(ctx, inputs, outputs);
    }
    REQUIRE(outCv.back() > 10.0f);
    REQUIRE(outCv.back() < 400.0f);
}

TEST_CASE("Wave 2: UiJackInNode & UiJackOutNode route all 4 signals with zero allocs", "[wave2][nodes]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    auto jIn = reg.create("ui.jack_in");
    auto jOut = reg.create("ui.jack_out");
    REQUIRE(jIn != nullptr);
    REQUIRE(jOut != nullptr);
    jIn->prepare(48000.0, core::kSubBlockSize);
    jOut->prepare(48000.0, core::kSubBlockSize);
    jIn->setParameter(2, 1.0f); // connectedState = 1
    jOut->setParameter(0, 1.0f);

    std::array<float, core::kSubBlockSize> cableCv{}, normalCv{}, cableAud{};
    std::array<float, core::kSubBlockSize> outCv{}, outAud{};
    std::array<float, core::kSubBlockSize> jOutCv{}, jOutAud{};
    cableCv.fill(0.42f);
    cableAud.fill(-0.25f);

    std::array<core::MidiEvent, 8> inMidi{}, midMidi{}, outMidi{};
    size_t inMidiN = 1, midMidiN = 0, outMidiN = 0;
    inMidi[0] = core::MidiEvent{0x90u, 60u, 100u, 4u};

    std::array<core::DataAtom, 8> inData{}, connData{}, midData{}, outConnData{}, outData{};
    size_t inDataN = 1, connDataN = 0, midDataN = 0, outConnN = 0, outDataN = 0;
    inData[0] = core::DataAtom{core::DataAtom::Kind::Float, 123.5, 2};

    std::array<core::PortView, 5> inPorts = {{
        {core::SignalType::CV, cableCv, {}, nullptr, {}, nullptr},
        {core::SignalType::CV, normalCv, {}, nullptr, {}, nullptr},
        {core::SignalType::Audio, cableAud, {}, nullptr, {}, nullptr},
        {core::SignalType::Midi, {}, inMidi, &inMidiN, {}, nullptr},
        {core::SignalType::Data, {}, {}, nullptr, inData, &inDataN}
    }};
    std::array<core::PortView, 5> jInOutPorts = {{
        {core::SignalType::CV, outCv, {}, nullptr, {}, nullptr},
        {core::SignalType::Data, {}, {}, nullptr, connData, &connDataN},
        {core::SignalType::Audio, outAud, {}, nullptr, {}, nullptr},
        {core::SignalType::Midi, {}, midMidi, &midMidiN, {}, nullptr},
        {core::SignalType::Data, {}, {}, nullptr, midData, &midDataN}
    }};
    std::array<core::PortView, 4> jOutInPorts = {{
        {core::SignalType::CV, outCv, {}, nullptr, {}, nullptr},
        {core::SignalType::Audio, outAud, {}, nullptr, {}, nullptr},
        {core::SignalType::Midi, {}, midMidi, &midMidiN, {}, nullptr},
        {core::SignalType::Data, {}, {}, nullptr, midData, &midDataN}
    }};
    std::array<core::PortView, 5> finalOutPorts = {{
        {core::SignalType::CV, jOutCv, {}, nullptr, {}, nullptr},
        {core::SignalType::Data, {}, {}, nullptr, outConnData, &outConnN},
        {core::SignalType::Audio, jOutAud, {}, nullptr, {}, nullptr},
        {core::SignalType::Midi, {}, outMidi, &outMidiN, {}, nullptr},
        {core::SignalType::Data, {}, {}, nullptr, outData, &outDataN}
    }};

    core::ProcessContext ctx{48000.0, core::kSubBlockSize, 0};
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        jIn->processSubBlock(ctx, inPorts, jInOutPorts);
        jOut->processSubBlock(ctx, jOutInPorts, finalOutPorts);
    }
    REQUIRE(jOutCv[0] == Catch::Approx(0.42f));
    REQUIRE(jOutAud[0] == Catch::Approx(-0.25f));
    REQUIRE(outMidiN == 1);
    REQUIRE(outMidi[0].data1 == 60u);
    REQUIRE(outDataN == 1);
    REQUIRE(outData[0].numericValue == Catch::Approx(123.5));
}

TEST_CASE("Wave 2: CapturedMidiRing records NoteOn/NoteOff in processBlock with zero allocs", "[wave2][runtime]")
{
    OptionalJuceGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 64, 0.9f), 10);
    midi.addEvent(juce::MidiMessage::noteOff(1, 64, 0.0f), 120);

    {
        plugit::testing::ScopedNoAllocs noAllocs;
        proc.processBlock(buf, midi);
    }

    REQUIRE(proc.capturedMidiCount() >= 2);
    const auto evs = proc.snapshotCapturedMidi();
    REQUIRE(evs.size() >= 2);
    REQUIRE(evs[evs.size() - 2].data1 == 64);
    REQUIRE((evs[evs.size() - 2].status & 0xf0u) == 0x90u);
    REQUIRE((evs[evs.size() - 1].status & 0xf0u) == 0x80u);
}

TEST_CASE("Wave 2: RackCanvasRuntime catalog, overlap resolution, Undo/Redo, graph sync & JSON round-trip", "[wave2][rack]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    const auto& cat = runtime::RackCanvasRuntime::moduleCatalog();
    REQUIRE(cat.size() >= 18);

    model::PatchDocument doc;
    model::SceneWidgetModel rackW;
    rackW.kind = model::SceneWidgetKind::RackCanvas;
    rackW.label = "Eurorack";
    rackW.x = 20.0f; rackW.y = 60.0f; rackW.w = 640.0f; rackW.h = 340.0f;
    rackW.binding.prefix = "+";
    rackW.binding.suffix = " Hz";
    rackW.imagePath = "assets/panel_bg.png";
    rackW.filmstripFrames = 64;
    rackW.shapeType = 2;
    rackW.polygonSides = 6;
    rackW.parentWidgetId = 999;

    model::RackCanvasUndoStack undo;
    auto& st = rackW.rackState;
    undo.push(st);
    const uint64_t m1 = runtime::RackCanvasRuntime::instantiateModule("osc.basic", 0, 0, st);
    const uint64_t m2 = runtime::RackCanvasRuntime::instantiateModule("flt.svf", 0, 2, st); // deliberate overlap at colHp=2
    const uint64_t m3 = runtime::RackCanvasRuntime::instantiateModule("core.audio_out", 0, 28, st);
    REQUIRE(m1 != 0);
    REQUIRE(m2 != 0);
    REQUIRE(m3 != 0);

    const auto* mod1 = st.findModule(m1);
    const auto* mod2 = st.findModule(m2);
    REQUIRE(mod1 != nullptr);
    REQUIRE(mod2 != nullptr);
    const bool overlaps = (mod1->colHp < mod2->colHp + mod2->widthHp)
                       && (mod1->colHp + mod1->widthHp > mod2->colHp);
    REQUIRE_FALSE(overlaps);

    // Cable add + Undo/Redo
    undo.push(st);
    model::RackCableModel rc;
    rc.id = st.nextCableId++;
    rc.srcModuleId = m1;
    rc.srcJackId = mod1->jacks.back().id;
    rc.dstModuleId = m2;
    rc.dstJackId = mod2->jacks.front().id;
    rc.signalType = 0;
    st.cables.push_back(rc);
    REQUIRE(st.cables.size() == 1);
    REQUIRE(undo.canUndo());
    REQUIRE(undo.undo(st));
    REQUIRE(st.cables.empty());
    REQUIRE(undo.canRedo());
    REQUIRE(undo.redo(st));
    REQUIRE(st.cables.size() == 1);

    runtime::RackCanvasRuntime::syncRackToPatchGraph(st, doc, reg);
    REQUIRE(doc.nodes().size() >= 3);
    REQUIRE(doc.cables().size() >= 1);

    doc.addSceneWidget(rackW, false);
    const auto j = doc.toJson();

    model::PatchDocument loaded;
    REQUIRE(loaded.fromJson(j, reg));
    REQUIRE(loaded.scene().widgets.size() == 1);
    const auto& lw = loaded.scene().widgets.front();
    REQUIRE(lw.binding.prefix == "+");
    REQUIRE(lw.binding.suffix == " Hz");
    REQUIRE(lw.imagePath == "assets/panel_bg.png");
    REQUIRE(lw.filmstripFrames == 64);
    REQUIRE(lw.shapeType == 2);
    REQUIRE(lw.polygonSides == 6);
    REQUIRE(lw.parentWidgetId == 999);
    REQUIRE(lw.rackState.modules.size() == 3);
    REQUIRE(lw.rackState.cables.size() == 1);
}

TEST_CASE("Wave 2: Offscreen painting of Image, FilmStrip, Shapes, RackCanvas & Alignment modes", "[wave2][ui]")
{
    OptionalJuceGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    // Create tiny real PNG temp file for Image & FilmStrip widgets
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_wave2_test";
    std::filesystem::create_directories(tmpDir);
    const auto imgFile = juce::File((tmpDir / "strip.png").string());
    imgFile.deleteFile();
    runtime::WidgetImageCache::instance().clear();
    {
        juce::Image src(juce::Image::ARGB, 16, 64, true);
        {
            juce::Graphics g(src);
            const juce::Colour frameCols[4] = {
                juce::Colours::cyan, juce::Colours::orange, juce::Colours::lime, juce::Colours::magenta
            };
            for (int f = 0; f < 4; ++f) {
                g.setColour(frameCols[f]);
                g.fillEllipse(1.0f, static_cast<float>(f * 16 + 1), 14.0f, 14.0f);
            }
        }
        juce::FileOutputStream fos(imgFile);
        juce::PNGImageFormat png;
        png.writeImageToStream(src, fos);
    }

    auto& doc = proc.patchDocument();
    doc.clear(false);
    runtime::ScenePaintContext ctx{proc, doc, false, 0, -1, nullptr, 0.25f, false, nullptr};

    const std::vector<model::SceneWidgetKind> kinds = {
        model::SceneWidgetKind::Image,
        model::SceneWidgetKind::FilmStrip,
        model::SceneWidgetKind::FileDrop,
        model::SceneWidgetKind::SampleView,
        model::SceneWidgetKind::Sampler,
        model::SceneWidgetKind::EnvelopeView,
        model::SceneWidgetKind::PolygonShadow,
        model::SceneWidgetKind::PresetManager,
        model::SceneWidgetKind::MidiDragExporter,
        model::SceneWidgetKind::RackCanvas,
    };

    for (auto k : kinds) {
        model::SceneWidgetModel w;
        w.kind = k;
        w.label = "TestWidget";
        w.x = 10.0f; w.y = 10.0f; w.w = 180.0f; w.h = 110.0f;
        w.imagePath = imgFile.getFullPathName().toStdString();
        w.filmstripFrames = 4;
        if (k == model::SceneWidgetKind::RackCanvas)
            runtime::RackCanvasRuntime::instantiateModule("osc.basic", 0, 0, w.rackState);

        juce::Image target(juce::Image::ARGB, 220, 140, true);
        {
            juce::Graphics g(target);
            g.fillAll(juce::Colour(0xff0b0f16));
            runtime::paintSceneWidget(g, w, ctx);
        }
        REQUIRE(imageHasVariance(target));
    }

    for (int st = 0; st <= 5; ++st) {
        model::SceneWidgetModel w;
        w.kind = model::SceneWidgetKind::Shape;
        w.shapeType = st;
        w.polygonSides = 6;
        w.strokeWidth = 2.0f;
        w.x = 12.0f; w.y = 12.0f; w.w = 120.0f; w.h = 90.0f;
        juce::Image target(juce::Image::ARGB, 160, 120, true);
        {
            juce::Graphics g(target);
            g.fillAll(juce::Colour(0xff0b0f16));
            runtime::paintSceneWidget(g, w, ctx);
        }
        REQUIRE(imageHasVariance(target));
    }

    // Alignment modes: CenterX, CenterY, DistributeHTop, DistributeVLeft
    model::SceneWidgetModel a, b, c;
    a.kind = model::SceneWidgetKind::RotaryKnob; a.x = 20.0f;  a.y = 40.0f;  a.w = 40.0f; a.h = 40.0f;
    b.kind = model::SceneWidgetKind::RotaryKnob; b.x = 120.0f; b.y = 90.0f;  b.w = 60.0f; b.h = 60.0f;
    c.kind = model::SceneWidgetKind::RotaryKnob; c.x = 220.0f; c.y = 140.0f; c.w = 40.0f; c.h = 40.0f;
    const uint64_t ida = doc.addSceneWidget(a, false);
    const uint64_t idb = doc.addSceneWidget(b, false);
    const uint64_t idc = doc.addSceneWidget(c, false);
    const std::array<uint64_t, 3> ids{ida, idb, idc};

    doc.alignSelectedSceneWidgets(ids, model::PatchDocument::AlignMode::DistributeHTop, false);
    REQUIRE(doc.scene().findWidget(idb)->y == Catch::Approx(40.0f));
    REQUIRE(doc.scene().findWidget(idc)->y == Catch::Approx(40.0f));

    doc.alignSelectedSceneWidgets(ids, model::PatchDocument::AlignMode::CenterX, false);
    const float cxA = doc.scene().findWidget(ida)->x + doc.scene().findWidget(ida)->w * 0.5f;
    const float cxB = doc.scene().findWidget(idb)->x + doc.scene().findWidget(idb)->w * 0.5f;
    REQUIRE(cxA == Catch::Approx(cxB).margin(0.5f));

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}
