#include "plugit/editor/SceneEditComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/SceneShaderEditorModal.h"
#include "plugit/editor/WorldLevelEditorDialog.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace plugit::editor {

SceneEditComponent::SceneEditComponent(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
    , canvasArea_(*this)
{
    addAndMakeVisible(canvasArea_);

    auto setupBtn = [this](juce::TextButton& b, model::SceneWidgetKind kind) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
        b.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        b.onClick = [this, kind]() { spawnWidget(kind); };
        addAndMakeVisible(b);
    };
    setupBtn(addKnobBtn_, model::SceneWidgetKind::RotaryKnob);
    setupBtn(addSliderBtn_, model::SceneWidgetKind::VerticalSlider);
    setupBtn(addXyBtn_, model::SceneWidgetKind::XYPad);
    setupBtn(addToggleBtn_, model::SceneWidgetKind::ToggleButton);
    setupBtn(addScopeBtn_, model::SceneWidgetKind::ScopeDisplay);
    setupBtn(addKbBtn_, model::SceneWidgetKind::Keyboard);
    setupBtn(addMseBtn_, model::SceneWidgetKind::MseEditor);
    setupBtn(addOrbBtn_, model::SceneWidgetKind::ShaderOrb);
    setupBtn(addSpecBtn_, model::SceneWidgetKind::SpectrumAnalyzer);
    setupBtn(addTabBtn_, model::SceneWidgetKind::TabRack);
    setupBtn(addDiceBtn_, model::SceneWidgetKind::DiceButton);

    auto styleMenuBtn = [this](juce::TextButton& b, uint32_t bg = 0xff1f2733u, uint32_t fg = 0xffffffffu) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
        addAndMakeVisible(b);
    };
    styleMenuBtn(addControlsMenuBtn_, 0xff182634u, 0xff38bdf8u);
    addControlsMenuBtn_.setTooltip("Add Interactive Knobs, Sliders, XY Pads, Keys & Switches");
    addControlsMenuBtn_.onClick = [this]() {
        juce::PopupMenu m;
        using K = model::SceneWidgetKind;
        m.addSectionHeader("Interactive Controls");
        m.addItem(1, "Rotary Knob");
        m.addItem(2, "Vertical Slider");
        m.addItem(3, "Horizontal Slider");
        m.addItem(4, "Slider Thumb V");
        m.addItem(5, "Slider Thumb H");
        m.addItem(6, "Range Slider");
        m.addSeparator();
        m.addItem(7, "Toggle Button");
        m.addItem(8, "ComboBox Dropdown");
        m.addItem(9, "Radio Group");
        m.addSeparator();
        m.addItem(10, "XY Pad");
        m.addItem(11, "Shader Orb");
        m.addItem(12, "Performance Keyboard");
        m.addItem(13, "Momentary Button");
        m.addSeparator();
        m.addItem(14, "Chord Strip (8-Pad Chords)");
        m.addItem(15, "Step Lane Grid (16 Steps)");
        m.addItem(16, "Radial Step Sequencer");
        m.addItem(17, "Stepper (< Val >)");
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addControlsMenuBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            static constexpr K kMap[] = {
                K::RotaryKnob, K::VerticalSlider, K::HorizontalSlider, K::SliderThumbV,
                K::SliderThumbH, K::RangeSlider, K::ToggleButton, K::ComboBox,
                K::RadioGroup, K::XYPad, K::ShaderOrb, K::Keyboard, K::MomentaryButton,
                K::ChordStrip, K::StepLaneGrid, K::RadialStepSequencer, K::Stepper
            };
            if (r >= 1 && r <= 17) safeThis->spawnWidget(kMap[r - 1]);
        });
    };

    styleMenuBtn(addDisplaysMenuBtn_, 0xff182634u, 0xff22d3eeu);
    addDisplaysMenuBtn_.setTooltip("Add Meters, Scopes, Spectrums, Envelopes & Sample Views");
    addDisplaysMenuBtn_.onClick = [this]() {
        juce::PopupMenu m;
        using K = model::SceneWidgetKind;
        m.addSectionHeader("Meters, Scopes & Samplers");
        m.addItem(1, "Oscilloscope (Scope)");
        m.addItem(2, "Spectrum Analyzer (64-Bin FFT)");
        m.addItem(3, "Level / VU Meter");
        m.addItem(4, "MSE Envelope Editor");
        m.addItem(5, "Envelope View");
        m.addSeparator();
        m.addItem(6, "Sample View");
        m.addItem(7, "Sampler Dropzone");
        m.addItem(8, "Loop Ring");
        m.addItem(9, "File Drop");
        m.addItem(10, "MIDI Drag Exporter");
        m.addSeparator();
        m.addItem(11, "Image Display");
        m.addItem(12, "FilmStrip (Frames)");
        m.addSeparator();
        m.addSectionHeader("MNodes Displays & Viewports");
        m.addItem(13, "7-Seg LED Readout");
        m.addItem(14, "Analog Dual VU Meter");
        m.addItem(15, "Tape Reel + Triode Meter");
        m.addItem(16, "Inset Shader Viewport");
        m.addItem(17, "Inset 3D Viewport");
        m.addItem(18, "Inset Script Canvas");
        m.addItem(19, "ARA2 Pitch & Warp Timeline");
        m.addItem(20, "Dynamic EQ 24 (Pro-Q)");
        m.addItem(21, "Custom C++ UI Slot");
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addDisplaysMenuBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            static constexpr K kMap[] = {
                K::ScopeDisplay, K::SpectrumAnalyzer, K::LevelMeter, K::MseEditor,
                K::EnvelopeView, K::SampleView, K::Sampler, K::LoopRing,
                K::FileDrop, K::MidiDragExporter, K::Image, K::FilmStrip,
                K::LedReadout, K::AnalogVuDual, K::TapeReelMeter,
                K::ShaderViewport, K::Viewport3D, K::ScriptCanvas,
                K::AraTimelineEditor, K::DynamicEq, K::CustomNativeView
            };
            if (r >= 1 && r <= 21) safeThis->spawnWidget(kMap[r - 1]);
        });
    };

    styleMenuBtn(addLayoutMenuBtn_, 0xff182634u, 0xffa78bfau);
    addLayoutMenuBtn_.setTooltip("Add Cards, Tabs, Preset Bars, Modular Racks & Sprites");
    addLayoutMenuBtn_.onClick = [this]() {
        juce::PopupMenu m;
        using K = model::SceneWidgetKind;
        m.addSectionHeader("Containers, Presets & Decorative");
        m.addItem(1, "Tab Rack (Multi-Page Tabs)");
        m.addItem(2, "Preset Manager Bar");
        m.addItem(3, "States Switcher");
        m.addItem(4, "State Morpher XY");
        m.addItem(5, "Dice Randomizer Button");
        m.addSeparator();
        m.addItem(6, "Shape / Section Plate");
        m.addItem(7, "Text Label");
        m.addItem(8, "Text Input Box");
        m.addItem(9, "Polygon Shadow");
        m.addItem(10, "Modular Rack Canvas");
        m.addSeparator();
        m.addItem(11, "Jack In (Panel CV)");
        m.addItem(12, "Jack Out (Panel CV)");
        m.addItem(13, "Pixel Sprite Editor (16x16 / 32x32)...");
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addLayoutMenuBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            static constexpr K kMap[] = {
                K::TabRack, K::PresetManager, K::States, K::StateMorpher,
                K::DiceButton, K::Shape, K::Label, K::TextInput,
                K::PolygonShadow, K::RackCanvas, K::JackIn, K::JackOut
            };
            if (r >= 1 && r <= 12)
                safeThis->spawnWidget(kMap[r - 1]);
            else if (r == 13)
                WorldLevelEditorDialog::launch(safeThis->processor_, 0, 2, safeThis.getComponent(), [safeThis]() {
                    if (safeThis) {
                        safeThis->refreshInspector();
                        safeThis->canvasArea_.repaint();
                        if (safeThis->onSceneChanged) safeThis->onSceneChanged();
                    }
                });
        });
    };

    styleMenuBtn(gridMenuBtn_);
    gridMenuBtn_.setTooltip("Snap to Grid, Smart Guides, Panel Lock & Transform Gizmo");
    gridMenuBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addSectionHeader("Grid & Snapping");
        m.addItem(1, "Snap to Grid", true, snapToggle_.getToggleState());
        m.addItem(2, "Draw Grid in Front", true, gridInFrontToggle_.getToggleState());
        m.addItem(3, "Smart Alignment Guides", true, smartGuidesToggle_.getToggleState());
        m.addItem(4, "Lock Panel (Live Perform Preview)", true, panelLockBtn_.getToggleState());
        m.addSeparator();
        m.addSectionHeader("Transform Gizmo");
        m.addItem(5, "Translate (W)", true, gizmo_.mode() == SceneTransformGizmo::Mode::Translate);
        m.addItem(6, "Rotate (E)", true, gizmo_.mode() == SceneTransformGizmo::Mode::Rotate);
        m.addItem(7, "Scale (R)", true, gizmo_.mode() == SceneTransformGizmo::Mode::Scale);
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&gridMenuBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->snapToggle_.triggerClick();
            else if (r == 2) safeThis->gridInFrontToggle_.triggerClick();
            else if (r == 3) safeThis->smartGuidesToggle_.triggerClick();
            else if (r == 4) safeThis->panelLockBtn_.triggerClick();
            else if (r == 5) { safeThis->gizmo_.setMode(SceneTransformGizmo::Mode::Translate); safeThis->canvasArea_.repaint(); }
            else if (r == 6) { safeThis->gizmo_.setMode(SceneTransformGizmo::Mode::Rotate); safeThis->canvasArea_.repaint(); }
            else if (r == 7) { safeThis->gizmo_.setMode(SceneTransformGizmo::Mode::Scale); safeThis->canvasArea_.repaint(); }
        });
    };

    styleMenuBtn(canvasMenuBtn_);
    canvasMenuBtn_.setTooltip("Layers, State Snapshots, Floating Preview & View Zoom");
    canvasMenuBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "Layers Palette", true, showLayers_);
        m.addItem(2, "Detach Floating Front Panel...");
        m.addItem(3, "Capture State Snapshot (+State)");
        m.addSeparator();
        m.addItem(4, "Zoom to Fit");
        m.addItem(5, "Zoom 100%");
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&canvasMenuBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->layersBtn_.triggerClick();
            else if (r == 2) safeThis->detachBtn_.triggerClick();
            else if (r == 3) safeThis->stateCaptureBtn_.triggerClick();
            else if (r == 4) safeThis->zoomFitBtn_.triggerClick();
            else if (r == 5) safeThis->zoom100Btn_.triggerClick();
        });
    };

    styleMenuBtn(lookBgMenuBtn_, 0xff103d52u, 0xff22d3eeu);
    lookBgMenuBtn_.setTooltip("Themes (.pluglook), Background Image, GLSL Shader Editor & GPU Toggle");
    lookBgMenuBtn_.onClick = [this]() {
        juce::PopupMenu bgModeSub;
        const int curBgMode = std::max(0, bgModeCombo_.getSelectedId() - 1);
        bgModeSub.addItem(10, "Fill", true, curBgMode == 0);
        bgModeSub.addItem(11, "Fit", true, curBgMode == 1);
        bgModeSub.addItem(12, "Stretch", true, curBgMode == 2);
        bgModeSub.addItem(13, "Tile", true, curBgMode == 3);

        juce::PopupMenu m;
        m.addItem(1, "Save / Load .pluglook Bundle...");
        m.addSeparator();
        m.addItem(2, "Choose Background Image...");
        m.addSubMenu("Background Image Mode", bgModeSub);
        m.addSeparator();
        m.addItem(3, "Open GLSL Shader Editor...");
        m.addItem(4, "GPU Shaders Enabled", true, gpuToggle_.getToggleState());
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&lookBgMenuBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->lookMenuBtn_.triggerClick();
            else if (r == 2) safeThis->bgImageBtn_.triggerClick();
            else if (r == 3) safeThis->editGlslBtn_.triggerClick();
            else if (r == 4) safeThis->gpuToggle_.triggerClick();
            else if (r >= 10 && r <= 13) safeThis->bgModeCombo_.setSelectedId(r - 9, juce::sendNotification);
        });
    };

    cableAlphaLbl_.setFont(11.0f);
    cableAlphaLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    cableAlphaLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(cableAlphaLbl_);

    addMoreBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff182634));
    addMoreBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff22d3ee));
    addMoreBtn_.onClick = [this]() {
        juce::PopupMenu m;
        using K = model::SceneWidgetKind;
        m.addItem(1, "Slider Thumb V");      m.addItem(2, "Slider Thumb H");
        m.addItem(3, "Range Slider");        m.addItem(4, "Radio Group");
        m.addItem(5, "ComboBox");            m.addItem(6, "Text Input / Label");
        m.addSeparator();
        m.addItem(7, "Loop Ring");           m.addItem(8, "Preset Manager");
        m.addItem(9, "Envelope View");       m.addItem(10, "Sample View");
        m.addItem(11, "Sampler Dropzone");   m.addItem(12, "MIDI Drag Exporter");
        m.addSeparator();
        m.addItem(13, "Shape / Panel Box");  m.addItem(14, "Polygon Shadow");
        m.addItem(15, "Rack Canvas");        m.addItem(16, "File Drop");
        m.addSeparator();
        m.addItem(17, "States Switcher");    m.addItem(18, "State Morpher");
        m.addItem(19, "Jack In (Panel CV)"); m.addItem(20, "Jack Out (Panel CV)");
        m.addSeparator();
        m.addItem(21, "Pixel Sprite Editor (16x16 / 32x32)...");
        m.addItem(22, "Gizmo: Translate (W)", true, gizmo_.mode() == SceneTransformGizmo::Mode::Translate);
        m.addItem(23, "Gizmo: Rotate (E)", true, gizmo_.mode() == SceneTransformGizmo::Mode::Rotate);
        m.addItem(24, "Gizmo: Scale (R)", true, gizmo_.mode() == SceneTransformGizmo::Mode::Scale);
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addMoreBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            static constexpr K kMap[] = {
                K::SliderThumbV, K::SliderThumbH, K::RangeSlider, K::RadioGroup,
                K::ComboBox, K::TextInput, K::LoopRing, K::PresetManager,
                K::EnvelopeView, K::SampleView, K::Sampler, K::MidiDragExporter,
                K::Shape, K::PolygonShadow, K::RackCanvas, K::FileDrop,
                K::States, K::StateMorpher, K::JackIn, K::JackOut
            };
            if (r >= 1 && r <= 20)
                safeThis->spawnWidget(kMap[r - 1]);
            else if (r == 21)
                WorldLevelEditorDialog::launch(safeThis->processor_, 0, 2, safeThis.getComponent(), [safeThis]() {
                    if (safeThis) {
                        safeThis->refreshInspector();
                        safeThis->canvasArea_.repaint();
                        if (safeThis->onSceneChanged) safeThis->onSceneChanged();
                    }
                });
            else if (r == 22) { safeThis->gizmo_.setMode(SceneTransformGizmo::Mode::Translate); safeThis->canvasArea_.repaint(); }
            else if (r == 23) { safeThis->gizmo_.setMode(SceneTransformGizmo::Mode::Rotate); safeThis->canvasArea_.repaint(); }
            else if (r == 24) { safeThis->gizmo_.setMode(SceneTransformGizmo::Mode::Scale); safeThis->canvasArea_.repaint(); }
        });
    };
    addAndMakeVisible(addMoreBtn_);

    resolutionCombo_.addItem("480x300", 1);
    resolutionCombo_.addItem("640x400", 2);
    resolutionCombo_.addItem("900x360", 3);
    resolutionCombo_.addItem("900x540", 4);
    resolutionCombo_.addItem("920x520", 5);
    resolutionCombo_.addItem("1280x720", 6);
    resolutionCombo_.addItem("Custom...", 7);
    resolutionCombo_.setSelectedId(5, juce::dontSendNotification);
    resolutionCombo_.onChange = [this]() {
        if (updatingInspector_) return;
        if (resolutionCombo_.getSelectedId() == 7) {
            promptCustomResolution();
            return;
        }
        static constexpr float kResW[] = {480, 640, 900, 900, 920, 1280};
        static constexpr float kResH[] = {300, 400, 360, 540, 520, 720};
        const int idx = resolutionCombo_.getSelectedId() - 1;
        if (idx >= 0 && idx < 6) {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.commitHistoryCheckpoint("Resize Front Panel");
            doc.scene().width = kResW[idx];
            doc.scene().height = kResH[idx];
        }
        canvasArea_.repaint();
        if (onSceneChanged) onSceneChanged();
    };
    addAndMakeVisible(resolutionCombo_);

    panelLockBtn_.setClickingTogglesState(true);
    panelLockBtn_.setTooltip("Panel Layout Lock (Ctrl+Click)");
    panelLockBtn_.onClick = [this]() {
        const bool locked = panelLockBtn_.getToggleState();
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().scene().panelLocked = locked;
        }
        panelLockBtn_.setColour(juce::TextButton::buttonColourId,
            juce::Colour(locked ? 0xff78350fu : 0xff21262du));
        if (locked && !lockedPerformView_) {
            lockedPerformView_ = std::make_unique<runtime::ScenePerformComponent>(processor_);
            addChildComponent(*lockedPerformView_);
        }
        if (lockedPerformView_) {
            lockedPerformView_->setBounds(canvasArea_.getBounds());
            lockedPerformView_->setVisible(locked);
        }
        canvasArea_.repaint();
    };
    addAndMakeVisible(panelLockBtn_);

    gridInFrontToggle_.setTooltip("Draw Grid in Front of Widgets");
    gridInFrontToggle_.onClick = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().gridInFront = gridInFrontToggle_.getToggleState();
        canvasArea_.repaint();
    };
    addAndMakeVisible(gridInFrontToggle_);

    smartGuidesToggle_.setToggleState(true, juce::dontSendNotification);
    smartGuidesToggle_.setTooltip("Enable Smart Pink Alignment Guides");
    smartGuidesToggle_.onClick = [this]() {
        if (!smartGuidesToggle_.getToggleState()) {
            pinkGuidesX_.clear();
            pinkGuidesY_.clear();
            canvasArea_.repaint();
        }
    };
    addAndMakeVisible(smartGuidesToggle_);

    cableAlphaSlider_.setRange(0.1, 1.0, 0.05);
    cableAlphaSlider_.setValue(0.72, juce::dontSendNotification);
    cableAlphaSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    cableAlphaSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    cableAlphaSlider_.setTooltip("Front Panel Cable Opacity");
    cableAlphaSlider_.onValueChange = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().cableAlpha = static_cast<float>(cableAlphaSlider_.getValue());
        canvasArea_.repaint();
    };
    addAndMakeVisible(cableAlphaSlider_);

    alignBtn_.setTooltip("Align / Distribute / Group Selected Widgets");
    alignBtn_.onClick = [this]() {
        juce::PopupMenu m;
        const bool multi = selectedWidgetIds_.size() >= 2;
        using A = model::PatchDocument::AlignMode;
        m.addItem(1, "Align Left", multi);
        m.addItem(2, "Align Right", multi);
        m.addItem(3, "Align Top", multi);
        m.addItem(4, "Align Bottom", multi);
        m.addItem(8, "Align Center X", multi);
        m.addItem(9, "Align Center Y", multi);
        m.addItem(5, "Distribute Horizontally", selectedWidgetIds_.size() >= 3);
        m.addItem(6, "Distribute Vertically", selectedWidgetIds_.size() >= 3);
        m.addItem(10, "Distribute H + Align Top", selectedWidgetIds_.size() >= 3);
        m.addItem(11, "Distribute V + Align Left", selectedWidgetIds_.size() >= 3);
        m.addSeparator();
        m.addItem(7, "Group Selected in Layer Folder (Ctrl+G)", !selectedWidgetIds_.empty() || selectedWidgetId_ != 0);
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&alignBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            std::vector<uint64_t> ids(safeThis->selectedWidgetIds_.begin(), safeThis->selectedWidgetIds_.end());
            if (ids.empty() && safeThis->selectedWidgetId_ != 0) ids.push_back(safeThis->selectedWidgetId_);
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->processor_.patchDocument();
                if (r == 1) doc.alignSelectedSceneWidgets(ids, A::Left, true);
                else if (r == 2) doc.alignSelectedSceneWidgets(ids, A::Right, true);
                else if (r == 3) doc.alignSelectedSceneWidgets(ids, A::Top, true);
                else if (r == 4) doc.alignSelectedSceneWidgets(ids, A::Bottom, true);
                else if (r == 5) doc.alignSelectedSceneWidgets(ids, A::DistributeH, true);
                else if (r == 6) doc.alignSelectedSceneWidgets(ids, A::DistributeV, true);
                else if (r == 7) doc.groupSelectedSceneWidgets(ids, "Panel Group", true);
                else if (r == 8) doc.alignSelectedSceneWidgets(ids, A::CenterX, true);
                else if (r == 9) doc.alignSelectedSceneWidgets(ids, A::CenterY, true);
                else if (r == 10) doc.alignSelectedSceneWidgets(ids, A::DistributeHTop, true);
                else if (r == 11) doc.alignSelectedSceneWidgets(ids, A::DistributeVLeft, true);
            }
            if (safeThis->layersPalette_) safeThis->layersPalette_->refreshList();
            safeThis->canvasArea_.repaint();
        });
    };
    addAndMakeVisible(alignBtn_);

    stateCaptureBtn_.setTooltip("Capture Front Panel State Snapshot");
    stateCaptureBtn_.onClick = [this]() {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.captureStatesSnapshot("State " + std::to_string(doc.scene().states.size() + 1), true);
        }
        if (onSceneChanged) onSceneChanged();
    };
    addAndMakeVisible(stateCaptureBtn_);

    lookMenuBtn_.setTooltip("Save or Load .pluglook Bundle, .plugui Prefabs & Perform Bar");
    lookMenuBtn_.onClick = [this]() {
        bool utilBarOn = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            utilBarOn = processor_.patchDocument().scene().showPerformUtilityBar;
        }
        const bool hasSel = !selectedWidgetIds_.empty() || selectedWidgetId_ != 0;
        juce::PopupMenu m;
        m.addItem(1, "Save Front Panel (.pluglook)...");
        m.addItem(2, "Load Front Panel (.pluglook)...");
        m.addSeparator();
        m.addItem(3, "Save Selected Widgets as Prefab (.plugui)...", hasSel);
        m.addItem(4, "Insert UI Prefab (.plugui)...");
        m.addSeparator();
        m.addItem(5, "Show Perform Utility Bar (A/B, Undo, Mod, Scope)", true, utilBarOn);
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&lookMenuBtn_), [safeThis](int r) {
            if (!safeThis) return;
            if (r == 1) {
                safeThis->lookChooser_ = std::make_unique<juce::FileChooser>("Save .pluglook Bundle", juce::File(), "*.pluglook");
                safeThis->lookChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
                    const auto f = fc.getResult();
                    if (f == juce::File{}) return;
                    nlohmann::json j;
                    {
                        std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                        j = safeThis->processor_.patchDocument().exportLookBundleJson();
                    }
                    f.replaceWithText(j.dump(2));
                });
            } else if (r == 2) {
                safeThis->lookChooser_ = std::make_unique<juce::FileChooser>("Load .pluglook Bundle", juce::File(), "*.pluglook");
                safeThis->lookChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
                    const auto f = fc.getResult();
                    if (!f.existsAsFile()) return;
                    const auto j = nlohmann::json::parse(f.loadFileAsString().toStdString(), nullptr, false);
                    if (!j.is_object()) return;
                    {
                        std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                        safeThis->processor_.patchDocument().applyLookBundleJson(j, true);
                    }
                    safeThis->refreshInspector();
                    safeThis->canvasArea_.repaint();
                });
            } else if (r == 3) {
                safeThis->lookChooser_ = std::make_unique<juce::FileChooser>("Save UI Prefab (.plugui)", juce::File(), "*.plugui");
                safeThis->lookChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
                    auto f = fc.getResult();
                    if (f == juce::File{}) return;
                    if (!f.hasFileExtension(".plugui"))
                        f = f.withFileExtension(".plugui");
                    (void)safeThis->saveSelectionAsUiPrefab(std::filesystem::path(f.getFullPathName().toStdString()));
                });
            } else if (r == 4) {
                safeThis->lookChooser_ = std::make_unique<juce::FileChooser>("Insert UI Prefab (.plugui)", juce::File(), "*.plugui");
                safeThis->lookChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
                    const auto f = fc.getResult();
                    if (!f.existsAsFile()) return;
                    (void)safeThis->insertUiPrefab(std::filesystem::path(f.getFullPathName().toStdString()));
                });
            } else if (r == 5) {
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    auto& sc = safeThis->processor_.patchDocument().scene();
                    sc.showPerformUtilityBar = !sc.showPerformUtilityBar;
                }
                safeThis->canvasArea_.repaint();
                if (safeThis->onSceneChanged) safeThis->onSceneChanged();
            }
        });
    };
    addAndMakeVisible(lookMenuBtn_);

    layersBtn_.setClickingTogglesState(true);
    layersBtn_.onClick = [this]() { showLayers_ = layersBtn_.getToggleState(); resized(); };
    addAndMakeVisible(layersBtn_);

    detachBtn_.setTooltip("Detach Front Panel into Floating Window (Stay on Top + Inspector)");
    detachBtn_.onClick = [this]() { if (onRequestDetachPanel) onRequestDetachPanel(); };
    addAndMakeVisible(detachBtn_);

    toolbarCollapseBtn_.setTooltip("Collapse / Expand Front Panel Toolbar");
    toolbarCollapseBtn_.onClick = [this]() {
        toolbarCollapsed_ = !toolbarCollapsed_;
        toolbarCollapseBtn_.setButtonText(toolbarCollapsed_ ? "v" : "^");
        resized();
        repaint();
    };
    addAndMakeVisible(toolbarCollapseBtn_);

    layoutModeBtn_.setTooltip("Edit Widget Positions & Parameter Bindings");
    layoutModeBtn_.onClick = [this]() { setLookStudioActive(false); };
    addAndMakeVisible(layoutModeBtn_);

    lookStudioModeBtn_.setTooltip("Look & Shader Studio: .pluglook v2 Browser, Tokens, Custom Fonts & Live GLSL");
    lookStudioModeBtn_.onClick = [this]() { setLookStudioActive(true); };
    addAndMakeVisible(lookStudioModeBtn_);

    styleMenuBtn(webUiModeBtn_, 0xff1e242eu, 0xffc9d1d9u);
    webUiModeBtn_.setTooltip("WebView2 HTML/CSS/JS Front Panel Editor + Starter Templates");
    webUiModeBtn_.onClick = [this]() { setWebUiActive(true); };
    addAndMakeVisible(webUiModeBtn_);

    zoomFitBtn_.setTooltip("Fit Front Panel to View");
    zoomFitBtn_.onClick = [this]() { resetPanelViewToFit(); };
    addAndMakeVisible(zoomFitBtn_);

    zoom100Btn_.setTooltip("Zoom Front Panel to 100%");
    zoom100Btn_.onClick = [this]() { setPanelZoom(1.0f); };
    addAndMakeVisible(zoom100Btn_);

    row1OverflowBtn_.setTooltip("More Scene Controls & Actions");
    row1OverflowBtn_.onClick = [this]() {
        juce::PopupMenu m;
        struct Item { const char* name; juce::Button* btn; };
        const Item items[] = {
            {"+ Controls...", &addControlsMenuBtn_},
            {"+ Displays...", &addDisplaysMenuBtn_},
            {"+ Layout...", &addLayoutMenuBtn_},
            {"Align...", &alignBtn_},
            {"Grid & Snap...", &gridMenuBtn_},
            {"Canvas...", &canvasMenuBtn_},
        };
        for (int i = 0; i < static_cast<int>(std::size(items)); ++i) {
            if (!items[i].btn->isVisible())
                m.addItem(i + 1, items[i].name);
        }
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&row1OverflowBtn_), [safeThis, items](int r) {
            if (safeThis && r >= 1 && r <= static_cast<int>(std::size(items)))
                items[r - 1].btn->triggerClick();
        });
    };
    addChildComponent(row1OverflowBtn_);

    row2OverflowBtn_.setTooltip("More Look, Background & Shader Controls");
    row2OverflowBtn_.onClick = [this]() {
        juce::PopupMenu m;
        if (!lookBgMenuBtn_.isVisible()) m.addItem(1, "Look, .pluglook & Background...");
        m.addItem(2, "Open GLSL Shader Editor...");
        m.addItem(3, "GPU Shaders Enabled", true, gpuToggle_.getToggleState());
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&row2OverflowBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->lookBgMenuBtn_.triggerClick();
            else if (r == 2) safeThis->editGlslBtn_.triggerClick();
            else if (r == 3) safeThis->gpuToggle_.triggerClick();
        });
    };
    addChildComponent(row2OverflowBtn_);

    bgImageBtn_.setTooltip("Choose Panel Background Image (PNG/JPG/WebP)");
    bgImageBtn_.onClick = [this]() { pickBackgroundImage(); };
    addAndMakeVisible(bgImageBtn_);

    bgModeCombo_.addItem("BG: Fill", 1);
    bgModeCombo_.addItem("BG: Fit", 2);
    bgModeCombo_.addItem("BG: Stretch", 3);
    bgModeCombo_.addItem("BG: Tile", 4);
    bgModeCombo_.setSelectedId(1, juce::dontSendNotification);
    bgModeCombo_.onChange = [this]() {
        if (updatingInspector_) return;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().backgroundImageMode = std::max(0, bgModeCombo_.getSelectedId() - 1);
        canvasArea_.repaint();
    };
    addAndMakeVisible(bgModeCombo_);

    layersPalette_ = std::make_unique<LayersPaletteComponent>(processor_);
    layersPalette_->onSelectWidget = [this](uint64_t wid) {
        selectedWidgetId_ = wid;
        selectedWidgetIds_.clear();
        if (wid != 0) selectedWidgetIds_.insert(wid);
        notifySelectionChanged();
        refreshInspector();
        canvasArea_.repaint();
    };
    layersPalette_->onMultiSelectWidgets = [this](const std::vector<uint64_t>& ids) {
        selectedWidgetIds_.clear();
        for (uint64_t id : ids) selectedWidgetIds_.insert(id);
        selectedWidgetId_ = ids.empty() ? 0 : ids.back();
        notifySelectionChanged();
        refreshInspector();
        canvasArea_.repaint();
    };
    layersPalette_->onMinimizeToggled = [this]() { resized(); };
    layersPalette_->onSceneMutated = [this]() { canvasArea_.repaint(); if (onSceneChanged) onSceneChanged(); };
    addChildComponent(*layersPalette_);

    setWantsKeyboardFocus(true);

    deleteWidgetBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff4c1d24));
    deleteWidgetBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    deleteWidgetBtn_.onClick = [this]() { deleteSelectedWidgets(); };
    addAndMakeVisible(deleteWidgetBtn_);

    snapToggle_.setToggleState(true, juce::dontSendNotification);
    snapToggle_.onClick = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().snapToGrid = snapToggle_.getToggleState();
    };
    addAndMakeVisible(snapToggle_);

    skinCombo_.addItem("Skin: Obsidian Cyan", 1);
    skinCombo_.addItem("Skin: Rhythm 808 Analog", 2);
    skinCombo_.addItem("Skin: Nacre Pearl", 3);
    skinCombo_.addItem("Skin: Glass Light", 4);
    skinCombo_.addItem("Skin: Radio Deep Navy", 5);
    skinCombo_.onChange = [this]() {
        if (updatingInspector_) return;
        const int idx = skinCombo_.getSelectedId() - 1;
        if (idx < 0 || idx > 4) return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.commitHistoryCheckpoint();
            auto& sc = doc.scene();
            sc.skin = static_cast<model::SceneSkinPreset>(idx);
            if (sc.skin == model::SceneSkinPreset::Rhythm808Analog) {
                sc.backgroundColor = 0xff1e201du; sc.accentColor = 0xffe07b42u; sc.shaderPresetId = "808_heat";
            } else if (sc.skin == model::SceneSkinPreset::NacrePearl) {
                sc.backgroundColor = 0xff354544u; sc.accentColor = 0xffa7d5cbu; sc.shaderPresetId = "nacre_pearl";
            } else if (sc.skin == model::SceneSkinPreset::GlassLight) {
                sc.backgroundColor = 0xffd9e5e9u; sc.accentColor = 0xff0d9488u; sc.shaderPresetId = "frost_crystal_glass";
            } else if (sc.skin == model::SceneSkinPreset::RadioDeepNavy) {
                sc.backgroundColor = 0xff0a1724u; sc.accentColor = 0xff38bdf8u; sc.shaderPresetId = "aurora_ribbon";
            } else {
                sc.backgroundColor = 0xff0d1117u; sc.accentColor = 0xff38bdf8u; sc.shaderPresetId = "obsidian_grid";
            }
        }
        refreshInspector();
        canvasArea_.repaint();
        if (onSceneChanged) onSceneChanged();
    };
    addAndMakeVisible(skinCombo_);

    const auto& shCat = runtime::ShaderPresets::catalog();
    for (int i = 0; i < static_cast<int>(shCat.size()); ++i)
        shaderCombo_.addItem("Shader: " + juce::String(shCat[static_cast<size_t>(i)].name), i + 1);
    shaderCombo_.addItem("Shader: Custom GLSL", static_cast<int>(shCat.size()) + 1);
    shaderCombo_.onChange = [this]() {
        if (updatingInspector_) return;
        const int idx = shaderCombo_.getSelectedId() - 1;
        const auto& cat = runtime::ShaderPresets::catalog();
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& sc = processor_.patchDocument().scene();
        if (idx >= 0 && static_cast<size_t>(idx) < cat.size())
            sc.shaderPresetId = cat[static_cast<size_t>(idx)].id;
        else
            sc.shaderPresetId = "custom";
        canvasArea_.repaint();
    };
    addAndMakeVisible(shaderCombo_);

    editGlslBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    editGlslBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff22d3ee));
    editGlslBtn_.onClick = [this]() {
        juce::Component::SafePointer<SceneEditComponent> safeThis(this);
        SceneShaderEditorDialog::launch(processor_, this, [safeThis]() {
            if (!safeThis) return;
            safeThis->refreshInspector();
            safeThis->canvasArea_.repaint();
            if (safeThis->onSceneChanged) safeThis->onSceneChanged();
        });
    };
    addAndMakeVisible(editGlslBtn_);

    gpuToggle_.setToggleState(true, juce::dontSendNotification);
    gpuToggle_.onClick = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().gpuShaderEnabled = gpuToggle_.getToggleState();
        canvasArea_.repaint();
    };
    addAndMakeVisible(gpuToggle_);

    inspectorHeader_.setText("Widget Inspector", juce::dontSendNotification);
    inspectorHeader_.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    inspectorHeader_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8));
    addAndMakeVisible(inspectorHeader_);

    inspectorViewport_.setViewedComponent(&inspectorContent_, false);
    inspectorViewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(inspectorViewport_);

    auto styleEditor = [this](juce::TextEditor& ed, const juce::String& placeholder) {
        ed.setTextToShowWhenEmpty(placeholder, juce::Colour(0xff6e7681));
        ed.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0d1117));
        ed.setColour(juce::TextEditor::textColourId, juce::Colours::white);
        ed.onTextChange = [this]() { applyInspectorChanges(); };
        inspectorContent_.addAndMakeVisible(ed);
    };
    styleEditor(labelEdit_, "Widget Label");
    styleEditor(tooltipEdit_, "Hover Tooltip");
    styleEditor(posXEdit_, "X");
    styleEditor(posYEdit_, "Y");
    styleEditor(posWEdit_, "W");
    styleEditor(posHEdit_, "H");
    styleEditor(exposedIdEdit_, "Export Param ID");
    styleEditor(stereoGroupEdit_, "Stereo Pair Group (e.g. Ch1)");
    styleEditor(prefixEdit_, "Prefix (e.g. +)");
    styleEditor(suffixEdit_, "Suffix (e.g. dB)");
    styleEditor(filmstripFramesEdit_, "Filmstrip Frames (e.g. 64)");

    shapeTypeCombo_.addItem("Shape: Rounded Rect", 1);
    shapeTypeCombo_.addItem("Shape: Ellipse", 2);
    shapeTypeCombo_.addItem("Shape: Triangle", 3);
    shapeTypeCombo_.addItem("Shape: Arc", 4);
    shapeTypeCombo_.addItem("Shape: Line", 5);
    shapeTypeCombo_.addItem("Shape: Polygon", 6);
    shapeTypeCombo_.setSelectedId(1, juce::dontSendNotification);
    shapeTypeCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(shapeTypeCombo_);

    pickImageBtn_.setTooltip("Pick Image / Filmstrip PNG for Image, FilmStrip or Pad widget");
    pickImageBtn_.onClick = [this]() { pickWidgetImage(); };
    inspectorContent_.addAndMakeVisible(pickImageBtn_);

    modRingToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(theme::kTextPrimary));
    modRingToggle_.onClick = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(modRingToggle_);

    relDepthToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(theme::kTextPrimary));
    relDepthToggle_.onClick = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(relDepthToggle_);

    responsiveLayoutToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(theme::kTextPrimary));
    responsiveLayoutToggle_.setTooltip("Expand the scene canvas to fill the resized window instead of letterboxing");
    responsiveLayoutToggle_.onClick = [this]() {
        if (updatingInspector_) return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.commitHistoryCheckpoint("Toggle Responsive Resize");
            doc.scene().responsiveLayout = responsiveLayoutToggle_.getToggleState();
        }
        canvasArea_.repaint();
    };
    inspectorContent_.addAndMakeVisible(responsiveLayoutToggle_);

    auto setupAnchorToggle = [this](juce::ToggleButton& btn, const char* tip) {
        btn.setColour(juce::ToggleButton::textColourId, juce::Colour(theme::kTextPrimary));
        btn.setTooltip(tip);
        btn.onClick = [this]() { applyInspectorChanges(); };
        inspectorContent_.addAndMakeVisible(btn);
    };
    setupAnchorToggle(anchorLeftToggle_, "Anchor Left (pair with Right to stretch horizontally)");
    setupAnchorToggle(anchorRightToggle_, "Anchor Right (pin to right edge or stretch horizontally)");
    setupAnchorToggle(anchorTopToggle_, "Anchor Top (pair with Bottom to stretch vertically)");
    setupAnchorToggle(anchorBottomToggle_, "Anchor Bottom (pin to bottom edge or stretch vertically)");

    targetParamCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(targetParamCombo_);

    dawSlotCombo_.addItem("DAW Slot: Unmapped", 1);
    for (int i = 0; i < static_cast<int>(core::kMaxStudioDawParameters); ++i)
        dawSlotCombo_.addItem("Slot " + juce::String(i + 1).paddedLeft('0', 3), i + 2);
    dawSlotCombo_.setSelectedId(1, juce::dontSendNotification);
    dawSlotCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(dawSlotCombo_);

    appearanceCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(appearanceCombo_);

    tabGroupCombo_.addItem("Tabs: Always Visible", 1);
    for (int g = 0; g < 4; ++g)
        tabGroupCombo_.addItem("Tabs: Rack Group " + juce::String(g + 1), g + 2);
    tabGroupCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(tabGroupCombo_);

    for (int p = 0; p < 4; ++p)
        tabPageCombo_.addItem("Tab Page " + juce::String(p + 1), p + 1);
    tabPageCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(tabPageCombo_);

    styleEditor(tabLabelsEdit_, "Tab Names (A|B|C)");

    for (int i = 0; i < 5; ++i) {
        accentButtons_[i].setColour(juce::TextButton::buttonColourId, juce::Colour(paletteColors_[i]));
        accentButtons_[i].onClick = [this, i]() {
            if (selectedWidgetId_ == 0 && selectedWidgetIds_.empty()) return;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& sc = processor_.patchDocument().scene();
                if (selectedWidgetIds_.size() > 1) {
                    processor_.patchDocument().commitHistoryCheckpoint("Batch Accent Color");
                    for (uint64_t wid : selectedWidgetIds_)
                        if (auto* w = sc.findWidget(wid)) w->accentColor = paletteColors_[i];
                } else if (auto* w = sc.findWidget(selectedWidgetId_)) {
                    w->accentColor = paletteColors_[i];
                }
            }
            canvasArea_.repaint();
        };
        inspectorContent_.addAndMakeVisible(accentButtons_[i]);
    }

    bgGradientEndCombo_.addItemList({"BG Grad: Flat", "Grad: Deep Cyan", "Grad: Violet", "Grad: Emerald", "Grad: Amber", "Grad: Midnight"}, 1);
    bgGradientEndCombo_.setSelectedId(1, juce::dontSendNotification);
    bgGradientEndCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(bgGradientEndCombo_);

    audioReactiveCombo_.addItemList({"FX React: Off", "React: Glow", "React: Accent", "React: Scale"}, 1);
    audioReactiveCombo_.setSelectedId(1, juce::dontSendNotification);
    audioReactiveCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(audioReactiveCombo_);

    rackInspector_.setOnChange([this]() { applyInspectorChanges(); });
    inspectorContent_.addChildComponent(rackInspector_);

    widgetStyleCombo_.addItemList({
        "(Inherit Scene Style)", "ceramic_3d", "segmented_bar", "hairline", "fader_cap",
        "pill_switch", "pixel_btn", "frosted_scale", "pixel_flat", "mini_scale",
        "needle_vu", "seg_led", "minimal", "brushed_cap", "hardware_dial",
        "led_ring_dotted", "luminous_arc", "chrome_conical", "metal_toggle",
        "beveled_3d", "crt_bezel"
    }, 1);
    widgetStyleCombo_.setSelectedId(1, juce::dontSendNotification);
    widgetStyleCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(widgetStyleCombo_);

    styleEditor(itemsListEdit_, "Items List (Cmaj9|Am9|Fmaj9|Dm7)");
    styleEditor(shaderPresetEdit_, "Inset Shader Preset ID");
    styleEditor(stepCountEdit_, "Steps (16)");
    styleEditor(ringCountEdit_, "Rings (6)");
    styleEditor(stepperFormatEdit_, "Stepper Format (< {val} >)");
    pickParamCombo_.onChange = [this]() { applyInspectorChanges(); };
    inspectorContent_.addAndMakeVisible(pickParamCombo_);
    for (int i = 0; i < 5; ++i) {
        bgButtons_[i].setColour(juce::TextButton::buttonColourId, juce::Colour(bgPaletteColors_[i]));
        bgButtons_[i].setTooltip("Widget Background Color");
        bgButtons_[i].onClick = [this, i]() {
            if (selectedWidgetId_ == 0) return;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                if (auto* w = processor_.patchDocument().scene().findWidget(selectedWidgetId_))
                    w->bgColor = bgPaletteColors_[i];
            }
            canvasArea_.repaint();
        };
        inspectorContent_.addAndMakeVisible(bgButtons_[i]);
    }

    lookStudioPanel_ = std::make_unique<SceneLookStudioPanel>(processor_);
    lookStudioPanel_->onLookChanged = [this]() {
        refreshInspector(false);
        canvasArea_.repaint();
        if (onSceneChanged) onSceneChanged();
    };
    addChildComponent(*lookStudioPanel_);

    webUiPanel_ = std::make_unique<SceneWebUiEditorPanel>(processor_);
    webUiPanel_->onWebUiChanged = [this]() {
        refreshInspector(false);
        canvasArea_.repaint();
        if (onSceneChanged) onSceneChanged();
    };
    addChildComponent(*webUiPanel_);

    setLookStudioActive(false);
    refreshInspector();
    startTimerHz(30);
}

void SceneEditComponent::setUserLooksDirectory(std::filesystem::path dir)
{
    if (lookStudioPanel_)
        lookStudioPanel_->setUserLooksDirectory(std::move(dir));
}

static void applyModeTabStyle(juce::TextButton& b, bool active, uint32_t activeFg)
{
    b.setColour(juce::TextButton::buttonColourId, juce::Colour(active ? 0xff103d52u : 0xff1e242eu));
    b.setColour(juce::TextButton::textColourOffId, juce::Colour(active ? activeFg : 0xff9ca3afu));
}

void SceneEditComponent::setLookStudioActive(bool active)
{
    lookStudioMode_ = active;
    if (active) webUiMode_ = false;
    applyModeTabStyle(layoutModeBtn_, !lookStudioMode_ && !webUiMode_, 0xff38bdf8u);
    applyModeTabStyle(lookStudioModeBtn_, lookStudioMode_, 0xff22d3eeu);
    applyModeTabStyle(webUiModeBtn_, webUiMode_, 0xff22d3eeu);
    if (lookStudioMode_ && lookStudioPanel_)
        lookStudioPanel_->refreshFromScene();
    resized();
    repaint();
}

void SceneEditComponent::setWebUiActive(bool active)
{
    webUiMode_ = active;
    if (active) lookStudioMode_ = false;
    applyModeTabStyle(layoutModeBtn_, !lookStudioMode_ && !webUiMode_, 0xff38bdf8u);
    applyModeTabStyle(lookStudioModeBtn_, lookStudioMode_, 0xff22d3eeu);
    applyModeTabStyle(webUiModeBtn_, webUiMode_, 0xff22d3eeu);
    if (webUiMode_ && webUiPanel_)
        webUiPanel_->refreshFromScene();
    resized();
    repaint();
}

SceneEditComponent::~SceneEditComponent()
{
    stopTimer();
}

void SceneEditComponent::populateParamChoices()
{
    paramChoices_.clear();
    targetParamCombo_.clear(juce::dontSendNotification);
    targetParamCombo_.addItem("(Unbound)", 1);
    pickParamCombo_.clear(juce::dontSendNotification);
    pickParamCombo_.addItem("3D Pick Target: None", 1);

    std::function<void(const model::PatchDocument&, const std::string&)> collectDocs;
    collectDocs = [&](const model::PatchDocument& d, const std::string& prefix) {
        for (const auto& n : d.nodes()) {
            if (n.processor) {
                for (const auto& p : n.processor->getParameters()) {
                    ParamChoice pc;
                    pc.nodeId = n.id;
                    pc.paramName = p.id;
                    pc.displayLabel = prefix + n.label + " -> " + p.displayName;
                    pc.minVal = p.minValue;
                    pc.maxVal = p.maxValue;
                    pc.defVal = p.defaultValue;
                    pc.skew = p.skew;
                    pc.unit = p.unit;
                    paramChoices_.push_back(std::move(pc));
                    targetParamCombo_.addItem(paramChoices_.back().displayLabel, static_cast<int>(paramChoices_.size()) + 1);
                    pickParamCombo_.addItem("Pick: " + paramChoices_.back().displayLabel, static_cast<int>(paramChoices_.size()) + 1);
                }
            }
            if (n.subgraph)
                collectDocs(*n.subgraph, prefix + n.label + "/");
        }
    };

    collectDocs(processor_.patchDocument(), "");

    appearanceNodeIds_.clear();
    appearanceCombo_.clear(juce::dontSendNotification);
    appearanceCombo_.addItem("Appearance: Static", 1);
    for (const auto& n : processor_.patchDocument().nodes()) {
        if (n.typeId == "ui.colour" || n.typeId == "ui.box_shadow" || n.typeId == "ui.shape"
            || n.typeId == "ui.appearance_changer" || n.typeId == "ui.widget_text")
        {
            appearanceNodeIds_.push_back(n.id);
            appearanceCombo_.addItem("UI: " + n.label, static_cast<int>(appearanceNodeIds_.size()) + 1);
        }
    }
}

void SceneEditComponent::refreshInspector(bool syncLookStudio)
{
    updatingInspector_ = true;
    std::unique_lock<std::mutex> lock(processor_.modelMutex());
    populateParamChoices();

    const auto& sc = processor_.patchDocument().scene();
    skinCombo_.setSelectedId(static_cast<int>(sc.skin) + 1, juce::dontSendNotification);
    gpuToggle_.setToggleState(sc.gpuShaderEnabled, juce::dontSendNotification);
    gridInFrontToggle_.setToggleState(sc.gridInFront, juce::dontSendNotification);
    const bool isPanelLocked = sc.panelLocked;
    panelLockBtn_.setToggleState(isPanelLocked, juce::dontSendNotification);
    panelLockBtn_.setColour(juce::TextButton::buttonColourId,
        juce::Colour(isPanelLocked ? 0xff78350fu : 0xff21262du));
    auto syncLockedPerform = [this, isPanelLocked]() {
        if (isPanelLocked && !lockedPerformView_) {
            lockedPerformView_ = std::make_unique<runtime::ScenePerformComponent>(processor_);
            addChildComponent(*lockedPerformView_);
        }
        if (lockedPerformView_) {
            lockedPerformView_->setBounds(canvasArea_.getBounds());
            lockedPerformView_->setVisible(isPanelLocked);
        }
    };
    cableAlphaSlider_.setValue(sc.cableAlpha, juce::dontSendNotification);
    bgModeCombo_.setSelectedId(std::clamp(sc.backgroundImageMode, 0, 3) + 1, juce::dontSendNotification);
    loadCachedBgImage(sc.backgroundImagePath, sc.backgroundImageDataBase64);
    const auto& shCat = runtime::ShaderPresets::catalog();
    int shId = static_cast<int>(shCat.size()) + 1;
    for (int i = 0; i < static_cast<int>(shCat.size()); ++i) {
        if (shCat[static_cast<size_t>(i)].id == sc.shaderPresetId) { shId = i + 1; break; }
    }
    shaderCombo_.setSelectedId(shId, juce::dontSendNotification);

    const auto* w = sc.findWidget(selectedWidgetId_);
    if (!w) {
        labelEdit_.setText("", juce::dontSendNotification);
        tooltipEdit_.setText("", juce::dontSendNotification);
        posXEdit_.setText("", juce::dontSendNotification);
        posYEdit_.setText("", juce::dontSendNotification);
        posWEdit_.setText("", juce::dontSendNotification);
        posHEdit_.setText("", juce::dontSendNotification);
        exposedIdEdit_.setText("", juce::dontSendNotification);
        tabLabelsEdit_.setText("", juce::dontSendNotification);
        stereoGroupEdit_.setText("", juce::dontSendNotification);
        prefixEdit_.setText("", juce::dontSendNotification);
        suffixEdit_.setText("", juce::dontSendNotification);
        filmstripFramesEdit_.setText("", juce::dontSendNotification);
        shapeTypeCombo_.setSelectedId(1, juce::dontSendNotification);
        widgetStyleCombo_.setSelectedId(1, juce::dontSendNotification);
        itemsListEdit_.setText("", juce::dontSendNotification);
        shaderPresetEdit_.setText("", juce::dontSendNotification);
        stepCountEdit_.setText("", juce::dontSendNotification);
        ringCountEdit_.setText("", juce::dontSendNotification);
        stepperFormatEdit_.setText("", juce::dontSendNotification);
        pickParamCombo_.setSelectedId(1, juce::dontSendNotification);
        modRingToggle_.setToggleState(false, juce::dontSendNotification);
        relDepthToggle_.setToggleState(false, juce::dontSendNotification);
        responsiveLayoutToggle_.setToggleState(sc.responsiveLayout, juce::dontSendNotification);
        anchorLeftToggle_.setToggleState(true, juce::dontSendNotification);
        anchorRightToggle_.setToggleState(false, juce::dontSendNotification);
        anchorTopToggle_.setToggleState(true, juce::dontSendNotification);
        anchorBottomToggle_.setToggleState(false, juce::dontSendNotification);
        targetParamCombo_.setSelectedId(1, juce::dontSendNotification);
        dawSlotCombo_.setSelectedId(1, juce::dontSendNotification);
        appearanceCombo_.setSelectedId(1, juce::dontSendNotification);
        tabGroupCombo_.setSelectedId(1, juce::dontSendNotification);
        tabPageCombo_.setSelectedId(1, juce::dontSendNotification);
        rackInspector_.setVisible(false);
        updatingInspector_ = false;
        lock.unlock();
        syncLockedPerform();
        if (syncLookStudio && lookStudioMode_ && lookStudioPanel_) lookStudioPanel_->refreshFromScene();
        resized();
        return;
    }

    labelEdit_.setText(w->label, juce::dontSendNotification);
    tooltipEdit_.setText(w->tooltip, juce::dontSendNotification);
    posXEdit_.setText(juce::String(w->x, 0), juce::dontSendNotification);
    posYEdit_.setText(juce::String(w->y, 0), juce::dontSendNotification);
    posWEdit_.setText(juce::String(w->w, 0), juce::dontSendNotification);
    posHEdit_.setText(juce::String(w->h, 0), juce::dontSendNotification);
    exposedIdEdit_.setText(w->binding.exposedParamId, juce::dontSendNotification);
    tabLabelsEdit_.setText(w->tabLabels, juce::dontSendNotification);
    stereoGroupEdit_.setText(w->stereoPairGroup, juce::dontSendNotification);
    prefixEdit_.setText(w->binding.prefix, juce::dontSendNotification);
    suffixEdit_.setText(w->binding.suffix, juce::dontSendNotification);
    filmstripFramesEdit_.setText(juce::String(w->filmstripFrames), juce::dontSendNotification);
    shapeTypeCombo_.setSelectedId(std::clamp(w->shapeType, 0, 5) + 1, juce::dontSendNotification);
    if (w->widgetStyle.empty()) {
        widgetStyleCombo_.setSelectedId(1, juce::dontSendNotification);
    } else {
        int wsId = 1;
        for (int i = 1; i < widgetStyleCombo_.getNumItems(); ++i) {
            if (widgetStyleCombo_.getItemText(i).toStdString() == w->widgetStyle) { wsId = i + 1; break; }
        }
        widgetStyleCombo_.setSelectedId(wsId, juce::dontSendNotification);
    }
    itemsListEdit_.setText(w->itemsList, juce::dontSendNotification);
    shaderPresetEdit_.setText(w->shaderPresetId, juce::dontSendNotification);
    stepCountEdit_.setText(juce::String(w->stepCount), juce::dontSendNotification);
    ringCountEdit_.setText(juce::String(w->ringCount), juce::dontSendNotification);
    stepperFormatEdit_.setText(w->stepperFormat, juce::dontSendNotification);
    {
        static constexpr uint32_t kGradColors[6] = {0u, 0xff0d3b4cu, 0xff2b1e54u, 0xff0e3b2eu, 0xff4a2d0au, 0xff0a0e1au};
        int gSel = 1;
        for (int gi = 0; gi < 6; ++gi) { if (w->bgGradientEndColor == kGradColors[gi]) { gSel = gi + 1; break; } }
        bgGradientEndCombo_.setSelectedId(gSel, juce::dontSendNotification);
        int rSel = 1;
        if (w->audioReactiveTarget == "glow") rSel = 2;
        else if (w->audioReactiveTarget == "accent") rSel = 3;
        else if (w->audioReactiveTarget == "scale") rSel = 4;
        audioReactiveCombo_.setSelectedId(rSel, juce::dontSendNotification);
    }
    int pickId = 1;
    for (size_t i = 0; i < paramChoices_.size(); ++i) {
        if (paramChoices_[i].nodeId == w->pickParamNodeId && paramChoices_[i].paramName == w->pickParamName) {
            pickId = static_cast<int>(i) + 2;
            break;
        }
    }
    pickParamCombo_.setSelectedId(pickId, juce::dontSendNotification);
    modRingToggle_.setToggleState(w->modulationDisplay, juce::dontSendNotification);
    relDepthToggle_.setToggleState(w->knobRelativeDepth, juce::dontSendNotification);
    responsiveLayoutToggle_.setToggleState(sc.responsiveLayout, juce::dontSendNotification);
    anchorLeftToggle_.setToggleState(w->anchorLeft, juce::dontSendNotification);
    anchorRightToggle_.setToggleState(w->anchorRight, juce::dontSendNotification);
    anchorTopToggle_.setToggleState(w->anchorTop, juce::dontSendNotification);
    anchorBottomToggle_.setToggleState(w->anchorBottom, juce::dontSendNotification);
    tabGroupCombo_.setSelectedId(w->tabGroupIndex >= 0 ? (w->tabGroupIndex + 2) : 1, juce::dontSendNotification);
    tabPageCombo_.setSelectedId(std::clamp(w->tabPageIndex, 0, 3) + 1, juce::dontSendNotification);

    int paramItemId = 1;
    for (size_t i = 0; i < paramChoices_.size(); ++i) {
        if (paramChoices_[i].nodeId == w->binding.targetNodeId
            && paramChoices_[i].paramName == w->binding.targetParamName)
        {
            paramItemId = static_cast<int>(i) + 2;
            break;
        }
    }
    targetParamCombo_.setSelectedId(paramItemId, juce::dontSendNotification);
    dawSlotCombo_.setSelectedId(w->binding.dawSlotIndex >= 0 ? (w->binding.dawSlotIndex + 2) : 1, juce::dontSendNotification);

    int appItemId = 1;
    for (size_t i = 0; i < appearanceNodeIds_.size(); ++i) {
        if (appearanceNodeIds_[i] == w->appearanceNodeId) {
            appItemId = static_cast<int>(i) + 2;
            break;
        }
    }
    appearanceCombo_.setSelectedId(appItemId, juce::dontSendNotification);
    if (w->kind == model::SceneWidgetKind::RackCanvas) {
        rackInspector_.loadFromState(w->rackState);
        rackInspector_.setVisible(true);
    } else {
        rackInspector_.setVisible(false);
    }
    updatingInspector_ = false;
    lock.unlock();
    syncLockedPerform();
    if (syncLookStudio && lookStudioMode_ && lookStudioPanel_) lookStudioPanel_->refreshFromScene();
    resized();
}

void SceneEditComponent::applyInspectorChanges()
{
    if (updatingInspector_ || selectedWidgetId_ == 0)
        return;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        auto* w = doc.scene().findWidget(selectedWidgetId_);
        if (!w)
            return;

        w->label = labelEdit_.getText().toStdString();
        w->tooltip = tooltipEdit_.getText().toStdString();
        if (posXEdit_.getText().isNotEmpty()) w->x = std::max(0.0f, posXEdit_.getText().getFloatValue());
        if (posYEdit_.getText().isNotEmpty()) w->y = std::max(0.0f, posYEdit_.getText().getFloatValue());
        if (posWEdit_.getText().isNotEmpty()) w->w = std::max(16.0f, posWEdit_.getText().getFloatValue());
        if (posHEdit_.getText().isNotEmpty()) w->h = std::max(16.0f, posHEdit_.getText().getFloatValue());
        w->binding.label = w->label;
        w->binding.exposedParamId = exposedIdEdit_.getText().toStdString();
        w->binding.prefix = prefixEdit_.getText().toStdString();
        w->binding.suffix = suffixEdit_.getText().toStdString();
        if (filmstripFramesEdit_.getText().isNotEmpty())
            w->filmstripFrames = std::clamp(filmstripFramesEdit_.getText().getIntValue(), 1, 512);
        w->shapeType = std::clamp(shapeTypeCombo_.getSelectedId() - 1, 0, 5);
        w->widgetStyle = (widgetStyleCombo_.getSelectedId() <= 1) ? std::string{} : widgetStyleCombo_.getText().toStdString();
        w->itemsList = itemsListEdit_.getText().toStdString();
        w->shaderPresetId = shaderPresetEdit_.getText().trim().toStdString();
        if (stepCountEdit_.getText().isNotEmpty())
            w->stepCount = std::clamp(stepCountEdit_.getText().getIntValue(), 4, 32);
        if (ringCountEdit_.getText().isNotEmpty())
            w->ringCount = std::clamp(ringCountEdit_.getText().getIntValue(), 1, 10);
        w->stepperFormat = stepperFormatEdit_.getText().toStdString();
        static constexpr uint32_t kGradColors[6] = {0u, 0xff0d3b4cu, 0xff2b1e54u, 0xff0e3b2eu, 0xff4a2d0au, 0xff0a0e1au};
        const uint32_t gradEnd = kGradColors[std::clamp(bgGradientEndCombo_.getSelectedId() - 1, 0, 5)];
        static constexpr const char* kReactTargets[4] = {"", "glow", "accent", "scale"};
        const std::string reactTarget = kReactTargets[std::clamp(audioReactiveCombo_.getSelectedId() - 1, 0, 3)];
        w->bgGradientEndColor = gradEnd;
        w->audioReactiveTarget = reactTarget;
        if (selectedWidgetIds_.size() > 1) {
            for (uint64_t wid : selectedWidgetIds_) {
                if (wid == selectedWidgetId_) continue;
                if (auto* mw = doc.scene().findWidget(wid)) {
                    mw->bgGradientEndColor = gradEnd;
                    mw->audioReactiveTarget = reactTarget;
                }
            }
        }
        {
            const int pIdx = pickParamCombo_.getSelectedId() - 2;
            if (pIdx >= 0 && pIdx < static_cast<int>(paramChoices_.size())) {
                w->pickParamNodeId = paramChoices_[static_cast<size_t>(pIdx)].nodeId;
                w->pickParamName = paramChoices_[static_cast<size_t>(pIdx)].paramName;
            } else {
                w->pickParamNodeId = 0;
                w->pickParamName.clear();
            }
        }
        w->modulationDisplay = modRingToggle_.getToggleState();
        w->knobRelativeDepth = relDepthToggle_.getToggleState();
        w->anchorLeft = anchorLeftToggle_.getToggleState();
        w->anchorRight = anchorRightToggle_.getToggleState();
        w->anchorTop = anchorTopToggle_.getToggleState();
        w->anchorBottom = anchorBottomToggle_.getToggleState();
        w->stereoPairGroup = stereoGroupEdit_.getText().trim().toStdString();
        w->binding.dawSlotIndex = dawSlotCombo_.getSelectedId() - 2;
        w->tabGroupIndex = tabGroupCombo_.getSelectedId() - 2;
        w->tabPageIndex = std::max(0, tabPageCombo_.getSelectedId() - 1);
        if (!tabLabelsEdit_.getText().isEmpty())
            w->tabLabels = tabLabelsEdit_.getText().toStdString();

        const int appIdx = appearanceCombo_.getSelectedId() - 2;
        w->appearanceNodeId = (appIdx >= 0 && appIdx < static_cast<int>(appearanceNodeIds_.size()))
            ? appearanceNodeIds_[static_cast<size_t>(appIdx)]
            : 0;

        const int paramIdx = targetParamCombo_.getSelectedId() - 2;
        if (paramIdx >= 0 && paramIdx < static_cast<int>(paramChoices_.size())) {
            const auto& pc = paramChoices_[static_cast<size_t>(paramIdx)];
            w->binding.targetNodeId = pc.nodeId;
            w->binding.targetParamName = pc.paramName;
            w->binding.minValue = pc.minVal;
            w->binding.maxValue = pc.maxVal;
            w->binding.defaultValue = pc.defVal;
            w->binding.skew = pc.skew;
            w->binding.unit = pc.unit;
            if (w->binding.exposedParamId.empty())
                w->binding.exposedParamId = pc.paramName;
        } else {
            w->binding.targetNodeId = 0;
            w->binding.targetParamName.clear();
        }
        if (w->kind == model::SceneWidgetKind::RackCanvas)
            rackInspector_.writeToState(w->rackState);
    }

    // Sync the Layers tree outside the model lock: setSelectedWidgetId() locks the same
    // non-recursive mutex, which would throw std::system_error (EDEADLK) and abort the app.
    if (layersPalette_)
        layersPalette_->setSelectedWidgetId(selectedWidgetId_);

    processor_.recompileGraph();
    canvasArea_.repaint();
}

void SceneEditComponent::notifySelectionChanged() const
{
    if (!onSelectionChanged)
        return;
    std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
    if (ids.empty() && selectedWidgetId_ != 0)
        ids.push_back(selectedWidgetId_);
    std::sort(ids.begin(), ids.end());
    onSelectionChanged(std::move(ids));
}

void SceneEditComponent::spawnWidget(model::SceneWidgetKind kind)
{
    uint64_t newId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        model::SceneWidgetModel w;
        w.kind = kind;
        w.x = 48.0f + static_cast<float>((doc.scene().widgets.size() % 5) * 48);
        w.y = 80.0f + static_cast<float>((doc.scene().widgets.size() % 3) * 48);
        w.accentColor = doc.scene().accentColor;

        switch (kind) {
        case model::SceneWidgetKind::RotaryKnob:     w.label = "Knob"; w.w = 96; w.h = 112; break;
        case model::SceneWidgetKind::VerticalSlider: w.label = "Fader"; w.w = 56; w.h = 156; break;
        case model::SceneWidgetKind::XYPad:          w.label = "XY Pad"; w.w = 180; w.h = 160; break;
        case model::SceneWidgetKind::ToggleButton:   w.label = "Toggle"; w.w = 96; w.h = 40; break;
        case model::SceneWidgetKind::MomentaryButton: w.label = "Trigger"; w.w = 96; w.h = 40; break;
        case model::SceneWidgetKind::Image:           w.label = "Image"; w.w = 160; w.h = 120; break;
        case model::SceneWidgetKind::FilmStrip:       w.label = "Strip Knob"; w.w = 96; w.h = 112; w.filmstripFrames = 32; break;
        case model::SceneWidgetKind::ScopeDisplay:   w.label = "Scope"; w.w = 240; w.h = 128; break;
        case model::SceneWidgetKind::Keyboard:       w.label = "Keys"; w.w = 640; w.h = 80; break;
        case model::SceneWidgetKind::MseEditor:      w.label = "MULTI ENVELOPE"; w.w = 320; w.h = 160; break;
        case model::SceneWidgetKind::ShaderOrb:        w.label = "Shimmer"; w.w = 180; w.h = 196; break;
        case model::SceneWidgetKind::SpectrumAnalyzer: w.label = "SPECTRUM"; w.w = 260; w.h = 128; break;
        case model::SceneWidgetKind::TabRack:          w.label = "Tabs"; w.w = 240; w.h = 34; w.tabGroupIndex = 0; break;
        case model::SceneWidgetKind::DiceButton:       w.label = "Random"; w.w = 56; w.h = 56; break;
        case model::SceneWidgetKind::SliderThumbV:     w.label = "Fader V"; w.w = 52; w.h = 156; break;
        case model::SceneWidgetKind::SliderThumbH:     w.label = "Fader H"; w.w = 164; w.h = 48; break;
        case model::SceneWidgetKind::RangeSlider:      w.label = "Range"; w.w = 180; w.h = 46; break;
        case model::SceneWidgetKind::RadioGroup:       w.label = "Radio"; w.w = 220; w.h = 36; break;
        case model::SceneWidgetKind::ComboBox:         w.label = "Select"; w.w = 150; w.h = 32; break;
        case model::SceneWidgetKind::TextInput:        w.label = "Text Input"; w.w = 160; w.h = 32; break;
        case model::SceneWidgetKind::LoopRing:         w.label = "Loop"; w.w = 88; w.h = 104; break;
        case model::SceneWidgetKind::PresetManager:    w.label = "Factory Init"; w.w = 220; w.h = 34; break;
        case model::SceneWidgetKind::EnvelopeView:     w.label = "Env"; w.w = 200; w.h = 110; break;
        case model::SceneWidgetKind::Shape:            w.label = ""; w.w = 180; w.h = 120; break;
        case model::SceneWidgetKind::PolygonShadow:    w.label = ""; w.w = 180; w.h = 120; break;
        case model::SceneWidgetKind::RackCanvas:       w.label = "Rack Group"; w.w = 260; w.h = 160; break;
        case model::SceneWidgetKind::States:           w.label = "States"; w.w = 200; w.h = 38; break;
        case model::SceneWidgetKind::StateMorpher:     w.label = "Morpher"; w.w = 200; w.h = 38; break;
        case model::SceneWidgetKind::JackIn:           w.label = "CV In"; w.w = 56; w.h = 64; w.jackSignalType = 1; break;
        case model::SceneWidgetKind::JackOut:          w.label = "CV Out"; w.w = 56; w.h = 64; w.jackSignalType = 1; w.jackOutput = true; break;
        case model::SceneWidgetKind::ChordStrip:          w.label = "HARMONY"; w.w = 560; w.h = 46; break;
        case model::SceneWidgetKind::StepLaneGrid:        w.label = "SEQ LANE"; w.w = 480; w.h = 34; break;
        case model::SceneWidgetKind::RadialStepSequencer: w.label = "RADIAL"; w.w = 240; w.h = 240; w.ringCount = 6; w.stepCount = 16; break;
        case model::SceneWidgetKind::Stepper:             w.label = "STEPPER"; w.w = 132; w.h = 40; break;
        case model::SceneWidgetKind::LedReadout:          w.label = "READOUT"; w.w = 140; w.h = 46; break;
        case model::SceneWidgetKind::AnalogVuDual:        w.label = "STEREO VU"; w.w = 240; w.h = 110; break;
        case model::SceneWidgetKind::TapeReelMeter:       w.label = "TAPE METER"; w.w = 260; w.h = 132; break;
        case model::SceneWidgetKind::ShaderViewport:      w.label = "SHADER"; w.w = 260; w.h = 168; w.shaderPresetId = "obsidian_grid"; break;
        case model::SceneWidgetKind::Viewport3D:          w.label = "3D VIEW"; w.w = 280; w.h = 180; break;
        case model::SceneWidgetKind::ScriptCanvas:        w.label = "CANVAS"; w.w = 280; w.h = 180; break;
        case model::SceneWidgetKind::AraTimelineEditor:   w.label = "ARA2 TIMELINE"; w.w = 560; w.h = 260; break;
        case model::SceneWidgetKind::DynamicEq:           w.label = "DYNAMIC EQ 24"; w.w = 560; w.h = 260; break;
        case model::SceneWidgetKind::CustomNativeView:    w.label = "Custom C++ UI"; w.w = 320; w.h = 220; break;
        default:                                          w.label = model::widgetKindToStr(kind); w.w = 150; w.h = 84; break;
        }
        newId = doc.addSceneWidget(std::move(w), true);
    }
    selectedWidgetId_ = newId;
    selectedWidgetIds_.clear();
    selectedWidgetIds_.insert(newId);
    notifySelectionChanged();
    if (layersPalette_) layersPalette_->setSelectedWidgetId(newId);
    refreshInspector();
    canvasArea_.repaint();
    if (onSceneChanged) onSceneChanged();
}

void SceneEditComponent::timerCallback()
{
    editPhaseSec_ += 1.0f / 30.0f;
    if (pulseFramesRemaining_ > 0)
        --pulseFramesRemaining_;
    processor_.readVisualTelemetry(sceneTelemetry_);
    canvasArea_.repaint();
}

juce::Rectangle<int> SceneEditComponent::canvasBounds() const noexcept
{
    const int topH = toolbarHeight();
    auto b = getLocalBounds().withTrimmedTop(topH).withTrimmedRight(rightPaneWidth());
    if (showLayers_ && layersPalette_)
        b.removeFromLeft(layersPalette_->isMinimized() ? 150 : 216);
    return b;
}

juce::Point<float> SceneEditComponent::screenToScene(juce::Point<float> p) const noexcept
{
    float sw = 920.0f, sh = 520.0f;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        sw = std::max(100.0f, processor_.patchDocument().scene().width);
        sh = std::max(100.0f, processor_.patchDocument().scene().height);
    }
    const auto cb = canvasBounds().toFloat();
    const float fitScale = std::min(std::max(1.0f, cb.getWidth()) / sw, std::max(1.0f, cb.getHeight()) / sh);
    const float scale = (panelZoom_ > 0.01f) ? panelZoom_ : fitScale;
    const float offX = cb.getX() + (cb.getWidth() - sw * scale) * 0.5f + panelPanOffset_.x;
    const float offY = cb.getY() + (cb.getHeight() - sh * scale) * 0.5f + panelPanOffset_.y;
    return {(p.x - offX) / scale, (p.y - offY) / scale};
}

void SceneEditComponent::paint(juce::Graphics& g)
{
    const int topH = toolbarHeight();
    g.fillAll(juce::Colour(0xff161b22));
    g.setColour(juce::Colour(0xff30363d));
    g.fillRect(0, topH, getWidth(), 1);
    g.fillRect(getWidth() - rightPaneWidth(), topH, 1, getHeight() - topH);
}

void SceneEditComponent::paintSceneCanvas(juce::Graphics& g)
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = processor_.patchDocument();
    const auto& scene = doc.scene();
    loadCachedBgImage(scene.backgroundImagePath, scene.backgroundImageDataBase64);
    g.fillAll(juce::Colour(0xff0d1117));

    const float fitScale = std::min(
        static_cast<float>(std::max(1, canvasArea_.getWidth())) / std::max(100.0f, scene.width),
        static_cast<float>(std::max(1, canvasArea_.getHeight())) / std::max(100.0f, scene.height));
    const float scale = (panelZoom_ > 0.01f) ? panelZoom_ : fitScale;
    const float offX = (static_cast<float>(canvasArea_.getWidth()) - scene.width * scale) * 0.5f + panelPanOffset_.x;
    const float offY = (static_cast<float>(canvasArea_.getHeight()) - scene.height * scale) * 0.5f + panelPanOffset_.y;

    g.saveState();
    g.addTransform(juce::AffineTransform::scale(scale).translated(offX, offY));

    const juce::Rectangle<float> sheet(0.0f, 0.0f, scene.width, scene.height);
    runtime::SceneGpuRenderer::paintSoftwareShaderBackdrop(g, sheet, scene, sceneTelemetry_, editPhaseSec_);

    if (cachedBgImage_.isValid()) {
        g.saveState();
        g.reduceClipRegion(sheet.toNearestInt());
        if (scene.backgroundImageMode == 3) {
            // Tile mode
            const int iw = std::max(1, cachedBgImage_.getWidth());
            const int ih = std::max(1, cachedBgImage_.getHeight());
            for (int ty = 0; ty < static_cast<int>(scene.height); ty += ih)
                for (int tx = 0; tx < static_cast<int>(scene.width); tx += iw)
                    g.drawImageAt(cachedBgImage_, tx, ty);
        } else {
            juce::RectanglePlacement rp = juce::RectanglePlacement::fillDestination;
            if (scene.backgroundImageMode == 1) rp = juce::RectanglePlacement::centred;
            else if (scene.backgroundImageMode == 2) rp = juce::RectanglePlacement::stretchToFit;
            g.drawImage(cachedBgImage_, sheet, rp);
        }
        g.restoreState();
    }

    runtime::HardwareSkinRenderer::paintPanelHeaderAndChrome(
        g, scene, scene.panelTitle.empty() ? juce::String(doc.name()) : juce::String(scene.panelTitle));

    auto drawGrid = [&]() {
        const int step = std::max(8, scene.gridSize);
        g.setColour(juce::Colour(scene.gridInFront ? 0x3622d3ee : 0x28ffffff));
        for (float gx = static_cast<float>(step); gx < scene.width; gx += static_cast<float>(step)) {
            for (float gy = static_cast<float>(step); gy < scene.height; gy += static_cast<float>(step))
                g.fillRect(gx, gy, 1.2f, 1.2f);
        }
    };

    if (!scene.gridInFront)
        drawGrid();

    runtime::ScenePaintContext ctx{processor_, doc, true, selectedWidgetId_, -1, &sceneTelemetry_, editPhaseSec_, false};
    for (const auto& w : scene.widgets) {
        if (!scene.isWidgetEffectivelyVisible(w) && !selectedWidgetIds_.contains(w.id))
            continue;
        runtime::paintSceneWidget(g, w, ctx);
        if (selectedWidgetIds_.contains(w.id) && w.id != selectedWidgetId_) {
            g.setColour(juce::Colour(0xaa22d3ee));
            g.drawRoundedRectangle(juce::Rectangle<float>(w.x, w.y, w.w, w.h).expanded(1.5f), 5.0f, 1.3f);
        }
        if (pulseFramesRemaining_ > 0 && w.id == pulseWidgetId_) {
            const float pulse = 0.45f + 0.55f * std::abs(std::sin(editPhaseSec_ * 12.0f));
            g.setColour(juce::Colour(0xff22d3ee).withAlpha(pulse));
            g.drawRoundedRectangle(juce::Rectangle<float>(w.x, w.y, w.w, w.h).expanded(4.0f), 7.0f, 3.0f);
        }
    }

    runtime::paintPanelJackWires(g, scene);

    if (scene.gridInFront)
        drawGrid();

    if (marqueePanel_ && !panelMarqueeScene_.isEmpty()) {
        g.setColour(juce::Colour(0x2222d3ee));
        g.fillRect(panelMarqueeScene_);
        g.setColour(juce::Colour(0xff22d3ee));
        g.drawRect(panelMarqueeScene_, 1.2f);
    }

    // Smart Pink Alignment Guides during widget movement
    g.setColour(juce::Colour(0xfff472b6u));
    for (float gx : pinkGuidesX_)
        g.drawVerticalLine(static_cast<int>(gx), 0.0f, scene.height);
    for (float gy : pinkGuidesY_)
        g.drawHorizontalLine(static_cast<int>(gy), 0.0f, scene.width);

    if (selectedWidgetId_ != 0) {
        if (const auto* selW = scene.findWidget(selectedWidgetId_)) {
            SceneTransformGizmo::paint2DOverlay(
                g,
                juce::Point<float>(selW->x + selW->w * 0.5f, selW->y + selW->h * 0.5f),
                gizmo_.mode(),
                gizmo_.activeAxis());
        }
    }

    g.restoreState();
}

void SceneEditComponent::mouseDown(const juce::MouseEvent& e)
{
    if (!canvasBounds().contains(e.position.toInt()))
        return;

    const auto sp = screenToScene(e.position);
    dragStartScene_ = sp;
    movingWidget_ = false;
    resizingWidget_ = false;
    panningPanel_ = false;
    marqueePanel_ = false;
    widgetMovedCheckpoint_ = false;
    pinkGuidesX_.clear();
    pinkGuidesY_.clear();

    const bool spacePan = juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey) && e.mods.isLeftButtonDown();
    if (spacePan || e.mods.isMiddleButtonDown() || (e.mods.isAltDown() && e.mods.isLeftButtonDown())) {
        panningPanel_ = true;
        panStartOffset_ = panelPanOffset_;
        panStartScreen_ = e.position;
        return;
    }

    bool togglePanelLockNow = false;
    bool nextLockedState = false;
    uint64_t hitId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& scene = processor_.patchDocument().scene();
        if (e.mods.isCtrlDown() && e.mods.isShiftDown() && e.mods.isLeftButtonDown()) {
            // Ctrl+Shift+Click toggles Panel Lock cleanly (Ctrl+Click is multi-select)
            scene.panelLocked = !scene.panelLocked;
            nextLockedState = scene.panelLocked;
            togglePanelLockNow = true;
        } else {

        if (selectedWidgetId_ != 0) {
            if (const auto* selW = scene.findWidget(selectedWidgetId_);
                selW && !(scene.panelLocked || scene.isWidgetEffectivelyLocked(*selW)) && e.mods.isLeftButtonDown())
            {
                const juce::Point<float> origin{selW->x + selW->w * 0.5f, selW->y + selW->h * 0.5f};
                const auto axis = gizmo_.hitTest2D(origin, sp);
                if (axis != SceneTransformGizmo::Axis::None) {
                    gizmo_.setActiveAxis(axis);
                    gizmoActiveAxis_ = axis;
                    widgetStartRect_ = juce::Rectangle<float>(selW->x, selW->y, selW->w, selW->h);
                    if (gizmo_.mode() == SceneTransformGizmo::Mode::Scale)
                        resizingWidget_ = true;
                    else
                        movingWidget_ = true;
                    hitId = selW->id;
                }
            }
        }

        const auto& widgets = scene.widgets;
        if (hitId == 0) {
            for (auto it = widgets.rbegin(); it != widgets.rend(); ++it) {
                const juce::Rectangle<float> r(it->x, it->y, it->w, it->h);
                if (r.expanded(4.0f).contains(sp)) {
                    hitId = it->id;
                    widgetStartRect_ = r;
                    gizmoActiveAxis_ = SceneTransformGizmo::Axis::None;
                    gizmo_.setActiveAxis(SceneTransformGizmo::Axis::None);
                    const bool effLocked = scene.panelLocked || scene.isWidgetEffectivelyLocked(*it);
                    if (!effLocked && e.mods.isLeftButtonDown()) {
                        const juce::Rectangle<float> resizeHandle(r.getRight() - 12.0f, r.getBottom() - 12.0f, 16.0f, 16.0f);
                        if (resizeHandle.contains(sp))
                            resizingWidget_ = true;
                        else
                            movingWidget_ = true;
                    }
                    break;
                }
            }
        }
        }
    }

    if (togglePanelLockNow) {
        panelLockBtn_.setToggleState(nextLockedState, juce::dontSendNotification);
        panelLockBtn_.setColour(juce::TextButton::buttonColourId,
            juce::Colour(nextLockedState ? 0xff78350fu : 0xff21262du));
        if (nextLockedState && !lockedPerformView_) {
            lockedPerformView_ = std::make_unique<runtime::ScenePerformComponent>(processor_);
            addChildComponent(*lockedPerformView_);
        }
        if (lockedPerformView_) {
            lockedPerformView_->setBounds(canvasArea_.getBounds());
            lockedPerformView_->setVisible(nextLockedState);
        }
        return;
    }

    if (e.mods.isRightButtonDown() && hitId != 0) {
        selectedWidgetId_ = hitId;
        if (!selectedWidgetIds_.contains(hitId)) {
            selectedWidgetIds_.clear();
            selectedWidgetIds_.insert(hitId);
        }
        showWidgetContextMenu(hitId);
        return;
    }

    selectedWidgetId_ = hitId;
    if ((e.mods.isShiftDown() || e.mods.isCtrlDown()) && hitId != 0) {
        if (selectedWidgetIds_.contains(hitId)) selectedWidgetIds_.erase(hitId);
        else selectedWidgetIds_.insert(hitId);
    } else if (hitId != 0 && selectedWidgetIds_.contains(hitId)) {
        // Keep existing multi-selection so dragging one selected widget moves all selected widgets
    } else {
        selectedWidgetIds_.clear();
        if (hitId != 0) {
            selectedWidgetIds_.insert(hitId);
        } else if (e.mods.isLeftButtonDown()) {
            marqueePanel_ = true;
            panelMarqueeScene_ = {sp.x, sp.y, 0.0f, 0.0f};
        }
    }
    notifySelectionChanged();
    multiDragStarts_.clear();
    if (movingWidget_ && !selectedWidgetIds_.empty()) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& widgets = processor_.patchDocument().scene().widgets;
        for (const auto& w : widgets) {
            if (selectedWidgetIds_.contains(w.id))
                multiDragStarts_[w.id] = {w.x, w.y};
        }
        bool added = true;
        while (added) {
            added = false;
            for (const auto& w : widgets) {
                if (multiDragStarts_.contains(w.id)) continue;
                const bool childOfWidget = (w.parentWidgetId != 0 && multiDragStarts_.contains(w.parentWidgetId));
                const bool childOfGroup = (w.parentGroupId != 0 && multiDragStarts_.contains(w.parentGroupId));
                if (childOfWidget || childOfGroup) {
                    multiDragStarts_[w.id] = {w.x, w.y};
                    added = true;
                }
            }
        }
    }
    if (layersPalette_) layersPalette_->setSelectedWidgetId(hitId);
    grabKeyboardFocus();
    juce::MessageManager::callAsync([safe = juce::Component::SafePointer<SceneEditComponent>(this)]() {
        if (safe) safe->refreshInspector();
    });
    canvasArea_.repaint();
}

void SceneEditComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (panningPanel_) {
        panelPanOffset_ = panStartOffset_ + (e.position - panStartScreen_);
        canvasArea_.repaint();
        return;
    }
    if (marqueePanel_) {
        const auto sp = screenToScene(e.position);
        panelMarqueeScene_ = juce::Rectangle<float>::leftTopRightBottom(
            std::min(dragStartScene_.x, sp.x), std::min(dragStartScene_.y, sp.y),
            std::max(dragStartScene_.x, sp.x), std::max(dragStartScene_.y, sp.y));
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        selectedWidgetIds_.clear();
        selectedWidgetId_ = 0;
        for (const auto& w : processor_.patchDocument().scene().widgets) {
            if (panelMarqueeScene_.intersects(juce::Rectangle<float>(w.x, w.y, w.w, w.h))) {
                selectedWidgetIds_.insert(w.id);
                selectedWidgetId_ = w.id;
            }
        }
        canvasArea_.repaint();
        return;
    }
    if (selectedWidgetId_ == 0 || (!movingWidget_ && !resizingWidget_))
        return;

    const auto sp = screenToScene(e.position);
    const auto delta = sp - dragStartScene_;
    pinkGuidesX_.clear();
    pinkGuidesY_.clear();

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    auto& doc = processor_.patchDocument();
    if (!widgetMovedCheckpoint_) {
        doc.commitHistoryCheckpoint("Move/Resize Widget");
        widgetMovedCheckpoint_ = true;
    }

    if (auto* w = doc.scene().findWidget(selectedWidgetId_)) {
        const float grid = (doc.scene().snapToGrid && !e.mods.isAltDown()) ? static_cast<float>(doc.scene().gridSize) : 1.0f;
        auto snap = [grid](float v) { return std::round(v / grid) * grid; };
        if (movingWidget_ && gizmo_.mode() == SceneTransformGizmo::Mode::Rotate
            && gizmoActiveAxis_ != SceneTransformGizmo::Axis::None
            && (w->kind == model::SceneWidgetKind::Shape || w->kind == model::SceneWidgetKind::PolygonShadow)
            && w->shapeType == 3)
        {
            const float stepDeg = e.mods.isAltDown() ? 1.0f : 15.0f;
            const float span = w->arcEndDeg - w->arcStartDeg;
            const float nextStart = std::round((delta.x * 1.2f) / stepDeg) * stepDeg;
            w->arcStartDeg = -135.0f + nextStart;
            w->arcEndDeg = w->arcStartDeg + span;
        } else if (movingWidget_) {
            const float dx = (gizmoActiveAxis_ == SceneTransformGizmo::Axis::Y) ? 0.0f : delta.x;
            const float dy = (gizmoActiveAxis_ == SceneTransformGizmo::Axis::X) ? 0.0f : delta.y;
            float nx = std::max(0.0f, snap(widgetStartRect_.getX() + dx));
            float ny = std::max(0.0f, snap(widgetStartRect_.getY() + dy));
            // Smart Pink Alignment & Equal-Spacing Guides against non-selected siblings
            if (smartGuidesToggle_.getToggleState()) {
                for (const auto& other : doc.scene().widgets) {
                    if (other.id == w->id || multiDragStarts_.contains(other.id)) continue;
                    if (gizmoActiveAxis_ != SceneTransformGizmo::Axis::Y) {
                        if (std::abs(nx - other.x) <= 5.0f) { nx = other.x; pinkGuidesX_.push_back(other.x); }
                        else if (std::abs((nx + w->w * 0.5f) - (other.x + other.w * 0.5f)) <= 5.0f) {
                            nx = other.x + other.w * 0.5f - w->w * 0.5f;
                            pinkGuidesX_.push_back(other.x + other.w * 0.5f);
                        }
                    }
                    if (gizmoActiveAxis_ != SceneTransformGizmo::Axis::X) {
                        if (std::abs(ny - other.y) <= 5.0f) { ny = other.y; pinkGuidesY_.push_back(other.y); }
                        else if (std::abs((ny + w->h * 0.5f) - (other.y + other.h * 0.5f)) <= 5.0f) {
                            ny = other.y + other.h * 0.5f - w->h * 0.5f;
                            pinkGuidesY_.push_back(other.y + other.h * 0.5f);
                        }
                    }
                }
            }
            const float appliedDx = nx - widgetStartRect_.getX();
            const float appliedDy = ny - widgetStartRect_.getY();
            w->x = nx;
            w->y = ny;
            for (const auto& [mid, startPos] : multiDragStarts_) {
                if (mid == w->id) continue;
                if (auto* mw = doc.scene().findWidget(mid); mw && !doc.scene().isWidgetEffectivelyLocked(*mw)) {
                    mw->x = std::max(0.0f, startPos.x + appliedDx);
                    mw->y = std::max(0.0f, startPos.y + appliedDy);
                }
            }
        } else if (resizingWidget_) {
            const float dw = (gizmoActiveAxis_ == SceneTransformGizmo::Axis::Y) ? 0.0f : delta.x;
            const float dh = (gizmoActiveAxis_ == SceneTransformGizmo::Axis::X) ? 0.0f
                : ((gizmoActiveAxis_ == SceneTransformGizmo::Axis::Free) ? -delta.y : delta.y);
            w->w = std::max(24.0f, snap(widgetStartRect_.getWidth() + dw));
            w->h = std::max(24.0f, snap(widgetStartRect_.getHeight() + dh));
        }
    }
    canvasArea_.repaint();
}

void SceneEditComponent::mouseUp(const juce::MouseEvent&)
{
    const bool refreshAfter = movingWidget_ || resizingWidget_ || marqueePanel_;
    const bool marqueeEnded = marqueePanel_;
    movingWidget_ = false;
    resizingWidget_ = false;
    panningPanel_ = false;
    marqueePanel_ = false;
    gizmoActiveAxis_ = SceneTransformGizmo::Axis::None;
    gizmo_.setActiveAxis(SceneTransformGizmo::Axis::None);
    panelMarqueeScene_ = {};
    pinkGuidesX_.clear();
    pinkGuidesY_.clear();
    if (marqueeEnded) notifySelectionChanged();
    if (refreshAfter) refreshInspector();
    canvasArea_.repaint();
}

void SceneEditComponent::alignSelected(model::PatchDocument::AlignMode mode)
{
    std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
    if (ids.empty() && selectedWidgetId_ != 0) ids.push_back(selectedWidgetId_);
    if (ids.size() < 2) return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().alignSelectedSceneWidgets(ids, mode, true);
    }
    if (layersPalette_) layersPalette_->refreshList();
    canvasArea_.repaint();
    if (onSceneChanged) onSceneChanged();
}

void SceneEditComponent::deleteSelectedWidgets()
{
    std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
    if (ids.empty() && selectedWidgetId_ != 0) ids.push_back(selectedWidgetId_);
    if (ids.empty()) return;

    bool mutated = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (doc.scene().panelLocked)
            return;
        bool checkpointed = false;
        for (uint64_t id : ids) {
            if (const auto* w = doc.scene().findWidget(id); w && !doc.scene().isWidgetEffectivelyLocked(*w)) {
                if (!checkpointed) {
                    doc.commitHistoryCheckpoint("Delete Widgets");
                    checkpointed = true;
                }
                if (doc.removeSceneWidget(id, false)) {
                    selectedWidgetIds_.erase(id);
                    if (selectedWidgetId_ == id) selectedWidgetId_ = 0;
                    mutated = true;
                }
            }
        }
    }
    if (!mutated) return;
    notifySelectionChanged();
    if (layersPalette_) layersPalette_->refreshList();
    processor_.recompileGraph();
    refreshInspector();
    if (onSceneChanged) onSceneChanged();
}

bool SceneEditComponent::keyPressed(const juce::KeyPress& key)
{
    if (key.getModifiers().isCommandDown()) {
        const int kc = static_cast<int>(std::toupper(key.getKeyCode()));
        if (kc == 'C') { copySelectedWidgets(); return true; }
        if (kc == 'V') { pasteWidgets(); return true; }
        if (kc == 'D') { duplicateSelectedWidgets(); return true; }
    }
    if (key.getModifiers().isCommandDown() && key.getKeyCode() == 'G') {
        std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
        if (ids.empty() && selectedWidgetId_ != 0) ids.push_back(selectedWidgetId_);
        if (!ids.empty()) {
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                if (processor_.patchDocument().scene().panelLocked) return false;
                processor_.patchDocument().groupSelectedSceneWidgets(ids, "Layer Group", true);
            }
            if (layersPalette_) layersPalette_->refreshList();
            canvasArea_.repaint();
            return true;
        }
    }
    if (!key.getModifiers().isAnyModifierKeyDown()) {
        const int kc = static_cast<int>(std::toupper(key.getKeyCode()));
        if (kc == 'W') { gizmo_.setMode(SceneTransformGizmo::Mode::Translate); canvasArea_.repaint(); return true; }
        if (kc == 'E') { gizmo_.setMode(SceneTransformGizmo::Mode::Rotate); canvasArea_.repaint(); return true; }
        if (kc == 'R') { gizmo_.setMode(SceneTransformGizmo::Mode::Scale); canvasArea_.repaint(); return true; }
    }
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) {
        deleteSelectedWidgets();
        return true;
    }
    const float step = key.getModifiers().isShiftDown() ? 10.0f : 1.0f;
    float dx = 0.0f, dy = 0.0f;
    if (key == juce::KeyPress::leftKey) dx = -step;
    else if (key == juce::KeyPress::rightKey) dx = step;
    else if (key == juce::KeyPress::upKey) dy = -step;
    else if (key == juce::KeyPress::downKey) dy = step;
    if (dx != 0.0f || dy != 0.0f) {
        std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
        if (ids.empty() && selectedWidgetId_ != 0) ids.push_back(selectedWidgetId_);
        if (ids.empty()) return false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            if (doc.scene().panelLocked) return true;
            bool checkpointed = false;
            for (uint64_t id : ids) {
                if (auto* w = doc.scene().findWidget(id); w && !doc.scene().isWidgetEffectivelyLocked(*w)) {
                    if (!checkpointed) {
                        doc.commitHistoryCheckpoint("Nudge Widgets");
                        checkpointed = true;
                    }
                    w->x = std::max(0.0f, w->x + dx);
                    w->y = std::max(0.0f, w->y + dy);
                }
            }
        }
        canvasArea_.repaint();
        return true;
    }
    return false;
}

void SceneEditComponent::resized()
{
    auto area = getLocalBounds();
    auto row1 = area.removeFromTop(36).reduced(8, 4);
    toolbarCollapseBtn_.setBounds(row1.removeFromLeft(28));
    row1.removeFromLeft(6);
    layoutModeBtn_.setBounds(row1.removeFromLeft(62));
    row1.removeFromLeft(3);
    lookStudioModeBtn_.setBounds(row1.removeFromLeft(96));
    row1.removeFromLeft(3);
    webUiModeBtn_.setBounds(row1.removeFromLeft(74));
    row1.removeFromLeft(6);
    deleteWidgetBtn_.setBounds(row1.removeFromRight(56));
    row1.removeFromRight(6);

    // Hide legacy single-button spawners/toggles (accessible via grouped dropdowns & shortcuts)
    juce::Component* legacyHidden[] = {
        &addKnobBtn_, &addSliderBtn_, &addXyBtn_, &addToggleBtn_, &addScopeBtn_,
        &addKbBtn_, &addMseBtn_, &addOrbBtn_, &addSpecBtn_, &addTabBtn_, &addDiceBtn_,
        &addMoreBtn_, &zoomFitBtn_, &zoom100Btn_,
        &layersBtn_, &panelLockBtn_, &snapToggle_, &gridInFrontToggle_, &smartGuidesToggle_,
        &stateCaptureBtn_, &lookMenuBtn_, &detachBtn_,
        &bgImageBtn_, &bgModeCombo_, &editGlslBtn_, &gpuToggle_
    };
    for (auto* c : legacyHidden) c->setVisible(false);

    juce::Component* row1Items[] = {
        &addControlsMenuBtn_, &addDisplaysMenuBtn_, &addLayoutMenuBtn_,
        &alignBtn_, &gridMenuBtn_, &canvasMenuBtn_, &resolutionCombo_
    };
    const std::vector<int> row1Widths = {98, 98, 90, 74, 102, 84, 106};
    const auto r1Solved = LayoutMetrics::layoutHorizontalRowWithOverflow(row1, row1Widths, 6, 36);
    for (size_t i = 0; i < row1Widths.size(); ++i) {
        const auto& rb = r1Solved.visibleBounds[i];
        row1Items[i]->setVisible(!rb.isEmpty());
        if (!rb.isEmpty()) row1Items[i]->setBounds(rb);
    }
    row1OverflowBtn_.setVisible(r1Solved.overflowCount > 0);
    if (r1Solved.overflowCount > 0)
        row1OverflowBtn_.setBounds(r1Solved.overflowButtonBounds);

    juce::Component* row2Items[] = {
        &skinCombo_, &shaderCombo_, &lookBgMenuBtn_, &cableAlphaLbl_, &cableAlphaSlider_
    };
    const std::vector<int> row2Widths = {172, 184, 96, 52, 120};

    const bool showRow2 = !toolbarCollapsed_;
    if (showRow2) {
        auto row2 = area.removeFromTop(42);
        row2.removeFromTop(3);
        row2.removeFromBottom(11);
        row2 = row2.reduced(8, 0);
        const auto r2Solved = LayoutMetrics::layoutHorizontalRowWithOverflow(row2, row2Widths, 6, 36);
        for (size_t i = 0; i < row2Widths.size(); ++i) {
            const auto& rb = r2Solved.visibleBounds[i];
            row2Items[i]->setVisible(!rb.isEmpty());
            if (!rb.isEmpty()) row2Items[i]->setBounds(rb);
        }
        row2OverflowBtn_.setVisible(r2Solved.overflowCount > 0);
        if (r2Solved.overflowCount > 0)
            row2OverflowBtn_.setBounds(r2Solved.overflowButtonBounds);
    } else {
        area.removeFromTop(2);
        for (auto* c : row2Items) c->setVisible(false);
        row2OverflowBtn_.setVisible(false);
    }

    if (layersPalette_) {
        layersPalette_->setVisible(showLayers_);
        if (showLayers_)
            layersPalette_->setBounds(area.removeFromLeft(layersPalette_->isMinimized() ? 150 : 216));
    }

    auto rightPaneFull = area.removeFromRight(rightPaneWidth());
    if (lookStudioPanel_) {
        lookStudioPanel_->setVisible(lookStudioMode_);
        if (lookStudioMode_)
            lookStudioPanel_->setBounds(rightPaneFull);
    }
    if (webUiPanel_) {
        webUiPanel_->setVisible(webUiMode_);
        if (webUiMode_)
            webUiPanel_->setBounds(rightPaneFull);
    }
    inspectorHeader_.setVisible(!lookStudioMode_ && !webUiMode_);
    inspectorViewport_.setVisible(!lookStudioMode_ && !webUiMode_);

    auto rightPane = rightPaneFull.reduced(10, 8);
    inspectorHeader_.setBounds(rightPane.removeFromTop(22));
    rightPane.removeFromTop(4);
    inspectorViewport_.setBounds(rightPane);

    const int contentW = std::max(180, rightPane.getWidth() - 12);
    int y = 0;
    auto placeRow = [&](juce::Component& c, int h, int gap = 4) {
        c.setBounds(0, y, contentW, h);
        y += h + gap;
    };
    placeRow(labelEdit_, 22);
    placeRow(tooltipEdit_, 22);
    {
        const int qw = std::max(28, (contentW - 9) / 4);
        posXEdit_.setBounds(0, y, qw, 22);
        posYEdit_.setBounds(qw + 3, y, qw, 22);
        posWEdit_.setBounds((qw + 3) * 2, y, qw, 22);
        posHEdit_.setBounds((qw + 3) * 3, y, qw, 22);
        y += 26;
    }
    placeRow(exposedIdEdit_, 22);
    placeRow(targetParamCombo_, 22);
    placeRow(dawSlotCombo_, 22);
    placeRow(appearanceCombo_, 22);
    placeRow(tabGroupCombo_, 22);
    placeRow(tabPageCombo_, 22);
    placeRow(tabLabelsEdit_, 22);
    placeRow(stereoGroupEdit_, 22);
    {
        const int hw = std::max(40, (contentW - 4) / 2);
        prefixEdit_.setBounds(0, y, hw, 22);
        suffixEdit_.setBounds(hw + 4, y, hw, 22);
        y += 26;
    }
    placeRow(filmstripFramesEdit_, 22);
    placeRow(shapeTypeCombo_, 22);
    placeRow(widgetStyleCombo_, 22);
    placeRow(itemsListEdit_, 22);
    placeRow(shaderPresetEdit_, 22);
    {
        const int hw = std::max(40, (contentW - 4) / 2);
        stepCountEdit_.setBounds(0, y, hw, 22);
        ringCountEdit_.setBounds(hw + 4, y, hw, 22);
        y += 26;
    }
    placeRow(stepperFormatEdit_, 22);
    placeRow(pickParamCombo_, 22);
    placeRow(pickImageBtn_, 22);
    placeRow(modRingToggle_, 20, 3);
    placeRow(relDepthToggle_, 20, 3);
    placeRow(responsiveLayoutToggle_, 20, 3);
    {
        const int aw = std::max(28, (contentW - 12) / 4);
        anchorLeftToggle_.setBounds(0, y, aw, 20);
        anchorRightToggle_.setBounds(aw + 4, y, aw, 20);
        anchorTopToggle_.setBounds((aw + 4) * 2, y, aw, 20);
        anchorBottomToggle_.setBounds((aw + 4) * 3, y, aw, 20);
        y += 26;
    }
    {
        const int swW = std::max(26, (contentW - 24) / 5);
        for (int i = 0; i < 5; ++i)
            accentButtons_[i].setBounds(i * (swW + 6), y, swW, 22);
        y += 26;
        for (int i = 0; i < 5; ++i)
            bgButtons_[i].setBounds(i * (swW + 6), y, swW, 18);
        y += 24;
    }
    placeRow(bgGradientEndCombo_, 22);
    placeRow(audioReactiveCombo_, 22);
    if (rackInspector_.isVisible()) {
        rackInspector_.setBounds(0, y, contentW, rackInspector_.preferredHeight());
        y += rackInspector_.preferredHeight() + 8;
    }
    inspectorContent_.setSize(contentW, std::max(rightPane.getHeight(), y));

    canvasArea_.setBounds(area);
    if (lockedPerformView_)
        lockedPerformView_->setBounds(area);
}

} // namespace plugit::editor
