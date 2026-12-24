#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/ModuleAuthoringDialog.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <random>

namespace plugit::editor {

class ModulesDrawerComponent::QuadMorphPad final : public juce::Component {
public:
    explicit QuadMorphPad(ModulesDrawerComponent& owner) : owner_(owner)
    {
        setWantsKeyboardFocus(true);
        setTitle("4-Corner Quad Morph XY Pad");
        setDescription("Drag crosshair or use arrow keys to blend between corner presets A, B, C, and D.");
    }

    void paint(juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        g.setColour(theme::live(ThemeToken::Background));
        g.fillRoundedRectangle(b, 6.0f);

        const auto pad = b.reduced(4.0f);
        const auto colA = juce::Colour(0xff22d3eeu).withAlpha(0.18f);
        const auto colB = juce::Colour(0xfff59e0bu).withAlpha(0.18f);
        const auto colC = juce::Colour(0xff818cf8u).withAlpha(0.18f);
        const auto colD = juce::Colour(0xfff43f5eu).withAlpha(0.18f);

        juce::ColourGradient topG(colA, pad.getTopLeft(), colB, pad.getTopRight(), false);
        g.setGradientFill(topG);
        g.fillRoundedRectangle(pad.withHeight(pad.getHeight() * 0.55f), 4.0f);

        juce::ColourGradient botG(colC, pad.getBottomLeft(), colD, pad.getBottomRight(), false);
        g.setGradientFill(botG);
        g.fillRoundedRectangle(pad.withTrimmedTop(pad.getHeight() * 0.45f), 4.0f);

        g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.6f));
        g.drawRoundedRectangle(b, 6.0f, 1.0f);
        g.drawHorizontalLine(static_cast<int>(pad.getCentreY()), pad.getX(), pad.getRight());
        g.drawVerticalLine(static_cast<int>(pad.getCentreX()), pad.getY(), pad.getBottom());

        g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.drawText("A", pad.reduced(3.0f).withSize(16.0f, 12.0f), juce::Justification::topLeft, false);
        g.drawText("B", pad.reduced(3.0f).withX(pad.getRight() - 19.0f).withSize(16.0f, 12.0f), juce::Justification::topRight, false);
        g.drawText("C", pad.reduced(3.0f).withY(pad.getBottom() - 15.0f).withSize(16.0f, 12.0f), juce::Justification::bottomLeft, false);
        g.drawText("D", pad.reduced(3.0f).withX(pad.getRight() - 19.0f).withY(pad.getBottom() - 15.0f).withSize(16.0f, 12.0f), juce::Justification::bottomRight, false);

        const float px = pad.getX() + owner_.quadMorphX_ * pad.getWidth();
        const float py = pad.getY() + owner_.quadMorphY_ * pad.getHeight();
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.32f));
        g.fillEllipse(px - 8.5f, py - 8.5f, 17.0f, 17.0f);
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.fillEllipse(px - 4.5f, py - 4.5f, 9.0f, 9.0f);
        g.setColour(juce::Colours::white);
        g.drawEllipse(px - 4.5f, py - 4.5f, 9.0f, 9.0f, 1.0f);

        StudioAccessibility::paintFocusRing(g, b, 6.0f, *this);
    }

    void mouseDown(const juce::MouseEvent& e) override { updateFromPoint(e.position); }
    void mouseDrag(const juce::MouseEvent& e) override { updateFromPoint(e.position); }

    bool keyPressed(const juce::KeyPress& key) override
    {
        const float step = key.getModifiers().isShiftDown() ? 0.02f : 0.08f;
        float nx = owner_.quadMorphX_;
        float ny = owner_.quadMorphY_;
        if (key == juce::KeyPress::leftKey) nx -= step;
        else if (key == juce::KeyPress::rightKey) nx += step;
        else if (key == juce::KeyPress::upKey) ny -= step;
        else if (key == juce::KeyPress::downKey) ny += step;
        else if (key == juce::KeyPress::homeKey) { nx = 0.0f; ny = 0.0f; }
        else if (key == juce::KeyPress::endKey) { nx = 1.0f; ny = 1.0f; }
        else return false;
        owner_.applyMorphQuadXY(nx, ny);
        return true;
    }

private:
    void updateFromPoint(juce::Point<float> pt)
    {
        const auto pad = getLocalBounds().toFloat().reduced(4.0f);
        const float nx = std::clamp((pt.x - pad.getX()) / std::max(8.0f, pad.getWidth()), 0.0f, 1.0f);
        const float ny = std::clamp((pt.y - pad.getY()) / std::max(8.0f, pad.getHeight()), 0.0f, 1.0f);
        owner_.applyMorphQuadXY(nx, ny);
    }

    ModulesDrawerComponent& owner_;
};

void ModulesDrawerComponent::setQuadMorphEnabled(bool enabled)
{
    quadMorphEnabled_ = enabled;
    quadToggleBtn_.setToggleState(enabled, juce::dontSendNotification);
    if (enabled && quadPad_ == nullptr) {
        quadPad_ = std::make_unique<QuadMorphPad>(*this);
        addChildComponent(*quadPad_);
    }
    resized();
    if (enabled)
        applyMorphQuadXY(quadMorphX_, quadMorphY_);
    else
        applyMorphBlend(static_cast<float>(morphSlider_.getValue()));
}

void ModulesDrawerComponent::setArpAuditionMode(bool arpEnabled)
{
    arpAuditionMode_ = arpEnabled;
    arpToggleBtn_.setToggleState(arpEnabled, juce::dontSendNotification);
    if (!auditionActive_)
        auditionBtn_.setButtonText(arpEnabled ? "Audition Arp" : "Audition C3");
}

void ModulesDrawerComponent::layoutMorphFooter(juce::Rectangle<int> area)
{
    auto hdrRow = area.removeFromTop(22);
    quadToggleBtn_.setBounds(hdrRow.removeFromRight(46));
    hdrRow.removeFromRight(4);
    morphToggleBtn_.setBounds(hdrRow);

    const bool show = morphExpanded_;
    morphTargetLbl_.setVisible(show);
    presetACombo_.setVisible(show);
    presetBCombo_.setVisible(show);
    presetCCombo_.setVisible(show && quadMorphEnabled_);
    presetDCombo_.setVisible(show && quadMorphEnabled_);
    applyABtn_.setVisible(show && !quadMorphEnabled_);
    applyBBtn_.setVisible(show && !quadMorphEnabled_);
    morphSlider_.setVisible(show && !quadMorphEnabled_);
    if (quadPad_)
        quadPad_->setVisible(show && quadMorphEnabled_);
    morphValLbl_.setVisible(show);
    saveMprstBtn_.setVisible(show);
    rndPresetBtn_.setVisible(show);
    breedPresetBtn_.setVisible(show);
    arpToggleBtn_.setVisible(show);
    auditionBtn_.setVisible(show);
    if (!show)
        return;

    area.removeFromTop(3);
    morphTargetLbl_.setFont(10.0f);
    morphTargetLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    morphTargetLbl_.setBounds(area.removeFromTop(16));

    area.removeFromTop(3);
    auto rowCombos = area.removeFromTop(22);
    const int halfW = std::max(40, (rowCombos.getWidth() - 4) / 2);
    presetACombo_.setBounds(rowCombos.removeFromLeft(halfW));
    rowCombos.removeFromLeft(4);
    presetBCombo_.setBounds(rowCombos);

    if (quadMorphEnabled_) {
        area.removeFromTop(3);
        auto rowCD = area.removeFromTop(22);
        const int halfCD = std::max(40, (rowCD.getWidth() - 4) / 2);
        presetCCombo_.setBounds(rowCD.removeFromLeft(halfCD));
        rowCD.removeFromLeft(4);
        presetDCombo_.setBounds(rowCD);

        area.removeFromTop(4);
        if (quadPad_) {
            auto padRow = area.removeFromTop(64);
            morphValLbl_.setBounds(padRow.removeFromRight(44));
            padRow.removeFromRight(4);
            quadPad_->setBounds(padRow);
        }
    } else {
        area.removeFromTop(4);
        auto rowSlider = area.removeFromTop(22);
        applyABtn_.setBounds(rowSlider.removeFromLeft(22));
        rowSlider.removeFromLeft(2);
        applyBBtn_.setBounds(rowSlider.removeFromRight(22));
        rowSlider.removeFromRight(2);
        morphValLbl_.setBounds(rowSlider.removeFromRight(36));
        rowSlider.removeFromRight(2);
        morphSlider_.setBounds(rowSlider);
    }

    area.removeFromTop(4);
    auto rowActions = area.removeFromTop(22);
    const int availW = rowActions.getWidth();
    const int g = 2;
    const int wSave = std::max(36, availW * 20 / 100);
    const int wRnd = std::max(28, availW * 13 / 100);
    const int wBreed = std::max(36, availW * 18 / 100);
    const int wArp = std::max(28, availW * 14 / 100);
    saveMprstBtn_.setBounds(rowActions.removeFromLeft(wSave));
    rowActions.removeFromLeft(g);
    rndPresetBtn_.setBounds(rowActions.removeFromLeft(wRnd));
    rowActions.removeFromLeft(g);
    breedPresetBtn_.setBounds(rowActions.removeFromLeft(wBreed));
    rowActions.removeFromLeft(g);
    arpToggleBtn_.setBounds(rowActions.removeFromLeft(wArp));
    rowActions.removeFromLeft(g);
    auditionBtn_.setBounds(rowActions);
}

void ModulesDrawerComponent::syncMorphSelectionWithCanvasNode(uint64_t selectedNodeId)
{
    activeTargetNodeId_ = selectedNodeId;
    if (selectedNodeId == 0) {
        morphTargetLbl_.setText("No node selected (select card or node)", juce::dontSendNotification);
        return;
    }
    std::string nodeName;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = processor_.patchDocument().findNodeRecursive(selectedNodeId))
            nodeName = n->label;
    }
    if (!nodeName.empty())
        morphTargetLbl_.setText("Target Node: " + juce::String(nodeName), juce::dontSendNotification);
    rebuildMorphPresetList(nullptr);
}

void ModulesDrawerComponent::rebuildMorphPresetList(const ModuleCardEntry* card)
{
    activePresets_.clear();
    presetACombo_.clear(juce::dontSendNotification);
    presetBCombo_.clear(juce::dontSendNotification);
    presetCCombo_.clear(juce::dontSendNotification);
    presetDCombo_.clear(juce::dontSendNotification);

    std::string targetSpecOrTitle;
    if (card != nullptr && card->isFactory) {
        targetSpecOrTitle = card->id;
        morphTargetLbl_.setText("Module: " + juce::String(card->name), juce::dontSendNotification);
    } else if (activeTargetNodeId_ != 0) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = processor_.patchDocument().findNodeRecursive(activeTargetNodeId_))
            targetSpecOrTitle = n->label;
    }

    if (!targetSpecOrTitle.empty()) {
        if (model::FactoryModuleLibrary6B::findSpec(targetSpecOrTitle) != nullptr) {
            activePresets_ = model::FactoryModuleLibrary6B::factoryPresetsForSpec(
                targetSpecOrTitle, processor_.registry());
        } else {
            for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
                if (sp.name == targetSpecOrTitle) {
                    activePresets_ = model::FactoryModuleLibrary6B::factoryPresetsForSpec(
                        sp.id, processor_.registry());
                    break;
                }
            }
        }
    }

    const std::string scanTitle = (card != nullptr) ? card->name : targetSpecOrTitle;
    if (!scanTitle.empty()) {
        const auto userPresetDir = std::filesystem::path(
            prefs_.resolvedNodePresetsDir().getFullPathName().toStdString());
        for (const auto& p : model::ModulePackager::scanModulePresetsForTitle(userPresetDir, scanTitle)) {
            model::ModulePresetArchive arc;
            if (model::ModulePackager::loadModulePreset(p, arc))
                activePresets_.push_back(std::move(arc));
        }
    }

    if (activePresets_.empty()) {
        presetACombo_.addItem("Default (A)", 1);
        presetBCombo_.addItem("Default (B)", 1);
        presetCCombo_.addItem("Default (C)", 1);
        presetDCombo_.addItem("Default (D)", 1);
        presetACombo_.setSelectedId(1, juce::dontSendNotification);
        presetBCombo_.setSelectedId(1, juce::dontSendNotification);
        presetCCombo_.setSelectedId(1, juce::dontSendNotification);
        presetDCombo_.setSelectedId(1, juce::dontSendNotification);
        return;
    }

    for (size_t i = 0; i < activePresets_.size(); ++i) {
        const int id = static_cast<int>(i) + 1;
        presetACombo_.addItem(activePresets_[i].presetName, id);
        presetBCombo_.addItem(activePresets_[i].presetName, id);
        presetCCombo_.addItem(activePresets_[i].presetName, id);
        presetDCombo_.addItem(activePresets_[i].presetName, id);
    }
    const int n = static_cast<int>(activePresets_.size());
    presetACombo_.setSelectedId(1, juce::dontSendNotification);
    presetBCombo_.setSelectedId(std::min(n, 2), juce::dontSendNotification);
    presetCCombo_.setSelectedId(std::min(n, 3), juce::dontSendNotification);
    presetDCombo_.setSelectedId(std::min(n, 4), juce::dontSendNotification);
}

void ModulesDrawerComponent::applyMorphBlend(float morphT)
{
    if (activePresets_.empty() || activeTargetNodeId_ == 0)
        return;
    const size_t idxA = static_cast<size_t>(std::max(0, presetACombo_.getSelectedId() - 1));
    const size_t idxB = static_cast<size_t>(std::max(0, presetBCombo_.getSelectedId() - 1));
    if (idxA >= activePresets_.size() || idxB >= activePresets_.size())
        return;

    bool changed = false;
    std::vector<std::pair<model::ParameterBindingModel, float>> updates;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        changed = model::ModulePackager::morphModulePresets(
            doc, activeTargetNodeId_,
            activePresets_[idxA], activePresets_[idxB],
            std::clamp(morphT, 0.0f, 1.0f), true);

        if (changed) {
            if (const auto* n = doc.findNodeRecursive(activeTargetNodeId_)) {
                for (const auto& [pname, pval] : n->params) {
                    if (const auto* b = doc.findBindingForParam(n->id, pname))
                        updates.emplace_back(*b, pval);
                }
            }
        }
    }
    if (changed) {
        for (const auto& [b, v] : updates)
            processor_.setWidgetParamValueDuringGesture(b, v);
        if (onDocumentMutated)
            onDocumentMutated();
    }
}

void ModulesDrawerComponent::applyMorphQuadXY(float morphX, float morphY)
{
    quadMorphX_ = std::clamp(morphX, 0.0f, 1.0f);
    quadMorphY_ = std::clamp(morphY, 0.0f, 1.0f);
    morphValLbl_.setText(
        juce::String(static_cast<int>(std::round(quadMorphX_ * 100.0f))) + ","
        + juce::String(static_cast<int>(std::round(quadMorphY_ * 100.0f))),
        juce::dontSendNotification);
    if (quadPad_)
        quadPad_->repaint();

    if (activePresets_.empty() || activeTargetNodeId_ == 0)
        return;
    auto clampIdx = [this](const juce::ComboBox& cb) -> size_t {
        return std::min(activePresets_.size() - 1u, static_cast<size_t>(std::max(0, cb.getSelectedId() - 1)));
    };
    const size_t iA = clampIdx(presetACombo_);
    const size_t iB = clampIdx(presetBCombo_);
    const size_t iC = clampIdx(presetCCombo_);
    const size_t iD = clampIdx(presetDCombo_);

    bool changed = false;
    std::vector<std::pair<model::ParameterBindingModel, float>> updates;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        changed = model::ModulePackager::morphModulePresetsQuad(
            doc, activeTargetNodeId_,
            activePresets_[iA], activePresets_[iB],
            activePresets_[iC], activePresets_[iD],
            quadMorphX_, quadMorphY_, true);

        if (changed) {
            if (const auto* n = doc.findNodeRecursive(activeTargetNodeId_)) {
                for (const auto& [pname, pval] : n->params) {
                    if (const auto* b = doc.findBindingForParam(n->id, pname))
                        updates.emplace_back(*b, pval);
                }
            }
        }
    }
    if (changed) {
        for (const auto& [b, v] : updates)
            processor_.setWidgetParamValueDuringGesture(b, v);
        if (onDocumentMutated)
            onDocumentMutated();
    }
}

void ModulesDrawerComponent::saveSelectedNodePresetInteractive()
{
    if (activeTargetNodeId_ == 0) {
        morphTargetLbl_.setText("Select a node on canvas first", juce::dontSendNotification);
        return;
    }

    auto* aw = new juce::AlertWindow("Save Module Preset (.plugmprst)", "Enter preset name:",
                                     juce::MessageBoxIconType::NoIcon, this);
    aw->addTextEditor("presetName", "Custom Morph Preset", "Preset:");
    aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ModulesDrawerComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int btn) {
        std::unique_ptr<juce::AlertWindow> holder(aw);
        if (!safeThis || btn != 1)
            return;
        auto pname = aw->getTextEditorContents("presetName").trim().toStdString();
        if (pname.empty())
            pname = "User Preset";

        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            if (const auto* n = safeThis->processor_.patchDocument().findNodeRecursive(safeThis->activeTargetNodeId_)) {
                const auto libRoot = std::filesystem::path(
                    safeThis->prefs_.resolvedNodePresetsDir().getFullPathName().toStdString());
                const auto outPath = model::ModulePackager::resolveModulePresetPath(
                    libRoot, false, n->label, pname);
                std::string err;
                ok = model::ModulePackager::saveModulePresetExtended(
                    *n, pname, "Plugit User", outPath, &err);
            }
        }
        if (ok) {
            safeThis->rebuildMorphPresetList(nullptr);
            safeThis->morphTargetLbl_.setText("Saved .plugmprst: " + juce::String(pname),
                                              juce::dontSendNotification);
        }
    }), false);
}

void ModulesDrawerComponent::auditionTestNoteC3()
{
    static constexpr std::array<int, 8> kArpNotes{60, 64, 67, 71, 72, 71, 67, 64};
    if (!auditionActive_) {
        auditionActive_ = true;
        arpStepIdx_ = 0;
        const int note = arpAuditionMode_ ? kArpNotes[0] : 60;
        arpLastMidiNote_ = note;
        processor_.pushEditorMidi(0x90, static_cast<uint8_t>(note), 108);
        auditionBtn_.setButtonText(arpAuditionMode_ ? "Stop Arp" : "Stop C3");
        startTimer(arpAuditionMode_ ? 180 : 380);
    } else {
        stopTimer();
        auditionActive_ = false;
        if (arpLastMidiNote_ >= 0) {
            processor_.pushEditorMidi(0x80, static_cast<uint8_t>(arpLastMidiNote_), 0);
            arpLastMidiNote_ = -1;
        }
        auditionBtn_.setButtonText(arpAuditionMode_ ? "Audition Arp" : "Audition C3");
    }
}

void ModulesDrawerComponent::timerCallback()
{
    static constexpr std::array<int, 8> kArpNotes{60, 64, 67, 71, 72, 71, 67, 64};
    if (!auditionActive_) {
        stopTimer();
        return;
    }
    if (arpAuditionMode_) {
        if (arpLastMidiNote_ >= 0)
            processor_.pushEditorMidi(0x80, static_cast<uint8_t>(arpLastMidiNote_), 0);
        ++arpStepIdx_;
        if (arpStepIdx_ >= static_cast<int>(kArpNotes.size())) {
            stopTimer();
            auditionActive_ = false;
            arpLastMidiNote_ = -1;
            auditionBtn_.setButtonText("Audition Arp");
            return;
        }
        const int nextNote = kArpNotes[static_cast<size_t>(arpStepIdx_)];
        arpLastMidiNote_ = nextNote;
        processor_.pushEditorMidi(0x90, static_cast<uint8_t>(nextNote), 104);
        return;
    }

    stopTimer();
    auditionActive_ = false;
    if (arpLastMidiNote_ >= 0) {
        processor_.pushEditorMidi(0x80, static_cast<uint8_t>(arpLastMidiNote_), 0);
        arpLastMidiNote_ = -1;
    }
    auditionBtn_.setButtonText("Audition C3");
}

bool ModulesDrawerComponent::renderModuleAuditionPcm(
    const nodes::NodeRegistry& registry,
    const std::string& factorySpecId,
    double sampleRateHz,
    size_t numFrames,
    std::vector<float>& outL,
    std::vector<float>& outR)
{
    outL.assign(numFrames, 0.0f);
    outR.assign(numFrames, 0.0f);
    if (numFrames == 0 || sampleRateHz < 8000.0)
        return false;

    model::PatchDocument tmpDoc;
    const auto entry = model::FactoryModuleLibrary6B::buildModuleEntry(factorySpecId, registry);
    const uint64_t modId = model::ModulePackager::instantiatePackagedModule(
        tmpDoc, registry, entry, 120.0f, 120.0f, false);
    const uint64_t outId = tmpDoc.masterAudioOutNodeId() != 0
        ? tmpDoc.masterAudioOutNodeId()
        : tmpDoc.addNode(registry, "core.audio_out", 420.0f, 120.0f, false);
    if (modId == 0 || outId == 0)
        return false;

    // Wire module audio/MIDI ports cleanly (input & output local port indices counted separately)
    bool wiredAudio = false;
    bool wiredMidi = false;
    bool wiredAudioIn = false;
    uint64_t midiInId = 0;
    uint64_t audioInId = 0;
    if (const auto* mn = tmpDoc.findNode(modId); mn && mn->processor) {
        uint32_t inIdx = 0;
        uint32_t outIdx = 0;
        uint32_t audioOutsWired = 0;
        uint32_t audioInsWired = 0;
        for (const auto& p : mn->processor->getPorts()) {
            if (p.isOutput) {
                if (p.type == core::SignalType::Audio && audioOutsWired < 2) {
                    tmpDoc.addCable(core::SignalType::Audio, modId, outIdx, outId, audioOutsWired, false);
                    wiredAudio = true;
                    ++audioOutsWired;
                }
                ++outIdx;
            } else {
                if (p.type == core::SignalType::Midi && !wiredMidi) {
                    if (midiInId == 0) midiInId = tmpDoc.addNode(registry, "core.midi_in", -140.0f, 80.0f, false);
                    if (midiInId != 0) {
                        tmpDoc.addCable(core::SignalType::Midi, midiInId, 0, modId, inIdx, false);
                        wiredMidi = true;
                    }
                } else if (p.type == core::SignalType::Audio && audioInsWired < 2) {
                    if (audioInId == 0) audioInId = tmpDoc.addNode(registry, "core.audio_in", -140.0f, 180.0f, false);
                    if (audioInId != 0) {
                        tmpDoc.addCable(core::SignalType::Audio, audioInId, audioInsWired, modId, inIdx, false);
                        wiredAudioIn = true;
                        ++audioInsWired;
                    }
                }
                ++inIdx;
            }
        }
    }
    (void)wiredAudioIn;

    auto compiled = tmpDoc.compile(sampleRateHz, 64, registry, false);
    if (!compiled.tape)
        return false;

    // Trigger MIDI C3 note in case the module is an instrument
    std::array<core::MidiEvent, 1> noteOn{{{0x90, 60, 108, 0}}};
    std::array<core::MidiEvent, 32> midiOut{};
    uint32_t midiOutCount = 0;
    alignas(16) std::array<float, 64> inL{}, inR{}, blkL{}, blkR{};
    float peak = 0.0f;
    for (size_t off = 0; off < numFrames; off += 64) {
        const size_t n = std::min<size_t>(64, numFrames - off);
        inL.fill(0.0f); inR.fill(0.0f); blkL.fill(0.0f); blkR.fill(0.0f);
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(off + i) / sampleRateHz;
            const float env = static_cast<float>(std::exp(-t * 2.2));
            const float s = 0.35f * env * std::sin(static_cast<float>(6.2831853 * 261.6256 * t));
            inL[i] = s;
            inR[i] = s;
        }
        core::ProcessContext ctx{};
        ctx.sampleRate = sampleRateHz;
        ctx.numSamples = n;
        ctx.samplePosition = off;
        ctx.isPlaying = true;
        ctx.bpm = 120.0;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioIn[0] = inL.data();
        ctx.hostAudioIn[1] = inR.data();
        ctx.hostAudioOutLeft = blkL.data();
        ctx.hostAudioOutRight = blkR.data();
        ctx.hostAudioOut[0] = blkL.data();
        ctx.hostAudioOut[1] = blkR.data();
        ctx.hostNumAudioInChannels = 2;
        ctx.hostNumAudioOutChannels = 2;
        midiOutCount = 0;
        ctx.hostMidiOutBuffer = midiOut.data();
        ctx.hostMidiOutCount = &midiOutCount;
        ctx.hostMidiOutCapacity = static_cast<uint32_t>(midiOut.size());
        if (off == 0) ctx.hostMidiIn = std::span<const core::MidiEvent>(noteOn);
        compiled.tape->executeSubBlock(ctx);
        for (size_t i = 0; i < n; ++i) {
            const float sl = wiredAudio && std::isfinite(blkL[i]) ? std::clamp(blkL[i], -1.0f, 1.0f) : inL[i];
            const float sr = wiredAudio && std::isfinite(blkR[i]) ? std::clamp(blkR[i], -1.0f, 1.0f) : inR[i];
            outL[off + i] = sl;
            outR[off + i] = sr;
            peak = std::max(peak, std::max(std::abs(sl), std::abs(sr)));
        }
    }
    return peak > 1.0e-5f;
}

void ModulesDrawerComponent::auditionModuleCard(const ModuleCardEntry& entry)
{
    if (!entry.isFactory) {
        auditionTestNoteC3();
        return;
    }
    std::vector<float> pcmL, pcmR;
    const double sr = std::max(8000.0, processor_.currentSampleRateHz());
    const size_t frames = static_cast<size_t>(std::min(sr * 1.2, 16000.0));
    if (renderModuleAuditionPcm(processor_.registry(), entry.id, sr, frames, pcmL, pcmR)) {
        processor_.clearPreviewAudio();
        processor_.pushPreviewAudio(pcmL.data(), pcmR.data(), static_cast<int>(frames));
        statusLbl_.setText("Auditioned " + juce::String(entry.name), juce::dontSendNotification);
    } else {
        auditionTestNoteC3();
    }
}

bool ModulesDrawerComponent::randomizeActivePreset(uint32_t seed)
{
    if (activeTargetNodeId_ == 0)
        return false;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        ok = processor_.patchDocument().randomizeNodeParams(activeTargetNodeId_, seed, true);
    }
    if (ok && onDocumentMutated)
        onDocumentMutated();
    return ok;
}

bool ModulesDrawerComponent::breedActivePresets(uint32_t seed)
{
    if (activePresets_.size() < 2 || activeTargetNodeId_ == 0)
        return randomizeActivePreset(seed);
    std::mt19937 rng(seed != 0 ? seed : std::random_device{}());
    std::uniform_real_distribution<float> dist(0.15f, 0.85f);
    const float blendT = dist(rng);
    const size_t iA = std::min(activePresets_.size() - 1u, static_cast<size_t>(std::max(0, presetACombo_.getSelectedId() - 1)));
    const size_t iB = std::min(activePresets_.size() - 1u, static_cast<size_t>(std::max(0, presetBCombo_.getSelectedId() - 1)));
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        ok = model::ModulePackager::morphModulePresets(
            processor_.patchDocument(), activeTargetNodeId_,
            activePresets_[iA], activePresets_[iB], blendT, true);
    }
    if (ok) {
        morphValLbl_.setText("Br " + juce::String(static_cast<int>(std::round(blendT * 100.0f))) + "%", juce::dontSendNotification);
        if (onDocumentMutated) onDocumentMutated();
    }
    return ok;
}

void ModulesDrawerComponent::openAuthoringDialog()
{
    if (authoringOverlay_) {
        removeChildComponent(authoringOverlay_.get());
        authoringOverlay_.reset();
    }
    auto dlg = std::make_unique<ModuleAuthoringDialog>(processor_, prefs_, activeTargetNodeId_);
    juce::Component::SafePointer<ModulesDrawerComponent> safeThis(this);
    dlg->onModuleSaved = [safeThis](const std::filesystem::path&) {
        if (safeThis) {
            safeThis->refreshCatalog(false);
            safeThis->statusLbl_.setText("Saved .plugmod", juce::dontSendNotification);
        }
    };
    dlg->onDismiss = [safeThis]() {
        juce::MessageManager::callAsync([safeThis]() {
            if (safeThis && safeThis->authoringOverlay_) {
                safeThis->removeChildComponent(safeThis->authoringOverlay_.get());
                safeThis->authoringOverlay_.reset();
            }
        });
    };
    authoringOverlay_ = std::move(dlg);
    addAndMakeVisible(*authoringOverlay_);
    authoringOverlay_->setBounds(getLocalBounds());
    authoringOverlay_->toFront(true);
}

} // namespace plugit::editor
