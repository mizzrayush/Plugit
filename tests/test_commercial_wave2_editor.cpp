#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/AssistDiffDialogComponent.h"
#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/StyleEditorModalComponent.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::runtime;

TEST_CASE("Wave2 Editor: AssistByokClient scales maxTokens by effort, emits multi-turn history & resizes >1024px reference image", "[wave2][editor][byok]")
{
    PlugitAudioProcessor proc;
    StudioPreferences prefs;
    prefs.assistByokProvider = "OpenAI";
    prefs.assistByokModel = "gpt-4o";
    prefs.assistByokApiKey = "sk-test-placeholder";

    auto& doc = proc.patchDocument();
    AssistHistoryItem hi;
    hi.turnId = 1;
    hi.prompt = "Add warm tape chorus";
    hi.summary = "Added fx.chorus";
    doc.addAssistHistoryItem(hi);

    // Create oversized 2048x1536 test PNG inside temp style folder references/
    const auto tmpStyle = std::filesystem::temp_directory_path() / "plugit_wave2_style";
    const auto refsDir = tmpStyle / "references";
    std::error_code ec;
    std::filesystem::create_directories(refsDir, ec);
    const juce::File imgFile(refsDir.string() + "/big_ref.png");
    {
        juce::Image big(juce::Image::RGB, 2048, 1536, true);
        juce::FileOutputStream fos(imgFile);
        REQUIRE(fos.openedOk());
        juce::PNGImageFormat png;
        REQUIRE(png.writeImageToStream(big, fos));
    }

    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Crafted;
    opts.applyStyle = true;
    opts.activeStyle = StyleProfileParser::parseStyleMarkdown("background: #10141C\nfont: Space Grotesk\n", tmpStyle);
    opts.activeStyle.referenceAnalysis.sourceFiles.push_back(std::filesystem::path(imgFile.getFullPathName().toStdString()));

    const auto payload = AssistByokClient::buildStructuredRequestPayload(prefs, "Increase modulation depth", doc, opts);
    REQUIRE(payload.value("maxTokens", 0) == 8192);
    REQUIRE(payload.contains("history"));
    REQUIRE(payload["history"].size() == 1u);
    REQUIRE(payload.contains("referenceImages"));
    REQUIRE(payload["referenceImages"].size() == 1u);

    // Verify re-encoded base64 reference image was scaled down to <= 1024px!
    const std::string b64 = payload["referenceImages"][0].value("base64", "");
    juce::MemoryOutputStream decMos;
    REQUIRE(juce::Base64::convertFromBase64(decMos, juce::String(b64)));
    const juce::Image scaled = juce::ImageFileFormat::loadFrom(decMos.getData(), decMos.getDataSize());
    REQUIRE(scaled.isValid());
    REQUIRE(std::max(scaled.getWidth(), scaled.getHeight()) <= 1024);

    opts.effort = AssistEffortTier::Quick;
    const auto quickPayload = AssistByokClient::buildStructuredRequestPayload(prefs, "Tweak gain", doc, opts);
    REQUIRE(quickPayload.value("maxTokens", 0) == 2048);

    std::filesystem::remove_all(tmpStyle, ec);
}

TEST_CASE("Wave2 Editor: StyleEditorModalComponent exposes meters/wood/font & AssistDiffDialog auditions candidateDoc", "[wave2][editor][style]")
{
    PlugitAudioProcessor proc;
    proc.prepareToPlay(48000.0, 256);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.assistEngineMode = "Deterministic";
    prefs.assistByokProvider = "Offline";
    const auto tmpStyle = std::filesystem::temp_directory_path() / "plugit_wave2_style_modal";
    std::error_code ec;
    std::filesystem::remove_all(tmpStyle, ec);

    StyleEditorModalComponent modal(prefs, tmpStyle);
    auto prof = StyleProfileParser::parseStyleMarkdown(
        "background: #0B1218\nlight: #10B981\nmeters: needle_vu\nwood: walnut\nfont: Space Grotesk\nlook: hardware\n\nVintage metering.\n",
        tmpStyle);
    modal.loadFromProfile(prof);
    const std::string written = modal.buildStyleMarkdownText();
    REQUIRE(written.find("meters: needle_vu") != std::string::npos);
    REQUIRE(written.find("wood: walnut") != std::string::npos);
    REQUIRE(written.find("font: Space Grotesk") != std::string::npos);

    // Candidate audition compiles & pushes rendered preview frames into PreviewAudioFifo
    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Quick;
    AssistDiffDialogComponent diffDlg(proc, prefs, "Build a saw lead synth", opts);
    const int beforeFree = proc.previewAudioFreeSpace();
    diffDlg.auditionNote();
    REQUIRE(proc.previewAudioFreeSpace() < beforeFree);
    diffDlg.stopAudition();

    // DatitIdeComponent renders cleanly and keeps layout bounded with default OFF profiler
    DatitIdeComponent ide(proc);
    ide.setBounds(0, 0, 1024, 640);
    REQUIRE(ide.getWidth() == 1024);

    std::filesystem::remove_all(tmpStyle, ec);
}
