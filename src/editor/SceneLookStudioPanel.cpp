#include "plugit/editor/SceneLookStudioPanel.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/runtime/ShaderPresets.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

namespace {

uint32_t safeU32(const nlohmann::json& j, const char* key, uint32_t fb)
{
    if (!j.is_object() || !j.contains(key)) return fb;
    if (j[key].is_number_unsigned()) return j[key].get<uint32_t>();
    if (j[key].is_number_integer()) return static_cast<uint32_t>(j[key].get<int64_t>());
    return fb;
}

float safeF32(const nlohmann::json& j, const char* key, float fb)
{
    if (!j.is_object() || !j.contains(key) || !j[key].is_number()) return fb;
    return j[key].get<float>();
}

void selectComboTextOrDefault(juce::ComboBox& cb, const std::string& txt, int fallbackId = 1)
{
    for (int i = 0; i < cb.getNumItems(); ++i) {
        if (cb.getItemText(i).toStdString() == txt) {
            cb.setSelectedItemIndex(i, juce::dontSendNotification);
            return;
        }
    }
    cb.setSelectedId(fallbackId, juce::dontSendNotification);
}

} // namespace

// ============================================================================
// LookCardsGridComponent (visual swatch cards for factory + user .pluglook v2)
// ============================================================================

int SceneLookStudioPanel::LookCardsGridComponent::preferredHeight(int widthPx) const
{
    const int cols = std::max(1, widthPx >= 300 ? 2 : 1);
    const int rows = static_cast<int>((owner_.looks_.size() + static_cast<size_t>(cols) - 1) / static_cast<size_t>(cols));
    return std::max(84, rows * 68 + 6);
}

int SceneLookStudioPanel::LookCardsGridComponent::hitCard(juce::Point<int> p) const
{
    const int w = getWidth();
    const int cols = std::max(1, w >= 300 ? 2 : 1);
    const int gap = 6;
    const int cw = std::max(80, (w - gap * (cols - 1)) / cols);
    const int ch = 62;
    for (size_t i = 0; i < owner_.looks_.size(); ++i) {
        const int r = static_cast<int>(i) / cols;
        const int c = static_cast<int>(i) % cols;
        const juce::Rectangle<int> rect(c * (cw + gap), r * (ch + gap), cw, ch);
        if (rect.contains(p))
            return static_cast<int>(i);
    }
    return -1;
}

void SceneLookStudioPanel::LookCardsGridComponent::mouseMove(const juce::MouseEvent& e)
{
    const int idx = hitCard(e.getPosition());
    if (idx != hoveredIdx_) {
        hoveredIdx_ = idx;
        repaint();
    }
}

void SceneLookStudioPanel::LookCardsGridComponent::mouseDown(const juce::MouseEvent& e)
{
    const int idx = hitCard(e.getPosition());
    if (idx >= 0 && static_cast<size_t>(idx) < owner_.looks_.size())
        owner_.applyLookById(owner_.looks_[static_cast<size_t>(idx)].id);
}

void SceneLookStudioPanel::LookCardsGridComponent::paint(juce::Graphics& g)
{
    const int w = getWidth();
    const int cols = std::max(1, w >= 300 ? 2 : 1);
    const int gap = 6;
    const int cw = std::max(80, (w - gap * (cols - 1)) / cols);
    const int ch = 62;

    for (size_t i = 0; i < owner_.looks_.size(); ++i) {
        const auto& entry = owner_.looks_[i];
        const int r = static_cast<int>(i) / cols;
        const int c = static_cast<int>(i) % cols;
        const auto card = juce::Rectangle<int>(c * (cw + gap), r * (ch + gap), cw, ch).toFloat();
        const uint32_t bgCol = safeU32(entry.lookJson, "backgroundColor", 0xff111827u);
        const uint32_t acCol = safeU32(entry.lookJson, "accentColor", 0xff38bdf8u);
        const uint32_t txCol = safeU32(entry.lookJson, "textColor", 0xfff8fafcu);
        const float rad = std::clamp(safeF32(entry.lookJson, "borderRadiusPx", 6.0f), 0.0f, 10.0f);

        const bool isActive = (entry.id == owner_.activeLookId_);
        const bool isHover = (static_cast<int>(i) == hoveredIdx_);

        juce::ColourGradient grad(
            juce::Colour(bgCol), card.getTopLeft(),
            juce::Colour(bgCol).interpolatedWith(juce::Colour(acCol), 0.20f), card.getBottomRight(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(card, std::max(3.0f, rad * 0.7f));

        // Mini preview plate + knob icon on the left
        const auto iconBox = card.withWidth(38.0f).reduced(5.0f, 7.0f);
        g.setColour(juce::Colour(acCol).withAlpha(0.14f));
        g.fillRoundedRectangle(iconBox, std::min(4.0f, rad * 0.5f));
        const float cx = iconBox.getCentreX();
        const float cy = iconBox.getCentreY();
        g.setColour(juce::Colour(acCol));
        juce::Path arc;
        arc.addCentredArc(cx, cy, 8.5f, 8.5f, 0.0f, -2.2f, 1.5f, true);
        g.strokePath(arc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.drawLine(cx, cy, cx + 4.5f, cy - 3.5f, 1.8f);

        auto txArea = card.withTrimmedLeft(40.0f).reduced(2.0f, 6.0f);
        g.setColour(juce::Colour(txCol));
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(entry.name, txArea.removeFromTop(18.0f), juce::Justification::centredLeft, true);

        g.setColour(juce::Colour(txCol).withAlpha(0.68f));
        g.setFont(juce::FontOptions(9.5f, juce::Font::plain));
        g.drawText(entry.category, txArea.removeFromTop(14.0f), juce::Justification::centredLeft, true);

        if (!entry.isFactory) {
            auto pill = card.withTrimmedLeft(card.getWidth() - 40.0f).removeFromBottom(16.0f).reduced(4.0f, 2.0f);
            g.setColour(juce::Colour(acCol).withAlpha(0.24f));
            g.fillRoundedRectangle(pill, 4.0f);
            g.setColour(juce::Colour(acCol));
            g.setFont(juce::FontOptions(8.2f, juce::Font::bold));
            g.drawText("USER", pill, juce::Justification::centred, false);
        }

        g.setColour(isActive ? juce::Colour(acCol) : (isHover ? juce::Colours::white.withAlpha(0.55f) : juce::Colours::white.withAlpha(0.16f)));
        g.drawRoundedRectangle(card.reduced(0.5f), std::max(3.0f, rad * 0.7f), isActive ? 1.8f : 1.0f);
    }
}

// ============================================================================
// SceneLookStudioPanel Constructor / Layout / Sync
// ============================================================================

SceneLookStudioPanel::SceneLookStudioPanel(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    headerLbl_.setFont(juce::FontOptions(13.5f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));
    addAndMakeVisible(headerLbl_);

    statusToastLbl_.setFont(juce::FontOptions(10.5f, juce::Font::plain));
    statusToastLbl_.setJustificationType(juce::Justification::centredRight);
    statusToastLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
    addAndMakeVisible(statusToastLbl_);

    viewport_.setViewedComponent(&content_, false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);

    setupControls();
    wireCallbacks();
    refreshLookCards();
    refreshFromScene();
}

SceneLookStudioPanel::~SceneLookStudioPanel()
{
    if (activeSelector_)
        activeSelector_->removeChangeListener(&colorRelay_);
}

void SceneLookStudioPanel::setupControls()
{
    auto addSec = [&](const char* title) {
        auto lbl = std::make_unique<juce::Label>("", title);
        lbl->setFont(juce::FontOptions(11.0f, juce::Font::bold));
        lbl->setColour(juce::Label::textColourId, juce::Colour(0xff79c0ffu));
        content_.addAndMakeVisible(*lbl);
        sectionHeaders_.push_back(std::move(lbl));
    };
    auto addRowLbl = [&](const char* title) {
        auto lbl = std::make_unique<juce::Label>("", title);
        lbl->setFont(juce::FontOptions(11.0f, juce::Font::plain));
        lbl->setColour(juce::Label::textColourId, juce::Colour(0xffc9d1d9u));
        content_.addAndMakeVisible(*lbl);
        rowLabels_.push_back(std::move(lbl));
    };
    auto styleEd = [&](juce::TextEditor& ed, const char* emptyTxt) {
        ed.setTextToShowWhenEmpty(emptyTxt, juce::Colour(0xff6e7681u));
        ed.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0d1117u));
        ed.setColour(juce::TextEditor::textColourId, juce::Colour(0xffe6edf3u));
        ed.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff30363du));
        content_.addAndMakeVisible(ed);
    };
    auto styleBtn = [&](juce::TextButton& b, uint32_t bg = 0xff1f2733u, uint32_t fg = 0xfff0f6fcu) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
        content_.addAndMakeVisible(b);
    };
    auto setupSlider = [&](juce::Slider& s, double mn, double mx, double step, const char* suf) {
        s.setRange(mn, mx, step);
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 20);
        s.setTextValueSuffix(suf);
        content_.addAndMakeVisible(s);
    };

    // Index mapping matches rowLabels_ order cleanly
    addSec("LOOK PACKS (.pluglook v2)");
    lookCardsGrid_ = std::make_unique<LookCardsGridComponent>(*this);
    content_.addAndMakeVisible(*lookCardsGrid_);

    styleEd(lookNameEdit_, "New Look Pack Name...");
    lookCategoryCombo_.addItemList({"User", "Shader", "Retro", "Hardware", "Minimal", "Light"}, 1);
    lookCategoryCombo_.setSelectedId(1, juce::dontSendNotification);
    content_.addAndMakeVisible(lookCategoryCombo_);
    styleBtn(saveLookPackBtn_, 0xff103d52u, 0xff22d3eeu);
    styleBtn(loadLookFileBtn_);
    styleBtn(exportLookFileBtn_);

    addSec("CHROME, LAYOUT & TYPOGRAPHY");
    addRowLbl("Layout");      // 0
    layoutStyleCombo_.addItemList({"boxed_rack", "frameless_shader", "pixel_flat", "split_cockpit"}, 1);
    content_.addAndMakeVisible(layoutStyleCombo_);

    addRowLbl("Header");      // 1
    headerStyleCombo_.addItemList({"studio_full", "minimal_pill", "none"}, 1);
    content_.addAndMakeVisible(headerStyleCombo_);

    addRowLbl("Dock");        // 2
    dockPosCombo_.addItemList({"none", "bottom", "left", "right"}, 1);
    content_.addAndMakeVisible(dockPosCombo_);
    setupSlider(dockSizeSlider_, 48.0, 240.0, 2.0, " px");

    content_.addAndMakeVisible(showPlatesToggle_);
    content_.addAndMakeVisible(uppercaseToggle_);
    content_.addAndMakeVisible(woodCheeksToggle_);
    content_.addAndMakeVisible(gpuShaderToggle_);
    content_.addAndMakeVisible(cornerScrewsToggle_);
    content_.addAndMakeVisible(bevelChromeToggle_);

    addRowLbl("Radius");      // 3
    setupSlider(borderRadiusSlider_, 0.0, 24.0, 0.5, " px");
    addRowLbl("Border");      // 4
    setupSlider(borderOpacitySlider_, 0.0, 0.65, 0.02, "");
    addRowLbl("Tracking");    // 5
    setupSlider(letterTrackingSlider_, -0.05, 0.25, 0.01, " em");

    addRowLbl("Font");        // 6
    fontCombo_.addItemList({"PlugitSans", "PlugitDisplay", "PlugitPixel", "PlugitMono", "PlugitCustom", "Inter"}, 1);
    content_.addAndMakeVisible(fontCombo_);
    styleBtn(importFontBtn_, 0xff182634u, 0xff38bdf8u);

    addSec("WIDGET STYLING TOKENS");
    addRowLbl("Knobs");       // 7
    knobStyleCombo_.addItemList({
        "standard", "ceramic_3d", "brushed_cap", "minimal", "hardware_dial",
        "led_ring_dotted", "luminous_arc", "chrome_conical"
    }, 1);
    content_.addAndMakeVisible(knobStyleCombo_);

    addRowLbl("Sliders");     // 8
    sliderStyleCombo_.addItemList({"standard", "segmented_bar", "hairline", "fader_cap"}, 1);
    content_.addAndMakeVisible(sliderStyleCombo_);

    addRowLbl("Toggles");     // 9
    toggleStyleCombo_.addItemList({"standard", "pill_switch", "pixel_btn", "metal_toggle"}, 1);
    content_.addAndMakeVisible(toggleStyleCombo_);

    addRowLbl("Keyboard");    // 10
    keyboardStyleCombo_.addItemList({"standard", "frosted_scale", "pixel_flat", "mini_scale", "beveled_3d"}, 1);
    content_.addAndMakeVisible(keyboardStyleCombo_);

    addRowLbl("Meters");      // 11
    meterStyleCombo_.addItemList({"bar", "needle_vu", "seg_led"}, 1);
    content_.addAndMakeVisible(meterStyleCombo_);

    addSec("COLORS & EMBEDDED ARTWORK");
    static constexpr const char* kColorNames[5] = {"BG", "Plate", "Accent", "Text", "Dock"};
    for (int i = 0; i < 5; ++i) {
        colorSwatchBtns_[static_cast<size_t>(i)].setButtonText(kColorNames[i]);
        content_.addAndMakeVisible(colorSwatchBtns_[static_cast<size_t>(i)]);
    }
    styleBtn(embedBgBtn_, 0xff182634u, 0xff38bdf8u);
    styleBtn(clearBgBtn_);
    bgModeCombo_.addItemList({"Fill", "Fit", "Stretch", "Tile"}, 1);
    content_.addAndMakeVisible(bgModeCombo_);

    addSec("LIVE GLSL SHADER & u_param0..7");
    addRowLbl("Preset");      // 12
    const auto& shCat = runtime::ShaderPresets::catalog();
    for (int i = 0; i < static_cast<int>(shCat.size()); ++i)
        shaderPresetCombo_.addItem(shCat[static_cast<size_t>(i)].name, i + 1);
    shaderPresetCombo_.addItem("Custom GLSL", static_cast<int>(shCat.size()) + 1);
    content_.addAndMakeVisible(shaderPresetCombo_);

    glslEditor_ = std::make_unique<juce::CodeEditorComponent>(glslDoc_, &glslTokeniser_);
    glslEditor_->setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
    glslEditor_->setColour(juce::CodeEditorComponent::backgroundColourId, juce::Colour(0xff0b1117u));
    glslEditor_->setColour(juce::CodeEditorComponent::defaultTextColourId, juce::Colour(0xffe6edf3u));
    glslEditor_->setColour(juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour(0xff101720u));
    glslEditor_->setColour(juce::CodeEditorComponent::lineNumberTextId, juce::Colour(0xff6e7681u));
    glslEditor_->setColour(juce::CaretComponent::caretColourId, juce::Colour(0xff38bdf8u));
    glslEditor_->setTabSize(4, true);
    // The stock C++ tokeniser palette is built for light backgrounds and is unreadable here;
    // use the same GitHub-dark token colours as the Datit IDE.
    {
        juce::CodeEditorComponent::ColourScheme cs;
        cs.set("Error",             juce::Colour(0xffff7b72u));
        cs.set("Comment",           juce::Colour(0xff8b949eu));
        cs.set("Keyword",           juce::Colour(0xffff7b72u));
        cs.set("Operator",          juce::Colour(0xffc9d1d9u));
        cs.set("Identifier",        juce::Colour(0xffe6edf3u));
        cs.set("Integer",           juce::Colour(0xffa5d6ffu));
        cs.set("Float",             juce::Colour(0xffa5d6ffu));
        cs.set("String",            juce::Colour(0xff7ee787u));
        cs.set("Bracket",           juce::Colour(0xffd2a8ffu));
        cs.set("Punctuation",       juce::Colour(0xffc9d1d9u));
        cs.set("Preprocessor Text", juce::Colour(0xffffa657u));
        glslEditor_->setColourScheme(cs);
    }
    content_.addAndMakeVisible(*glslEditor_);

    styleBtn(compileShaderBtn_, 0xff103d52u, 0xff22d3eeu);
    shaderStatusLbl_.setFont(juce::FontOptions(10.5f, juce::Font::plain));
    shaderStatusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
    content_.addAndMakeVisible(shaderStatusLbl_);

    for (size_t i = 0; i < 8; ++i) {
        addRowLbl(("u_param" + juce::String(static_cast<int>(i))).toRawUTF8()); // 13..20
        content_.addAndMakeVisible(uParamCombos_[i]);
    }
}

void SceneLookStudioPanel::setUserLooksDirectory(std::filesystem::path dir)
{
    userLooksDir_ = std::move(dir);
    refreshLookCards();
}

void SceneLookStudioPanel::refreshLookCards()
{
    looks_ = model::LookLibraryStore::collectAllLooks(userLooksDir_);
    if (lookCardsGrid_)
        lookCardsGrid_->repaint();
    resized();
}

void SceneLookStudioPanel::refreshFromScene()
{
    syncing_ = true;
    populateParamChoices();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();

    selectComboTextOrDefault(layoutStyleCombo_, sc.layoutStyle);
    selectComboTextOrDefault(headerStyleCombo_, sc.headerStyle);
    selectComboTextOrDefault(dockPosCombo_, sc.dockPosition);
    dockSizeSlider_.setValue(sc.dockSizePx, juce::dontSendNotification);

    showPlatesToggle_.setToggleState(sc.showSectionPlates, juce::dontSendNotification);
    uppercaseToggle_.setToggleState(sc.uppercaseLabels, juce::dontSendNotification);
    woodCheeksToggle_.setToggleState(sc.hasWoodCheeks, juce::dontSendNotification);
    gpuShaderToggle_.setToggleState(sc.gpuShaderEnabled, juce::dontSendNotification);
    cornerScrewsToggle_.setToggleState(sc.cornerScrews, juce::dontSendNotification);
    bevelChromeToggle_.setToggleState(sc.bevelChrome, juce::dontSendNotification);

    borderRadiusSlider_.setValue(sc.borderRadiusPx, juce::dontSendNotification);
    borderOpacitySlider_.setValue(sc.borderOpacity, juce::dontSendNotification);
    letterTrackingSlider_.setValue(sc.letterTracking, juce::dontSendNotification);

    selectComboTextOrDefault(fontCombo_, sc.fontName);
    selectComboTextOrDefault(knobStyleCombo_, sc.knobStyle);
    selectComboTextOrDefault(sliderStyleCombo_, sc.sliderStyle);
    selectComboTextOrDefault(toggleStyleCombo_, sc.toggleStyle);
    selectComboTextOrDefault(keyboardStyleCombo_, sc.keyboardStyle);
    selectComboTextOrDefault(meterStyleCombo_, sc.meterStyle);
    bgModeCombo_.setSelectedId(std::clamp(sc.backgroundImageMode, 0, 3) + 1, juce::dontSendNotification);

    const auto& shCat = runtime::ShaderPresets::catalog();
    int shId = static_cast<int>(shCat.size()) + 1;
    std::string shaderSource = sc.customFragmentShader;
    for (int i = 0; i < static_cast<int>(shCat.size()); ++i) {
        if (shCat[static_cast<size_t>(i)].id == sc.shaderPresetId) {
            shId = i + 1;
            if (shaderSource.empty())
                shaderSource = shCat[static_cast<size_t>(i)].fragmentSource;
            break;
        }
    }
    if (shaderSource.empty() && !shCat.empty())
        shaderSource = shCat.front().fragmentSource;
    shaderPresetCombo_.setSelectedId(shId, juce::dontSendNotification);
    if (glslDoc_.getAllContent().toStdString() != shaderSource)
        glslDoc_.replaceAllContent(shaderSource);

    for (size_t ui = 0; ui < 8; ++ui) {
        int selId = 1;
        for (const auto& ub : sc.shaderUniformBindings) {
            if (ub.uniformIndex == ui) {
                for (size_t pi = 0; pi < paramRefs_.size(); ++pi) {
                    if (paramRefs_[pi].nodeId == ub.targetNodeId && paramRefs_[pi].paramName == ub.targetParamName) {
                        selId = static_cast<int>(pi) + 2;
                        break;
                    }
                }
                break;
            }
        }
        uParamCombos_[ui].setSelectedId(selId, juce::dontSendNotification);
    }
    }

    updateColorSwatchButtons();
    syncing_ = false;
    if (lookCardsGrid_) lookCardsGrid_->repaint();
}

void SceneLookStudioPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff141920u));
}

void SceneLookStudioPanel::resized()
{
    auto area = getLocalBounds().reduced(8, 6);
    auto top = area.removeFromTop(22);
    headerLbl_.setBounds(top.removeFromLeft(190));
    statusToastLbl_.setBounds(top);
    area.removeFromTop(4);
    viewport_.setBounds(area);

    const int cw = std::max(220, area.getWidth() - 14);
    int y = 0;
    auto putSec = [&](size_t idx) {
        if (idx < sectionHeaders_.size()) {
            sectionHeaders_[idx]->setBounds(0, y, cw, 18);
            y += 20;
        }
    };
    auto putRow = [&](size_t lblIdx, juce::Component& c, int h = 22) {
        constexpr int kLblW = 66;
        if (lblIdx < rowLabels_.size())
            rowLabels_[lblIdx]->setBounds(0, y, kLblW, h);
        c.setBounds(kLblW + 4, y, std::max(80, cw - kLblW - 4), h);
        y += h + 5;
    };

    putSec(0);
    if (lookCardsGrid_) {
        const int gh = lookCardsGrid_->preferredHeight(cw);
        lookCardsGrid_->setBounds(0, y, cw, gh);
        y += gh + 6;
    }
    {
        const int hw = std::max(80, (cw - 6) / 2);
        lookNameEdit_.setBounds(0, y, hw, 22);
        lookCategoryCombo_.setBounds(hw + 6, y, cw - hw - 6, 22);
        y += 27;
        const int bw = std::max(60, (cw - 8) / 3);
        saveLookPackBtn_.setBounds(0, y, bw + 18, 24);
        loadLookFileBtn_.setBounds(bw + 22, y, bw - 10, 24);
        exportLookFileBtn_.setBounds(bw * 2 + 16, y, cw - (bw * 2 + 16), 24);
        y += 30;
    }

    putSec(1);
    putRow(0, layoutStyleCombo_);
    putRow(1, headerStyleCombo_);
    {
        rowLabels_[2]->setBounds(0, y, 66, 22);
        const int rem = std::max(100, cw - 70);
        const int cbw = std::min(96, rem / 2);
        dockPosCombo_.setBounds(70, y, cbw, 22);
        dockSizeSlider_.setBounds(70 + cbw + 4, y, rem - cbw - 4, 22);
        y += 27;
    }
    {
        const int tw = std::max(48, (cw - 9) / 4);
        showPlatesToggle_.setBounds(0, y, tw, 22);
        uppercaseToggle_.setBounds(tw + 3, y, tw, 22);
        woodCheeksToggle_.setBounds((tw + 3) * 2, y, tw, 22);
        gpuShaderToggle_.setBounds((tw + 3) * 3, y, cw - (tw + 3) * 3, 22);
        y += 25;
        const int hw2 = std::max(80, (cw - 4) / 2);
        cornerScrewsToggle_.setBounds(0, y, hw2, 22);
        bevelChromeToggle_.setBounds(hw2 + 4, y, cw - hw2 - 4, 22);
        y += 27;
    }
    putRow(3, borderRadiusSlider_);
    putRow(4, borderOpacitySlider_);
    putRow(5, letterTrackingSlider_);
    {
        rowLabels_[6]->setBounds(0, y, 66, 22);
        const int btnW = 92;
        fontCombo_.setBounds(70, y, std::max(80, cw - 74 - btnW), 22);
        importFontBtn_.setBounds(cw - btnW, y, btnW, 22);
        y += 28;
    }

    putSec(2);
    putRow(7, knobStyleCombo_);
    putRow(8, sliderStyleCombo_);
    putRow(9, toggleStyleCombo_);
    putRow(10, keyboardStyleCombo_);
    putRow(11, meterStyleCombo_);
    y += 4;

    putSec(3);
    {
        const int sw = std::max(36, (cw - 16) / 5);
        for (int i = 0; i < 5; ++i)
            colorSwatchBtns_[static_cast<size_t>(i)].setBounds(i * (sw + 4), y, sw, 24);
        y += 29;
        const int ew = std::max(72, (cw - 8) / 3);
        embedBgBtn_.setBounds(0, y, ew + 14, 22);
        clearBgBtn_.setBounds(ew + 18, y, ew - 14, 22);
        bgModeCombo_.setBounds(ew * 2 + 8, y, cw - (ew * 2 + 8), 22);
        y += 28;
    }

    putSec(4);
    putRow(12, shaderPresetCombo_);
    if (glslEditor_) {
        glslEditor_->setBounds(0, y, cw, 176);
        y += 181;
    }
    {
        const int cb = 148;
        compileShaderBtn_.setBounds(0, y, cb, 24);
        shaderStatusLbl_.setBounds(cb + 8, y, std::max(60, cw - cb - 8), 24);
        y += 29;
    }
    for (size_t i = 0; i < 8; ++i)
        putRow(13 + i, uParamCombos_[i]);

    content_.setSize(cw, std::max(area.getHeight(), y + 10));
}

} // namespace plugit::editor
