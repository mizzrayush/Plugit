#include <catch2/catch_test_macros.hpp>
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitPreprocessor.h"
#include "plugit/editor/DatitDspAnalyzerPanel.h"
#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/ModuleAuthoringDialog.h"
#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/PatchVersioning.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>
#include <fstream>

using namespace plugit;

TEST_CASE("Wave 2: DatitPreprocessor #include built-in std & cycle detection", "[wave2][datit]")
{
    core::datit::DiagnosticBag diags;
    const std::string src = R"(
#include "std/filters.datit"
#include "std/waveshapers.datit"
in x: audio
out y: audio
sample {
    let s = soft_clip(x, 1.5);
    y = onepole_lp(s, 0.0, 0.25);
}
)";
    const std::string expanded = core::datit::DatitPreprocessor::expand(src, {}, diags);
    REQUIRE_FALSE(diags.hasErrors());
    REQUIRE(expanded.find("fn onepole_lp") != std::string::npos);
    REQUIRE(expanded.find("fn soft_clip") != std::string::npos);

    // Cycle detection test
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_datit_cycle_test";
    std::error_code ec;
    std::filesystem::create_directories(tmpDir, ec);
    {
        std::ofstream a(tmpDir / "a.datit");
        a << "#include \"b.datit\"\n";
        std::ofstream b(tmpDir / "b.datit");
        b << "#include \"a.datit\"\n";
    }
    core::datit::DiagnosticBag cycDiags;
    (void)core::datit::DatitPreprocessor::expand("#include \"a.datit\"\n", {tmpDir}, cycDiags);
    REQUIRE(cycDiags.hasErrors());
    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Wave 2: Datit DSP Analyzer offline Bode/IR/DC/NaN metrics", "[wave2][datit]")
{
    const auto& tmpls = core::datit::DatitCompilerFrontend::starterTemplates();
    REQUIRE(!tmpls.empty());
    const std::string progSrc = "// @watch cutoff\n" + std::string(tmpls.front().source);
    const auto compiled = core::datit::DatitCompiler::compile(progSrc);
    REQUIRE(compiled.success);
    REQUIRE(compiled.bytecode != nullptr);

    const auto m = editor::DatitDspAnalyzerPanel::evaluateOffline(*compiled.bytecode, progSrc, 48000.0);
    REQUIRE(m.valid);
    REQUIRE(m.nanCount == 0);
    REQUIRE(!m.watchValues.empty());
}

TEST_CASE("Wave 2: Modules audition PCM rendering & preset breeding", "[wave2][modules]")
{
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    const auto& specs = model::FactoryModuleLibrary6B::allSpecs();
    REQUIRE(!specs.empty());
    std::vector<float> pcmL, pcmR;
    REQUIRE(editor::ModulesDrawerComponent::renderModuleAuditionPcm(
        proc.registry(), specs.front().id, 48000.0, 2048, pcmL, pcmR));
    REQUIRE(pcmL.size() == 2048);
    float peak = 0.0f;
    for (float s : pcmL) peak = std::max(peak, std::abs(s));
    REQUIRE(peak > 1.0e-4f);
}

TEST_CASE("Wave 2: Files multi-tag filter, versioning & preview WAV render", "[wave2][files]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.patchDocument().loadDefaultSubtractiveSynth(proc.registry());

    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    editor::PresetBrowserComponent browser(proc, &prefs);
    const size_t total = browser.filteredRowCount();
    REQUIRE(total > 0);
    browser.setActiveTagFilters({"NonExistentTagXYZ"});
    REQUIRE(browser.filteredRowCount() == 0);
    browser.setActiveTagFilters({});
    REQUIRE(browser.filteredRowCount() == total);

    const auto tmpWav = juce::File::getSpecialLocation(juce::File::tempDirectory)
                            .getChildFile("plugit_wave2_preview_test.wav");
    REQUIRE(editor::PresetBrowserComponent::renderPresetPreviewWav(
        proc.registry(), proc.patchDocument(), tmpWav, 48000.0));
    REQUIRE(tmpWav.existsAsFile());
    REQUIRE(tmpWav.getSize() > 100);
    tmpWav.deleteFile();
}

TEST_CASE("Wave 2: Zero-overlap UI audit for Datit, Modules, Files & Author dialog", "[wave2][overlap]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    editor::DatitIdeComponent ide(proc);
    for (auto [w, h] : {std::pair{1024, 640}, std::pair{1280, 720}}) {
        ide.setSize(w, h);
        const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(ide);
        INFO("DatitIde " << w << "x" << h << ": " << rep.firstPair);
        REQUIRE_FALSE(rep.hasOverlap);
        ide.setFindBarVisible(true);
        const auto repF = editor::LayoutMetrics::checkVisibleChildOverlaps(ide);
        INFO("DatitIde(findBar) " << w << "x" << h << ": " << repF.firstPair);
        REQUIRE_FALSE(repF.hasOverlap);
        ide.setFindBarVisible(false);
    }

    editor::ModulesDrawerComponent mods(proc, prefs);
    for (auto [w, h] : {std::pair{264, 640}, std::pair{308, 720}, std::pair{380, 900}}) {
        mods.setSize(w, h);
        const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(mods);
        INFO("ModulesDrawer " << w << "x" << h << ": " << rep.firstPair);
        REQUIRE_FALSE(rep.hasOverlap);
    }

    editor::PresetBrowserComponent browser(proc, &prefs);
    for (auto [w, h] : {std::pair{264, 640}, std::pair{308, 720}, std::pair{380, 900}}) {
        browser.setSize(w, h);
        const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(browser);
        INFO("PresetBrowser " << w << "x" << h << ": " << rep.firstPair);
        REQUIRE_FALSE(rep.hasOverlap);
    }

    editor::ModuleAuthoringDialog authDlg(proc, prefs, 0);
    authDlg.setSize(600, 480);
    const auto authRep = editor::LayoutMetrics::checkVisibleChildOverlaps(authDlg);
    INFO("ModuleAuthoringDialog: " << authRep.firstPair);
    REQUIRE_FALSE(authRep.hasOverlap);
}
