#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "AllocGuard.h"
#include "plugit/editor/CanvasGeometry.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/NodeHelpCatalog.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/StudioTheme.h"
#include "plugit/model/PatchBundle.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cmath>
#include <filesystem>
#include <fstream>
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
} // namespace

TEST_CASE("Wave 1: Lock-free preview audio FIFO, master gain & 1..8ch buses preserve zero audio-thread allocs", "[wave1][runtime]")
{
    OptionalJuceGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().clear(false);
        proc.patchDocument().addNode(proc.registry(), "core.audio_out", 200.0f, 100.0f, false);
    }

    // Check 1..8 channel bus support
    {
        juce::AudioProcessor::BusesLayout mono;
        mono.inputBuses.add(juce::AudioChannelSet::mono());
        mono.outputBuses.add(juce::AudioChannelSet::mono());
        REQUIRE(proc.isBusesLayoutSupported(mono));

        juce::AudioProcessor::BusesLayout surround71;
        surround71.inputBuses.add(juce::AudioChannelSet::stereo());
        surround71.outputBuses.add(juce::AudioChannelSet::create7point1());
        REQUIRE(proc.isBusesLayoutSupported(surround71));

        juce::AudioProcessor::BusesLayout discrete8;
        discrete8.inputBuses.add(juce::AudioChannelSet::discreteChannels(8));
        discrete8.outputBuses.add(juce::AudioChannelSet::discreteChannels(8));
        REQUIRE(proc.isBusesLayoutSupported(discrete8));

        juce::AudioProcessor::BusesLayout discrete16;
        discrete16.inputBuses.add(juce::AudioChannelSet::discreteChannels(16));
        discrete16.outputBuses.add(juce::AudioChannelSet::discreteChannels(16));
        REQUIRE(proc.isBusesLayoutSupported(discrete16));

        juce::AudioProcessor::BusesLayout tooMany;
        tooMany.inputBuses.add(juce::AudioChannelSet::stereo());
        tooMany.outputBuses.add(juce::AudioChannelSet::discreteChannels(17));
        REQUIRE_FALSE(proc.isBusesLayoutSupported(tooMany));
    }

    proc.prepareToPlay(48000.0, 256);

    // Push preview samples & verify lock-free zero-alloc mixing at gain 0.5
    std::vector<float> testL(256, 0.4f);
    std::vector<float> testR(256, -0.2f);
    proc.setPreviewGain(0.5f);
    REQUIRE(proc.pushPreviewAudio(testL.data(), testR.data(), 256) == 256);

    juce::AudioBuffer<float> buf(8, 256);
    juce::MidiBuffer midi;
    {
        testing::ScopedNoAllocs guard;
        buf.clear();
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(std::abs(buf.getSample(0, 128) - 0.2f) < 1.0e-5f);
    REQUIRE(std::abs(buf.getSample(1, 128) + 0.1f) < 1.0e-5f);
    REQUIRE(buf.getMagnitude(2, 0, 256) == 0.0f);
    REQUIRE(buf.getMagnitude(7, 0, 256) == 0.0f);

    // Flush preview audio cleanly & verify zero-alloc silence on next block
    REQUIRE(proc.pushPreviewAudio(testL.data(), testR.data(), 128) == 128);
    proc.clearPreviewAudio();
    {
        testing::ScopedNoAllocs guard;
        buf.clear();
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(buf.getMagnitude(0, 0, 256) == 0.0f);

    // Verify Master Volume scaling against synth patch output
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("init_poly_sub", proc.registry()));
    }
    proc.prepareToPlay(48000.0, 256);
    proc.setMasterVolume(1.0f);
    proc.pushEditorMidi(0x90u, 60, 120);
    buf.setSize(2, 256);
    buf.clear();
    proc.processBlock(buf, midi);
    const float fullMag = buf.getMagnitude(0, 0, 256);
    REQUIRE(fullMag > 0.01f);

    proc.setMasterVolume(0.0f);
    {
        testing::ScopedNoAllocs guard;
        buf.clear();
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(buf.getMagnitude(0, 0, 256) == 0.0f);

    proc.releaseResources();
}

TEST_CASE("Wave 1: Portable .plugitbundle collects and extracts real asset files", "[wave1][bundle]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    const auto rootDir = std::filesystem::temp_directory_path() / "plugit_wave1_bundle_test";
    std::error_code ec;
    std::filesystem::remove_all(rootDir, ec);
    std::filesystem::create_directories(rootDir, ec);

    const auto wavFile = rootDir / "sample_loop.wav";
    const auto texFile = rootDir / "panel_bg.png";
    const std::string wavBytes = "RIFF\x24\x00\x00\x00WAVEfmt TESTDATA1234";
    const std::string texBytes = "\x89PNG\r\n\x1a\nTEXTURE_PAYLOAD_ABC";
    {
        std::ofstream os(wavFile, std::ios::binary);
        os.write(wavBytes.data(), static_cast<std::streamsize>(wavBytes.size()));
    }
    {
        std::ofstream os(texFile, std::ios::binary);
        os.write(texBytes.data(), static_cast<std::streamsize>(texBytes.size()));
    }

    model::PatchDocument srcDoc;
    srcDoc.setName("Bundle Carrier");
    const uint64_t oscId = srcDoc.addNode(reg, "osc.wavetable_user", 100.0f, 100.0f, false);
    REQUIRE(oscId != 0);
    auto* oscNode = srcDoc.findNode(oscId);
    REQUIRE(oscNode != nullptr);
    oscNode->state["assetPath"] = wavFile.string();
    srcDoc.scene().backgroundImagePath = texFile.string();

    const auto bundlePath = rootDir / "portable.plugitbundle";
    const auto expRes = model::PatchBundle::exportBundle(srcDoc, bundlePath);
    REQUIRE(expRes.ok);
    REQUIRE(expRes.assetsBundled == 2);
    REQUIRE(expRes.missingAssets == 0);
    REQUIRE(expRes.totalAssetBytes == wavBytes.size() + texBytes.size());

    // Delete originals to prove bundle is truly self-contained
    std::filesystem::remove(wavFile, ec);
    std::filesystem::remove(texFile, ec);
    REQUIRE_FALSE(std::filesystem::exists(wavFile));

    model::PatchDocument dstDoc;
    const auto extractDir = rootDir / "extracted_assets";
    const auto impRes = model::PatchBundle::importBundle(bundlePath, extractDir, dstDoc, reg);
    REQUIRE(impRes.ok);
    REQUIRE(impRes.assetsExtracted == 2);

    const auto* importedOsc = dstDoc.findNode(oscId);
    REQUIRE(importedOsc != nullptr);
    const std::filesystem::path restoredWav(importedOsc->state.value("assetPath", std::string{}));
    const std::filesystem::path restoredTex(dstDoc.scene().backgroundImagePath);
    REQUIRE(std::filesystem::exists(restoredWav));
    REQUIRE(std::filesystem::exists(restoredTex));

    std::ifstream wifs(restoredWav, std::ios::binary);
    std::string restoredWavBytes((std::istreambuf_iterator<char>(wifs)), std::istreambuf_iterator<char>());
    REQUIRE(restoredWavBytes == wavBytes);

    std::filesystem::remove_all(rootDir, ec);
}

TEST_CASE("Wave 1: Live 22-token Theme, SkinPresets, .pluglook round-trip, Export prefs & Help catalog", "[wave1][theme][prefs]")
{
    OptionalJuceGuiGuard gui;

    const auto& skins = editor::StudioTheme::builtInSkins();
    REQUIRE(skins.size() >= 7);
    REQUIRE(skins[0].tokens[static_cast<size_t>(editor::ThemeToken::MainAccent)]
            != skins[2].tokens[static_cast<size_t>(editor::ThemeToken::MainAccent)]);

    // Live colourForSignal reacts immediately to WireAudio token
    editor::StudioTheme::instance().setToken(editor::ThemeToken::WireAudio, 0xff112233u);
    REQUIRE(editor::colourForSignal(core::SignalType::Audio).getARGB() == 0xff112233u);

    // .pluglook export/import round-trip
    editor::StudioTheme::instance().apply(skins[4].tokens, skins[4].textContrast);
    const auto lookJson = editor::StudioTheme::instance().toPluglookJson("Cyber Emerald Test");
    std::array<uint32_t, editor::StudioTheme::kTokenCount> parsedTokens{};
    float parsedContrast = 0.0f;
    REQUIRE(editor::StudioTheme::parsePluglookJson(lookJson, parsedTokens, parsedContrast));
    REQUIRE(parsedTokens == skins[4].tokens);
    REQUIRE(std::abs(parsedContrast - skins[4].textContrast) < 1.0e-4f);
    editor::StudioTheme::instance().resetToFactory();

    // Shared clipboard across canvas instances
    nlohmann::json clip = {{"nodes", nlohmann::json::array({{{"typeId", "osc.basic"}}})}};
    editor::NodeCanvasComponent::setSharedClipboard(clip);
    REQUIRE(editor::NodeCanvasComponent::getSharedClipboard().contains("nodes"));

    // Preferences + ExportDialog SDK/Deps overrides
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    editor::StudioPreferences prefs;
    prefs.showTooltips = false;
    prefs.showCableTooltips = false;
    prefs.startWithTemplate = "fx_delay_chorus";
    prefs.defaultSdkDir = "C:/CustomPlugitSdk";
    prefs.defaultDepsDir = "C:/CustomPlugitDeps";
    editor::ExportDialogComponent exportDlg(proc, &prefs);
    const auto req = exportDlg.buildRequest();
    REQUIRE(req.sdkRootDir == std::filesystem::path("C:/CustomPlugitSdk"));
    REQUIRE(req.depsCacheDir == std::filesystem::path("C:/CustomPlugitDeps"));

    // Authored playable help assets load from disk
    if (editor::NodeHelpCatalog::findHelpAssetsDir().getChildFile("mod.adsr.plugit").existsAsFile()) {
        model::PatchDocument helpDoc;
        const auto lesson = editor::NodeHelpCatalog::buildPlayableHelpPatch("mod.adsr", proc.registry(), helpDoc);
        REQUIRE(lesson.loadedFromDiskAsset);
        REQUIRE(helpDoc.nodes().size() >= 4);
    }
}
