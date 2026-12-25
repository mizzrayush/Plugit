#include "plugit/editor/AraTimelineDialog.h"
#include "plugit/core/ara/AraHarmonyEngine.h"
#include "plugit/runtime/AraTimelinePainter.h"
#include <algorithm>
#include <memory>

namespace plugit::editor {

namespace {

std::unique_ptr<juce::FileChooser>& dialogFileChooser()
{
    static std::unique_ptr<juce::FileChooser> fc;
    return fc;
}

} // namespace

AraTimelineViewportComponent::AraTimelineViewportComponent(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    widgetTemplate_.kind = model::SceneWidgetKind::AraTimelineEditor;
    widgetTemplate_.label = "ARA2 Timeline Studio";
    widgetTemplate_.cornerRadius = 8.0f;
    widgetTemplate_.accentColor = 0xff38bdf8u;
    widgetTemplate_.bgColor = 0xff090f1cu;
    setWantsKeyboardFocus(true);
}

void AraTimelineViewportComponent::paint(juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    model::SceneModel sceneCopy;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        sceneCopy = processor_.patchDocument().scene();
    }
    runtime::AraTimelinePainter::paintTimeline(g, b, widgetTemplate_, sceneCopy, processor_, animSec_);
}

void AraTimelineViewportComponent::mouseDown(const juce::MouseEvent& e)
{
    dragStart_ = e.position;
    if (runtime::AraTimelinePainter::handleMouseDown(
            *this, processor_, widgetTemplate_, getLocalBounds().toFloat(), e, e.position))
    {
        repaint();
    }
}

void AraTimelineViewportComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (runtime::AraTimelinePainter::handleMouseDrag(
            processor_, widgetTemplate_, getLocalBounds().toFloat(), e, e.position, dragStart_, 0.0f))
    {
        repaint();
    }
}

void AraTimelineViewportComponent::mouseUp(const juce::MouseEvent&)
{
    if (runtime::AraTimelinePainter::handleMouseUp(processor_, widgetTemplate_))
        repaint();
}

void AraTimelineViewportComponent::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (runtime::AraTimelinePainter::handleDoubleClick(processor_, getLocalBounds().toFloat(), e.position))
        repaint();
}

void AraTimelineViewportComponent::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (runtime::AraTimelinePainter::handleWheel(processor_, e, wheel))
        repaint();
}

AraTimelineEditorPanel::AraTimelineEditorPanel(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
    , viewport_(processor)
{
    addAndMakeVisible(viewport_);

    auto styleBtn = [this](juce::TextButton& b, uint32_t bg, uint32_t fg) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
        addAndMakeVisible(b);
    };

    styleBtn(loadBtn_,       0xff162032u, 0xffcbd5e1u);
    styleBtn(demoBtn_,       0xff1c1938u, 0xffc4b5fdu);
    styleBtn(snapBtn_,       0xff0f2738u, 0xff38bdf8u);
    styleBtn(flattenBtn_,    0xff0f2738u, 0xff60a5fau);
    styleBtn(quantBtn_,      0xff102c2du, 0xff2dd4bfu);
    styleBtn(levelBtn_,      0xff102c2du, 0xff5eead4u);
    styleBtn(undoBtn_,       0xff182234u, 0xffe2e8f0u);
    styleBtn(redoBtn_,       0xff182234u, 0xffe2e8f0u);
    styleBtn(exportMidiBtn_, 0xff112e24u, 0xff34d399u);
    styleBtn(exportWavBtn_,  0xff112e24u, 0xff34d399u);
    styleBtn(playBtn_,       0xff133829u, 0xff6ee7b7u);

    static constexpr const char* kRoots[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    for (int i = 0; i < 12; ++i)
        rootBox_.addItem(kRoots[i], i + 1);
    rootBox_.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(rootBox_);

    static constexpr const char* kScales[7] = {
        "Chromatic", "Major", "Minor", "Pentatonic", "Dorian", "Mixolydian", "Harmonic Minor"
    };
    for (int i = 0; i < 7; ++i)
        scaleBox_.addItem(kScales[i], i + 1);
    scaleBox_.setSelectedId(2, juce::dontSendNotification);
    addAndMakeVisible(scaleBox_);

    static constexpr const char* kHarmModes[7] = {
        "Harm: Off", "Harm: Thirds", "Harm: Fifths", "Harm: Triad", "Harm: Octaves", "Harm: Gospel 4v", "Harm: Chord Lock"
    };
    for (int i = 0; i < 7; ++i)
        harmBox_.addItem(kHarmModes[i], i + 1);
    harmBox_.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(harmBox_);

    statusLbl_.setFont(juce::FontOptions(11.0f));
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
    addAndMakeVisible(statusLbl_);

    loadBtn_.onClick = [this]() {
        juce::Component::SafePointer<AraTimelineEditorPanel> safeThis(this);
        dialogFileChooser() = std::make_unique<juce::FileChooser>(
            "Select Audio File for ARA2 Studio",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.wav;*.aiff;*.aif;*.flac;*.mp3");
        dialogFileChooser()->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& chooser) {
                if (!safeThis) return;
                const auto f = chooser.getResult();
                if (f.existsAsFile())
                    (void)safeThis->processor_.araSession().loadAudioFile(f, nullptr);
            });
    };
    demoBtn_.onClick = [this]() { processor_.araSession().loadDemoVocalClip(48000.0); };
    snapBtn_.onClick = [this]() { processor_.araSession().snapAllNotesToScale(); };
    flattenBtn_.onClick = [this]() { processor_.araSession().flattenPitchDrift(); };
    quantBtn_.onClick = [this]() { processor_.araSession().quantizeTransientsToGrid(4, 0.85f); };
    levelBtn_.onClick = [this]() { processor_.araSession().normalizeAllNoteGains(-16.0f); };
    undoBtn_.onClick = [this]() { (void)processor_.araSession().undo(); syncUiFromSession(); };
    redoBtn_.onClick = [this]() { (void)processor_.araSession().redo(); syncUiFromSession(); };
    exportMidiBtn_.onClick = [this]() {
        juce::Component::SafePointer<AraTimelineEditorPanel> safeThis(this);
        dialogFileChooser() = std::make_unique<juce::FileChooser>(
            "Export Extracted ARA2 MIDI (.mid)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("ara2_melody.mid"),
            "*.mid");
        dialogFileChooser()->launchAsync(
            juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& chooser) {
                if (!safeThis) return;
                auto f = chooser.getResult();
                if (f != juce::File{})
                    (void)safeThis->processor_.araSession().exportNotesToMidiFile(f.withFileExtension("mid"), false);
            });
    };
    exportWavBtn_.onClick = [this]() {
        juce::Component::SafePointer<AraTimelineEditorPanel> safeThis(this);
        dialogFileChooser() = std::make_unique<juce::FileChooser>(
            "Export Tuned & Harmonized WAV (.wav)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("ara2_render.wav"),
            "*.wav");
        dialogFileChooser()->launchAsync(
            juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& chooser) {
                if (!safeThis) return;
                auto f = chooser.getResult();
                if (f != juce::File{})
                    (void)safeThis->processor_.araSession().exportRenderedClipToWav(f.withFileExtension("wav"), true);
            });
    };
    playBtn_.onClick = [this]() {
        auto& ara = processor_.araSession();
        ara.ensureDemoLoadedIfEmpty(48000.0);
        ara.clipStore().setAuditionPlaying(!ara.clipStore().isAuditionPlaying());
        syncUiFromSession();
    };

    auto applyScaleChoice = [this]() {
        core::ara::AraSourceAudio src;
        core::ara::AraAnalysisResult an;
        core::ara::AraRenderSettings set;
        core::ara::AraMusicalContext ctx;
        if (processor_.araSession().copySourceAndAnalysis(src, an, set, ctx)) {
            set.rootPitchClass = std::clamp(rootBox_.getSelectedId() - 1, 0, 11);
            set.scale = static_cast<core::ara::AraScaleType>(std::clamp(scaleBox_.getSelectedId() - 1, 0, 6));
            ctx.rootPitchClass = set.rootPitchClass;
            ctx.scale = set.scale;
            processor_.araSession().setMusicalContext(ctx);
            processor_.araSession().setRenderSettings(set, true);
        }
    };
    rootBox_.onChange = applyScaleChoice;
    scaleBox_.onChange = applyScaleChoice;
    harmBox_.onChange = [this]() {
        const auto m = static_cast<core::ara::AraHarmonyVoicingMode>(std::clamp(harmBox_.getSelectedId() - 1, 0, 6));
        processor_.araSession().setHarmonyConfig(core::ara::AraHarmonyEngine::makePresetConfig(m, 0.38f, 0.78f), true);
    };

    syncUiFromSession();
    startTimerHz(30);
}

AraTimelineEditorPanel::~AraTimelineEditorPanel() { stopTimer(); }

void AraTimelineEditorPanel::syncUiFromSession()
{
    const auto& ara = processor_.araSession();
    undoBtn_.setEnabled(ara.canUndo());
    redoBtn_.setEnabled(ara.canRedo());
    const bool playing = ara.clipStore().isAuditionPlaying();
    playBtn_.setButtonText(playing ? "Stop" : "Play");

    const int harmId = static_cast<int>(ara.harmonyConfig().mode) + 1;
    if (harmBox_.getSelectedId() != harmId)
        harmBox_.setSelectedId(harmId, juce::dontSendNotification);

    const auto tel = ara.getTelemetrySnapshot();
    statusLbl_.setText(
        "ARA2 v" + juce::String(tel.clipVersion) + (tel.isAnalyzing ? " | Analyzing..." : " | Ready"),
        juce::dontSendNotification);
}

void AraTimelineEditorPanel::timerCallback()
{
    animSec_ += 1.0f / 30.0f;
    viewport_.setAnimPhase(animSec_);
    syncUiFromSession();
    viewport_.repaint();
}

void AraTimelineEditorPanel::resized()
{
    auto r = getLocalBounds().reduced(8);
    auto topBar = r.removeFromTop(30);
    loadBtn_.setBounds(topBar.removeFromLeft(94)); topBar.removeFromLeft(4);
    demoBtn_.setBounds(topBar.removeFromLeft(82)); topBar.removeFromLeft(8);
    rootBox_.setBounds(topBar.removeFromLeft(56)); topBar.removeFromLeft(4);
    scaleBox_.setBounds(topBar.removeFromLeft(118)); topBar.removeFromLeft(4);
    harmBox_.setBounds(topBar.removeFromLeft(130)); topBar.removeFromLeft(8);
    playBtn_.setBounds(topBar.removeFromRight(66)); topBar.removeFromRight(6);
    statusLbl_.setBounds(topBar);

    r.removeFromTop(6);
    auto botBar = r.removeFromBottom(28);
    snapBtn_.setBounds(botBar.removeFromLeft(86)); botBar.removeFromLeft(4);
    flattenBtn_.setBounds(botBar.removeFromLeft(92)); botBar.removeFromLeft(4);
    quantBtn_.setBounds(botBar.removeFromLeft(96)); botBar.removeFromLeft(4);
    levelBtn_.setBounds(botBar.removeFromLeft(90)); botBar.removeFromLeft(8);
    undoBtn_.setBounds(botBar.removeFromLeft(64)); botBar.removeFromLeft(4);
    redoBtn_.setBounds(botBar.removeFromLeft(64)); botBar.removeFromLeft(8);
    exportWavBtn_.setBounds(botBar.removeFromRight(92)); botBar.removeFromRight(4);
    exportMidiBtn_.setBounds(botBar.removeFromRight(92));

    r.removeFromBottom(6);
    viewport_.setBounds(r);
}

void AraTimelineEditorPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff060b16u));
}

bool AraTimelineEditorPanel::hasAnyChildOverlap() const noexcept
{
    const std::vector<const juce::Component*> items = {
        &viewport_, &loadBtn_, &demoBtn_, &rootBox_, &scaleBox_, &harmBox_,
        &snapBtn_, &flattenBtn_, &quantBtn_, &levelBtn_, &undoBtn_, &redoBtn_,
        &exportMidiBtn_, &exportWavBtn_, &playBtn_, &statusLbl_
    };
    for (size_t i = 0; i < items.size(); ++i) {
        const auto a = items[i]->getBounds();
        if (a.isEmpty()) continue;
        for (size_t j = i + 1; j < items.size(); ++j) {
            const auto b = items[j]->getBounds();
            if (!b.isEmpty() && a.intersects(b))
                return true;
        }
    }
    return false;
}

void AraTimelineEditorWindow::launch(runtime::PlugitAudioProcessor& processor, juce::Component* anchor)
{
    auto panel = std::make_unique<AraTimelineEditorPanel>(processor);
    panel->setSize(980, 560);
    juce::DialogWindow::LaunchOptions opts;
    opts.dialogTitle = "MELODYA - ARA2 Pitch, Time Warp & Harmony Studio";
    opts.dialogBackgroundColour = juce::Colour(0xff060b16u);
    opts.content.setOwned(panel.release());
    opts.componentToCentreAround = anchor;
    opts.resizable = true;
    opts.useNativeTitleBar = true;
    opts.launchAsync();
}

} // namespace plugit::editor
