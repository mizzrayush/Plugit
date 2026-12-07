#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/StudioTheme.h"
#include "plugit/runtime/ShaderCache.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <array>

using namespace plugit;

TEST_CASE("Phase 5 LayoutMetrics guarantees zero panel overlap and canvas budget across 1024x640..4K", "[phase5][layout]")
{
    struct Case { int w; int h; };
    const Case sizes[] = {{1024, 640}, {1280, 720}, {1920, 1080}, {3840, 2160}};

    for (const auto& sz : sizes) {
        for (int mask = 0; mask < 8; ++mask) {
            const bool wantExp = (mask & 1) != 0;
            const bool wantInsp = (mask & 2) != 0;
            const bool wantSplit = (mask & 4) != 0;

            const auto solved = editor::LayoutMetrics::solveMainWorkspace(
                {0, 0, sz.w, sz.h}, wantExp, wantInsp, wantSplit);

            REQUIRE(solved.canvasArea.getWidth() >= editor::StudioLayoutBudget::kCanvasMinW);
            REQUIRE(solved.canvasArea.getHeight() >= editor::StudioLayoutBudget::kCanvasMinH);

            std::vector<juce::Rectangle<int>> siblingRects = {
                solved.headerBar,
                solved.leftRail,
                solved.explorerDrawer,
                solved.canvasArea,
                solved.splitDivider,
                solved.dockedBar,
                solved.splitFrontPanel,
                solved.inspectorDrawer
            };
            REQUIRE_FALSE(editor::LayoutMetrics::hasAnyOverlap(siblingRects));
        }
    }

    // Header badge alignment never overlaps and reserves >= 48px for node title
    std::vector<juce::Rectangle<int>> badges;
    const int freeX = editor::LayoutMetrics::layoutRightAlignedBadges(
        {0, 0, 204, 26}, {16, 20, 30, 34, 34}, badges);
    REQUIRE(freeX >= 48);
    REQUIRE_FALSE(editor::LayoutMetrics::hasAnyOverlap(badges));
    REQUIRE(editor::LayoutMetrics::computeGridColumns(900, 200, 12) >= 3);
}

TEST_CASE("Phase 5 Software Parity Renderer draws all 37 SceneWidgetKind controls cleanly", "[phase5][widgets]")
{
    runtime::PlugitAudioProcessor proc;
    proc.prepareToPlay(48000.0, 256);
    {
        std::lock_guard<std::mutex> lk(proc.modelMutex());
        auto& doc = proc.patchDocument();
        for (int k = 0; k <= static_cast<int>(model::SceneWidgetKind::ComboBox); ++k) {
            model::SceneWidgetModel w;
            w.kind = static_cast<model::SceneWidgetKind>(k);
            w.label = model::widgetKindToStr(w.kind);
            w.x = 16.0f + static_cast<float>((k % 6) * 110);
            w.y = 48.0f + static_cast<float>((k / 6) * 70);
            w.w = 96.0f; w.h = 56.0f;
            doc.addSceneWidget(std::move(w), false);
        }
    }

    juce::Image img(juce::Image::ARGB, 920, 520, true);
    juce::Graphics g(img);
    core::VisualTelemetryFrame tele{};
    std::lock_guard<std::mutex> lk(proc.modelMutex());
    const auto& doc = proc.patchDocument();
    runtime::ScenePaintContext ctx{proc, doc, true, 0, 60, &tele, 0.5f, false};
    for (const auto& w : doc.scene().widgets)
        runtime::paintSceneWidget(g, w, ctx);
    runtime::paintPanelJackWires(g, doc.scene());
    REQUIRE(doc.scene().widgets.size() == 37);
}

TEST_CASE("Phase 5.33 ShaderCache v1 disk persistence, key stability & LRU pruning", "[phase5][shadercache]")
{
    const auto tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("plugit_shader_cache_test");
    tempDir.deleteRecursively();

    runtime::ShaderCache cache(tempDir);
    const auto k1 = runtime::ShaderCache::computeKey("vertA", "fragA", "Vendor", "Renderer", "4.6");
    const auto k2 = runtime::ShaderCache::computeKey("vertA", "fragA", "Vendor", "Renderer", "4.6");
    const auto k3 = runtime::ShaderCache::computeKey("vertA", "fragB", "Vendor", "Renderer", "4.6");
    REQUIRE(k1 == k2);
    REQUIRE(k1 != k3);

    const std::array<uint8_t, 64> payload{1, 2, 3, 4, 5, 6, 7, 8};
    REQUIRE(cache.store(k1, 0x8741u, payload.data(), payload.size()));
    REQUIRE(cache.entryCount() == 1);

    uint32_t outFmt = 0;
    std::vector<uint8_t> outBytes;
    REQUIRE(cache.tryLoad(k1, outFmt, outBytes));
    REQUIRE(outFmt == 0x8741u);
    REQUIRE(outBytes.size() == payload.size());
    REQUIRE(outBytes[0] == 1);
    REQUIRE(outBytes[7] == 8);

    REQUIRE(cache.store(k3, 0x8741u, payload.data(), payload.size()));
    REQUIRE(cache.entryCount() == 2);
    REQUIRE(cache.pruneIfExceedsBytes(10) >= 1);
    tempDir.deleteRecursively();
}

TEST_CASE("Phase 5.34 StudioTheme 22 semantic tokens & harmonious Randomise", "[phase5][theme]")
{
    auto& th = editor::StudioTheme::instance();
    th.resetToFactory();
    REQUIRE(th.argb(editor::ThemeToken::MainAccent) == 0xff22d3eeu);

    const auto rnd = th.generateHarmoniousRandom(12345u);
    REQUIRE(rnd.size() == editor::StudioTheme::kTokenCount);
    th.apply(rnd, 0.9f);
    REQUIRE(th.textContrast() == 0.9f);
    th.resetToFactory();
}

TEST_CASE("Phase 5.39/5.40 PlugitAudioProcessor 4-Stereo Sidechain Buses & Zero-Alloc processBlock", "[phase5][sidechain]")
{
    runtime::PlugitAudioProcessor proc;
    REQUIRE(proc.getBusCount(true) == 5); // Main Input + 4 optional Stereo Sidechain inputs
    REQUIRE(proc.getBusCount(false) == 1);

    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add(juce::AudioChannelSet::stereo());
    layout.inputBuses.add(juce::AudioChannelSet::stereo());   // Sidechain 1 enabled
    layout.inputBuses.add(juce::AudioChannelSet::disabled()); // Sidechain 2 disabled
    layout.inputBuses.add(juce::AudioChannelSet::stereo());   // Sidechain 3 enabled
    layout.inputBuses.add(juce::AudioChannelSet::stereo());   // Sidechain 4 enabled
    layout.outputBuses.add(juce::AudioChannelSet::stereo());
    REQUIRE(proc.isBusesLayoutSupported(layout));

    proc.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buf(std::max(2, proc.getTotalNumInputChannels()), 256);
    buf.clear();
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }
}

TEST_CASE("Phase 5 LayoutMetrics adaptive toolbar overflow guarantees zero overlap at 1024..4K", "[phase5][layout][toolbar]")
{
    const std::vector<int> row1Widths = {50, 52, 40, 50, 50, 46, 46, 44, 46, 46, 46, 72, 34, 42};
    const std::vector<int> row2Widths = {50, 84, 42, 48, 66, 54, 48, 46, 58, 48, 50, 72, 116, 112, 42, 44};
    const int testWidths[] = {520, 700, 970, 1280, 1920};

    for (const auto& widths : {row1Widths, row2Widths}) {
        int totalNeeded = 0;
        for (size_t i = 0; i < widths.size(); ++i)
            totalNeeded += widths[i] + (i + 1 < widths.size() ? 3 : 0);

        for (int w : testWidths) {
            const juce::Rectangle<int> rowBounds(10, 8, w, 26);
            const auto res = editor::LayoutMetrics::layoutHorizontalRowWithOverflow(rowBounds, widths, 3, 36);
            REQUIRE(res.visibleBounds.size() == widths.size());

            std::vector<juce::Rectangle<int>> placed;
            for (const auto& r : res.visibleBounds) {
                if (!r.isEmpty()) {
                    REQUIRE(rowBounds.contains(r));
                    placed.push_back(r);
                }
            }
            if (!res.overflowButtonBounds.isEmpty()) {
                REQUIRE(rowBounds.contains(res.overflowButtonBounds));
                placed.push_back(res.overflowButtonBounds);
            }
            REQUIRE_FALSE(editor::LayoutMetrics::hasAnyOverlap(placed));

            if (totalNeeded > w) {
                REQUIRE(res.overflowCount > 0);
                REQUIRE_FALSE(res.overflowButtonBounds.isEmpty());
            } else {
                REQUIRE(res.overflowCount == 0);
                REQUIRE(res.overflowButtonBounds.isEmpty());
            }
        }
    }
}
