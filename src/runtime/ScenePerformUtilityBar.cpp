#include "plugit/runtime/ScenePerformComponent.h"
#include <algorithm>
#include <array>

namespace plugit::runtime {

namespace {

constexpr std::array<const char*, 4> kModSources = {"LFO 1", "Env 1", "Vel", "ModWhl"};

struct UtilBarRects {
    juce::Rectangle<float> abBtn;
    juce::Rectangle<float> copyBtn;
    juce::Rectangle<float> undoBtn;
    juce::Rectangle<float> redoBtn;
    juce::Rectangle<float> modToggleBtn;
    std::array<juce::Rectangle<float>, 4> modPills;
    juce::Rectangle<float> scopeBtn;
};

UtilBarRects computeUtilBarRects(int width, bool modActive) noexcept
{
    UtilBarRects r;
    float x = 6.0f;
    const float y = 3.0f;
    const float h = 20.0f;
    auto take = [&](float w) -> juce::Rectangle<float> {
        juce::Rectangle<float> rect(x, y, w, h);
        x += w + 4.0f;
        return rect;
    };
    r.abBtn = take(42.0f);
    r.copyBtn = take(42.0f);
    r.undoBtn = take(44.0f);
    r.redoBtn = take(44.0f);
    r.modToggleBtn = take(44.0f);
    if (modActive && width > 420) {
        for (size_t i = 0; i < 4; ++i)
            r.modPills[i] = take(48.0f);
    }
    if (width > 260)
        r.scopeBtn = juce::Rectangle<float>(static_cast<float>(width) - 62.0f, y, 56.0f, h);
    return r;
}

} // namespace

int ScenePerformComponent::utilityBarHeight() const noexcept
{
    if (studioUtilityBarEnabled_ || showPerformUtilityBarCached_.load(std::memory_order_relaxed))
        return 26;
    return 0;
}

void ScenePerformComponent::setUtilityBarEnabled(bool enabled)
{
    if (studioUtilityBarEnabled_ == enabled)
        return;
    studioUtilityBarEnabled_ = enabled;
    overlayRepaintNeeded_ = true;
    resized();
    refreshUiNow();
}

bool ScenePerformComponent::applyPerformModDrop(const std::string& sourceName, uint64_t targetWidgetId)
{
    if (targetWidgetId == 0 || sourceName.empty())
        return false;
    bool applied = false;
    bool recompile = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (auto* w = doc.scene().findWidget(targetWidgetId)) {
            if (w->kind == model::SceneWidgetKind::RotaryKnob
                || w->kind == model::SceneWidgetKind::VerticalSlider
                || w->kind == model::SceneWidgetKind::HorizontalSlider)
            {
                doc.commitHistoryCheckpoint("Mod Route: " + sourceName + " -> " + w->label);
                w->modulationDisplay = true;
                w->knobModAmount = 0.55f;
                const uint64_t dstNodeId = w->binding.targetNodeId;
                if (dstNodeId != 0) {
                    const auto* dstNode = doc.findNode(dstNodeId);
                    const auto* dstMeta = dstNode ? processor_.registry().find(dstNode->typeId) : nullptr;
                    if (dstMeta != nullptr) {
                        uint32_t cvInPort = UINT32_MAX;
                        uint32_t inIdx = 0;
                        for (const auto& pd : dstMeta->ports) {
                            if (pd.isOutput) continue;
                            if (pd.type == core::SignalType::CV) {
                                bool occupied = false;
                                for (const auto& c : doc.cables()) {
                                    if (c.dstNodeId == dstNodeId && c.dstPort == inIdx) {
                                        occupied = true;
                                        break;
                                    }
                                }
                                if (!occupied) {
                                    cvInPort = inIdx;
                                    break;
                                }
                            }
                            ++inIdx;
                        }
                        if (cvInPort != UINT32_MAX) {
                            const std::string wantedType =
                                (sourceName == "LFO 1") ? "mod.lfo"
                                : ((sourceName == "Env 1") ? "mod.adsr"
                                   : ((sourceName == "Vel" || sourceName == "ModWhl") ? "midi.cc_to_cv" : "mod.lfo"));
                            uint64_t srcNodeId = 0;
                            for (const auto& n : doc.nodes()) {
                                if (n.typeId == wantedType) { srcNodeId = n.id; break; }
                            }
                            if (srcNodeId == 0 && processor_.registry().find(wantedType) != nullptr) {
                                srcNodeId = doc.addNode(processor_.registry(), wantedType,
                                                        dstNode->x - 190.0f, dstNode->y + 90.0f, false);
                            }
                            if (srcNodeId != 0) {
                                (void)doc.addCable(core::SignalType::CV, srcNodeId, 0, dstNodeId, cvInPort, false);
                                recompile = true;
                            }
                        }
                    }
                }
                applied = true;
            }
        }
    }
    if (recompile)
        processor_.recompileGraph();
    if (applied) {
        overlayRepaintNeeded_ = true;
        refreshUiNow();
    }
    return applied;
}

void ScenePerformComponent::paintUtilityBar(juce::Graphics& g) const
{
    const int bh = utilityBarHeight();
    if (bh <= 0) return;

    const auto bar = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(getWidth()), static_cast<float>(bh));
    g.setColour(juce::Colour(0xf00c121b));
    g.fillRect(bar);
    g.setColour(juce::Colour(0xff263447));
    g.drawHorizontalLine(bh - 1, 0.0f, static_cast<float>(getWidth()));

    const auto rects = computeUtilBarRects(getWidth(), performModDragMode_);
    auto drawPill = [&](juce::Rectangle<float> r, const juce::String& label, bool active, uint32_t accent = 0xff38bdf8u) {
        if (r.isEmpty()) return;
        g.setColour(active ? juce::Colour(accent).withAlpha(0.28f) : juce::Colour(0xff17212e));
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(active ? juce::Colour(accent) : juce::Colour(0xff334155));
        g.drawRoundedRectangle(r, 4.0f, 1.0f);
        g.setColour(active ? juce::Colour(accent) : juce::Colours::white.withAlpha(0.88f));
        g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
        g.drawText(label, r, juce::Justification::centred, false);
    };

    const bool slotB = (processor_.activeCompareSlot() == 1);
    drawPill(rects.abBtn, slotB ? "B" : "A", true, slotB ? 0xfff59e0bu : 0xff38bdf8u);
    drawPill(rects.copyBtn, slotB ? "B->A" : "A->B", false);
    drawPill(rects.undoBtn, "Undo", false);
    drawPill(rects.redoBtn, "Redo", false);
    drawPill(rects.modToggleBtn, "Mod", performModDragMode_, 0xffa78bfau);
    if (performModDragMode_) {
        for (size_t i = 0; i < 4; ++i)
            drawPill(rects.modPills[i], kModSources[i], activePerformModSource_ == kModSources[i], 0xff34d399u);
        if (!activePerformModSource_.empty() && getWidth() > 540) {
            const float hintX = rects.modPills[3].getRight() + 10.0f;
            const float hintW = rects.scopeBtn.getX() - hintX - 8.0f;
            if (hintW > 80.0f) {
                g.setColour(juce::Colours::white.withAlpha(0.62f));
                g.setFont(juce::FontOptions(10.0f));
                g.drawText("Click knob/slider -> " + juce::String(activePerformModSource_),
                           juce::Rectangle<float>(hintX, 3.0f, hintW, 20.0f),
                           juce::Justification::centredLeft, true);
            }
        }
    }
    drawPill(rects.scopeBtn, "Scope", false, 0xff22d3eeu);
}

bool ScenePerformComponent::handleUtilityBarMouseDown(juce::Point<float> pos)
{
    const int bh = utilityBarHeight();
    if (bh <= 0 || pos.y >= static_cast<float>(bh))
        return false;

    const auto rects = computeUtilBarRects(getWidth(), performModDragMode_);
    if (rects.abBtn.contains(pos)) {
        processor_.toggleABCompare();
        refreshUiNow();
        return true;
    }
    if (rects.copyBtn.contains(pos)) {
        processor_.copyActiveCompareToOther();
        refreshUiNow();
        return true;
    }
    if (rects.undoBtn.contains(pos)) {
        (void)processor_.undoRuntimeParam();
        refreshUiNow();
        return true;
    }
    if (rects.redoBtn.contains(pos)) {
        (void)processor_.redoRuntimeParam();
        refreshUiNow();
        return true;
    }
    if (rects.modToggleBtn.contains(pos)) {
        performModDragMode_ = !performModDragMode_;
        if (!performModDragMode_) activePerformModSource_.clear();
        refreshUiNow();
        return true;
    }
    if (performModDragMode_) {
        for (size_t i = 0; i < 4; ++i) {
            if (rects.modPills[i].contains(pos)) {
                activePerformModSource_ = kModSources[i];
                refreshUiNow();
                return true;
            }
        }
    }
    if (rects.scopeBtn.contains(pos)) {
        if (onRequestPopoutAnalyzer) onRequestPopoutAnalyzer();
        return true;
    }
    return true;
}

} // namespace plugit::runtime
