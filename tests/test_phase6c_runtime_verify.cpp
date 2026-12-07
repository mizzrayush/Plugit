#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/ShortcutManager.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <filesystem>
#include <fstream>

using namespace plugit;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace plugit::model::detail {
bool decodeHeadlessPngRgba(const std::vector<uint8_t>& bytes, uint32_t& outW, uint32_t& outH, std::vector<uint8_t>& outRgba);
bool decodeHeadlessJpegRgba(const std::vector<uint8_t>& bytes, uint32_t& outW, uint32_t& outH, std::vector<uint8_t>& outRgba);
}

namespace {
struct RuntimeVerifyJuceGuard {
    RuntimeVerifyJuceGuard() { juce::initialiseJuce_GUI(); }
    ~RuntimeVerifyJuceGuard() { juce::shutdownJuce_GUI(); }
};
} // namespace

TEST_CASE("Phase 6C Runtime Rectify: Pure C++20 Headless JPEG + PNG decoding via ReferenceImageAnalyzer", "[phase6c][rectify][jpeg][style]")
{
    RuntimeVerifyJuceGuard guard;
    const auto dir = std::filesystem::temp_directory_path() / "plugit_ref_img_headless_verify";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir / "references", ec);

    auto writeImg = [](const std::filesystem::path& p, juce::Colour bg, juce::Colour accent, bool asJpeg) {
        juce::Image img(juce::Image::RGB, 64, 64, true);
        {
            juce::Graphics g(img);
            g.fillAll(bg);
            g.setColour(accent);
            g.fillEllipse(12.0f, 12.0f, 40.0f, 40.0f);
        }
        juce::File f(juce::String(p.string()));
        juce::FileOutputStream fos(f);
        if (asJpeg) {
            juce::JPEGImageFormat jpg;
            jpg.setQuality(0.92f);
            REQUIRE(jpg.writeImageToStream(img, fos));
        } else {
            juce::PNGImageFormat png;
            REQUIRE(png.writeImageToStream(img, fos));
        }
        fos.flush();
    };

    writeImg(dir / "references" / "01_panel.jpg", juce::Colour(0xff14120e), juce::Colour(0xfff59e0b), true);
    writeImg(dir / "references" / "02_knobs.png", juce::Colour(0xff0b1218), juce::Colour(0xff22d3ee), false);

    {
        std::ofstream md(dir / "style.md", std::ios::binary | std::ios::trunc);
        md << "background: #14120E\nplates: #241B14\nlight: #F59E0B\nknobs: brushed_cap #D97706\nmeters: needle_vu\nwood: walnut\nlook: hardware\n\nWarm analog chassis.\n";
    }

    const auto sortedImgs = ReferenceImageAnalyzer::findSortedReferenceImages(dir);
    REQUIRE(sortedImgs.size() == 2);
    {
        auto readRaw = [](const std::filesystem::path& p) {
            std::ifstream ifs(p, std::ios::binary);
            return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        };
        uint32_t jw = 0, jh = 0, pw = 0, ph = 0;
        std::vector<uint8_t> jr, pr;
        const auto jpgBytes = readRaw(dir / "references" / "01_panel.jpg");
        const bool jpgOk = plugit::model::detail::decodeHeadlessJpegRgba(jpgBytes, jw, jh, jr);
        const bool pngOk = plugit::model::detail::decodeHeadlessPngRgba(readRaw(dir / "references" / "02_knobs.png"), pw, ph, pr);
        std::string hdrMarkers;
        for (size_t i = 0; i + 1 < jpgBytes.size() && hdrMarkers.size() < 200; ++i) {
            if (jpgBytes[i] == 0xFFu && jpgBytes[i + 1] != 0x00u) {
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%02X ", jpgBytes[i + 1]);
                hdrMarkers += buf;
            }
        }
        INFO("jpgSize=" << jpgBytes.size() << " markers=[" << hdrMarkers << "] jpgOk=" << jpgOk << " (" << jw << "x" << jh << ") pngOk=" << pngOk << " (" << pw << "x" << ph << ")");
        REQUIRE(jpgOk);
        REQUIRE(pngOk);
    }

    // Load exclusively through pure C++20 StyleProfileParser -> ReferenceImageAnalyzer headless PNG/JPEG decoders!
    const auto prof = StyleProfileParser::loadFromStyleFolder(dir);
    INFO("imgsAnalyzed=" << prof.referenceAnalysis.imagesAnalyzed << " valid=" << prof.referenceAnalysis.valid);
    REQUIRE(prof.folderExists);
    REQUIRE(prof.referenceAnalysis.valid);
    REQUIRE(prof.referenceAnalysis.imagesAnalyzed == 2);
    REQUIRE_FALSE(prof.referenceAnalysis.dominantColorsArgb.empty());
    REQUIRE(prof.hasWoodCheeks);
    REQUIRE(prof.meterStyle == "needle_vu");
    REQUIRE(prof.knobStyle == "brushed_cap");

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 6C Runtime Rectify: HardwareSkinRenderer wood cheeks, brushed_cap knobs & needle VU render cleanly", "[phase6c][rectify][skin]")
{
    RuntimeVerifyJuceGuard guard;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    const auto style = StyleProfileParser::parseStyleMarkdown(
        "background: #17120E\nplates: #241B14\ntext: #F7E8D0\nlight: #F59E0B\nknobs: brushed_cap #D97706\nmeters: needle_vu\nwood: walnut\nlook: hardware\nfont: Space Grotesk\n\nuppercase labels\n");

    LabRecipe rec;
    rec.mode = LabMode::Instrument;
    rec.optionalStyle = &style;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto sum = LabGenerator::generate(proc.patchDocument(), nullptr, 0, rec, proc.registry(), false);
        REQUIRE(sum.success);
        REQUIRE(proc.patchDocument().scene().hasWoodCheeks);
        REQUIRE(proc.patchDocument().scene().meterStyle == "needle_vu");
        bool hasVuWidget = false;
        for (const auto& w : proc.patchDocument().scene().widgets) {
            if (w.label.find("VU") != std::string::npos || w.label.find("OUT") != std::string::npos)
                hasVuWidget = true;
        }
        REQUIRE(hasVuWidget);
    }
    proc.recompileGraph();

    ScenePerformComponent perf(proc);
    perf.setSize(480, 280);
    juce::Image canvas(juce::Image::ARGB, 480, 280, true);
    {
        juce::Graphics g(canvas);
        perf.paintEntireComponent(g, true);
    }
    // Verify wood cheek left edge pixels & dark panel interior pixels are actually rendered (not blank/zero alpha)
    REQUIRE(canvas.getPixelAt(4, 140).getAlpha() == 0xFF);
    REQUIRE(canvas.getPixelAt(240, 140).getAlpha() == 0xFF);
    REQUIRE(canvas.getPixelAt(4, 140) != canvas.getPixelAt(240, 140));

    proc.releaseResources();
}

TEST_CASE("Phase 6C Runtime Rectify: LabDrawer zero child overlap across 210..420px, BYOK schema unwrap & View shortcuts", "[phase6c][rectify][ui]")
{
    RuntimeVerifyJuceGuard guard;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    LabDrawerComponent lab(proc, prefs);

    for (LabMode m : {LabMode::Instrument, LabMode::FxChain}) {
        lab.setLabMode(m);
        for (int width : {210, 240, 256, 284, 420}) {
            lab.setSize(width, 640);
            INFO("Width=" << width << " Mode=" << (m == LabMode::Instrument ? "Instrument" : "FxChain"));
            REQUIRE_FALSE(lab.hasOverlappingVisibleChildren());
        }
    }

    // BYOK Gemini + fenced legacy top-level nodes unwrap
    prefs.assistByokProvider = "Gemini";
    prefs.assistByokModel = "gemini-2.5-flash";
    prefs.assistByokApiKey = "test-gem-key";
    REQUIRE(AssistByokClient::isConfigured(prefs));
    REQUIRE(AssistByokClient::resolveEndpoint(prefs).find("generateContent") != std::string::npos);

    nlohmann::json extracted;
    std::string exErr;
    const std::string fencedLegacy = "```json\n{\"schemaVersion\":1,\"nodes\":[{\"id\":1,\"typeId\":\"core.audio_out\"}],\"cables\":[]}\n```";
    REQUIRE(AssistByokClient::extractCandidatePatchJson(fencedLegacy, extracted, exErr));
    REQUIRE(extracted.contains("graph"));
    REQUIRE(extracted["graph"].contains("nodes"));

    // Shortcut registration check
    ShortcutManager sm;
    REQUIRE(sm.findSpec("view.lab") != nullptr);
    REQUIRE(sm.findSpec("view.assist") != nullptr);
    REQUIRE(sm.bindingFor("view.lab") == "ctrl + alt + L");
    REQUIRE(sm.bindingFor("view.assist") == "ctrl + alt + A");

    proc.releaseResources();
}
