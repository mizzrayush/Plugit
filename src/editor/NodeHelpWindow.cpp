#include "plugit/editor/NodeHelpWindow.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/NodeHelpCatalog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/editor/WindowScaleUtils.h"
#include <array>

namespace plugit::editor {

class NodeHelpWindow::Content final : public juce::Component,
                                     public juce::DragAndDropContainer,
                                     private juce::Timer {
public:
    Content(runtime::PlugitAudioProcessor& hostProc,
            std::string typeId,
            std::function<void(const std::string&)> onInsert)
        : hostProc_(hostProc)
        , typeId_(std::move(typeId))
        , onInsert_(std::move(onInsert))
    {
        indexSidebar_ = std::make_unique<NodeHelpIndexSidebar>(hostProc_.registry(), typeId_);
        indexSidebar_->onTypeSelected = [this](const std::string& tid) {
            switchNodeType(tid);
        };
        addAndMakeVisible(*indexSidebar_);

        titleLbl_.setFont(juce::FontOptions(17.0f, juce::Font::bold));
        titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
        addAndMakeVisible(titleLbl_);

        catLbl_.setFont(12.0f);
        catLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        addAndMakeVisible(catLbl_);

        infoEditor_.setMultiLine(true);
        infoEditor_.setReadOnly(true);
        infoEditor_.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
        infoEditor_.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
        StudioAccessibility::configureControlMetadata(infoEditor_, "Node Documentation Details", "Parameters, ports and lesson steps", true);
        addAndMakeVisible(infoEditor_);

        playBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent).withAlpha(0.28f).overlaidWith(theme::live(ThemeToken::NodeBody)));
        playBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::InterfaceText));
        playBtn_.onClick = [this]() { triggerPreviewBurst(); };
        StudioAccessibility::configureButton(playBtn_, "Audition Node", "Play C3 test preview through the example patch");
        addAndMakeVisible(playBtn_);

        copyBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::Hover));
        copyBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::InterfaceText));
        copyBtn_.onClick = [this]() {
            if (miniCanvas_) {
                if (miniCanvas_->selectedCount() == 0)
                    miniCanvas_->selectAll();
                miniCanvas_->copySelected();
                copyBtn_.setButtonText("Copied! (Ctrl+V)");
                juce::Component::SafePointer<Content> safeThis(this);
                juce::Timer::callAfterDelay(1200, [safeThis]() {
                    if (safeThis) safeThis->copyBtn_.setButtonText("Copy Selected (Ctrl+C)");
                });
            }
        };
        StudioAccessibility::configureButton(copyBtn_, "Copy Example Nodes", "Copy example patch to clipboard");
        addAndMakeVisible(copyBtn_);

        insertBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0f5132));
        insertBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        insertBtn_.onClick = [this]() { if (onInsert_) onInsert_(typeId_); };
        insertBtn_.setTooltip("Click to insert or drag onto Canvas");
        StudioAccessibility::configureButton(insertBtn_, "Insert Node into Patch", "Instantiate this node on the active patch canvas");
        addAndMakeVisible(insertBtn_);

        dragBadgeLbl_.setText("Drag / Insert", juce::dontSendNotification);
        dragBadgeLbl_.setFont(juce::FontOptions(10.5f, juce::Font::bold));
        dragBadgeLbl_.setColour(juce::Label::backgroundColourId, theme::live(ThemeToken::NodeBody));
        dragBadgeLbl_.setColour(juce::Label::outlineColourId, theme::live(ThemeToken::MainAccent).withAlpha(0.55f));
        dragBadgeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        dragBadgeLbl_.setJustificationType(juce::Justification::centred);
        dragBadgeLbl_.setTooltip("Drag onto canvas or click to insert into active patch");
        dragBadgeLbl_.setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        dragBadgeLbl_.addMouseListener(this, false);
        addAndMakeVisible(dragBadgeLbl_);

        switchNodeType(typeId_);
        startTimerHz(50);
    }

    void switchNodeType(const std::string& nextTypeId)
    {
        if (nextTypeId.empty()) return;
        typeId_ = nextTypeId;
        if (indexSidebar_)
            indexSidebar_->setSelectedTypeId(typeId_);

        const nodes::NodeMetadata* meta_ = hostProc_.registry().find(typeId_);
        titleLbl_.setText(meta_ ? juce::String(meta_->displayName) : juce::String(typeId_), juce::dontSendNotification);
        catLbl_.setText((meta_ ? juce::String(meta_->category) : "Node") + "  |  " + juce::String(typeId_), juce::dontSendNotification);

        miniCanvas_.reset();
        miniProc_.reset();
        hostProc_.clearPreviewAudio();
        auditionBlocksLeft_ = 0;
        buildMiniLivePreview();

        juce::String details;
        details << lesson_.summary << "\n\nLesson Steps:\n";
        for (const auto& step : lesson_.numberedSteps)
            details << "  " << juce::String(step) << "\n";
        if (auto temp = hostProc_.registry().create(typeId_)) {
            details << "\nPorts:\n";
            for (const auto& p : temp->getPorts()) {
                const char* st = (p.type == core::SignalType::Audio) ? "Audio"
                               : (p.type == core::SignalType::CV ? "CV"
                               : (p.type == core::SignalType::Midi ? "MIDI" : "Data"));
                details << (p.isOutput ? "  Out [" : "  In  [") << st << "]: " << p.name << "\n";
            }
            details << "\nParameters:\n";
            for (const auto& pr : temp->getParameters()) {
                details << "  - " << pr.displayName << " [" << pr.minValue << " .. " << pr.maxValue << "] " << pr.unit;
                if (pr.choiceLabels && pr.choiceLabels[0] != '\0')
                    details << " (" << pr.choiceLabels << ")";
                details << "\n";
            }
        }
        infoEditor_.setText(details, juce::dontSendNotification);
        resized();
    }

    [[nodiscard]] const std::string& currentTypeId() const noexcept { return typeId_; }
    [[nodiscard]] NodeHelpIndexSidebar* sidebar() noexcept { return indexSidebar_.get(); }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (e.getDistanceFromDragStart() < 6)
            return;
        if (auto* dnd = juce::DragAndDropContainer::findParentDragContainerFor(this))
            dnd->startDragging("plugit-help:" + juce::String(typeId_), this);
        else
            startDragging("plugit-help:" + juce::String(typeId_), this);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.originalComponent == &dragBadgeLbl_ && e.getDistanceFromDragStart() < 6 && onInsert_)
            onInsert_(typeId_);
    }

    ~Content() override
    {
        stopTimer();
        hostProc_.clearPreviewAudio();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Surfaces));
        const auto scope = previewScopeBounds_.toFloat();
        g.setColour(theme::live(ThemeToken::Background));
        g.fillRoundedRectangle(scope, 6.0f);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(scope, 6.0f, 1.0f);

        juce::Path wave;
        for (size_t i = 0; i < previewBuf_.size(); ++i) {
            const float x = scope.getX() + 6.0f + (static_cast<float>(i) / static_cast<float>(previewBuf_.size() - 1)) * (scope.getWidth() - 12.0f);
            const float y = scope.getCentreY() - std::clamp(previewBuf_[i], -1.0f, 1.0f) * (scope.getHeight() * 0.42f);
            if (i == 0) wave.startNewSubPath(x, y); else wave.lineTo(x, y);
        }
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.strokePath(wave, juce::PathStrokeType(1.6f));
    }

    void resized() override
    {
        auto root = getLocalBounds();
        if (indexSidebar_) {
            const int sbW = std::clamp(root.getWidth() / 4, 150, 204);
            indexSidebar_->setBounds(root.removeFromLeft(sbW));
        }

        auto b = root.reduced(12);
        titleLbl_.setBounds(b.removeFromTop(24));
        catLbl_.setBounds(b.removeFromTop(18));
        b.removeFromTop(6);

        auto btns = b.removeFromBottom(30);
        const int playW = std::min(116, std::max(72, btns.getWidth() / 5));
        playBtn_.setBounds(btns.removeFromLeft(playW));
        btns.removeFromLeft(6);
        const int copyW = std::min(140, std::max(84, btns.getWidth() / 4));
        copyBtn_.setBounds(btns.removeFromLeft(copyW));
        btns.removeFromLeft(6);
        const int insW = std::min(166, std::max(90, btns.getWidth() / 2));
        insertBtn_.setBounds(btns.removeFromLeft(insW));
        btns.removeFromLeft(6);
        dragBadgeLbl_.setBounds(btns);
        b.removeFromBottom(8);

        previewScopeBounds_ = b.removeFromBottom(74);
        b.removeFromBottom(8);

        const int rightW = std::clamp(b.getWidth() * 38 / 100, 160, 252);
        auto rightDocs = b.removeFromRight(rightW);
        b.removeFromRight(8);
        infoEditor_.setBounds(rightDocs);
        if (miniCanvas_)
            miniCanvas_->setBounds(b);
    }

private:
    void buildMiniLivePreview()
    {
        const double sr = std::max(8000.0, hostProc_.currentSampleRateHz());
        miniProc_ = std::make_unique<runtime::PlugitAudioProcessor>();
        miniProc_->prepareToPlay(sr, 1024);
        {
            std::lock_guard<std::mutex> lock(miniProc_->modelMutex());
            lesson_ = NodeHelpCatalog::buildPlayableHelpPatch(typeId_, miniProc_->registry(), miniProc_->patchDocument());
        }
        miniProc_->recompileGraph();

        miniCanvas_ = std::make_unique<NodeCanvasComponent>(*miniProc_);
        miniCanvas_->setShowMinimap(false);
        miniCanvas_->setShowGraphStats(false);
        addAndMakeVisible(*miniCanvas_);
        miniCanvas_->fitAllNodes();

        triggerPreviewBurst(false);
    }

    void triggerPreviewBurst(bool streamToHost = true)
    {
        if (!miniProc_) return;
        const int blockSamples = std::clamp(static_cast<int>(std::llround(hostProc_.currentSampleRateHz() / 50.0)), 128, 2048);
        juce::AudioBuffer<float> buf(2, blockSamples);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.9f), 0);
        miniProc_->processBlock(buf, midi);

        if (streamToHost) {
            hostProc_.clearPreviewAudio();
            hostProc_.pushPreviewAudio(buf.getReadPointer(0), buf.getReadPointer(1), blockSamples);
            auditionBlocksLeft_ = 85;
            noteOffAfterBlocks_ = 30;
        }

        for (size_t i = 0; i < previewBuf_.size(); ++i) {
            const int idx = static_cast<int>((i * static_cast<size_t>(blockSamples - 1)) / (previewBuf_.size() - 1));
            previewBuf_[i] = buf.getSample(0, idx);
        }
        repaint();
    }

    void timerCallback() override
    {
        if (!miniProc_) return;
        const int blockSamples = std::clamp(static_cast<int>(std::llround(hostProc_.currentSampleRateHz() / 50.0)), 128, 2048);
        juce::AudioBuffer<float> buf(2, blockSamples);
        buf.clear();
        juce::MidiBuffer midi;
        if (noteOffAfterBlocks_ > 0) {
            --noteOffAfterBlocks_;
            if (noteOffAfterBlocks_ == 0)
                midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        }
        miniProc_->processBlock(buf, midi);
        if (auditionBlocksLeft_ > 0) {
            --auditionBlocksLeft_;
            hostProc_.pushPreviewAudio(buf.getReadPointer(0), buf.getReadPointer(1), blockSamples);
        }
        for (size_t i = 0; i < previewBuf_.size(); ++i) {
            const int idx = static_cast<int>((i * static_cast<size_t>(blockSamples - 1)) / (previewBuf_.size() - 1));
            previewBuf_[i] = buf.getSample(0, idx);
        }
        repaint();
    }

    runtime::PlugitAudioProcessor& hostProc_;
    std::string typeId_;
    std::function<void(const std::string&)> onInsert_;
    NodeHelpLesson lesson_;
    std::unique_ptr<runtime::PlugitAudioProcessor> miniProc_;
    std::unique_ptr<NodeCanvasComponent> miniCanvas_;
    std::array<float, 128> previewBuf_{};
    int auditionBlocksLeft_ = 0;
    int noteOffAfterBlocks_ = 0;

    std::unique_ptr<NodeHelpIndexSidebar> indexSidebar_;
    juce::Label titleLbl_, catLbl_;
    juce::TextEditor infoEditor_;
    juce::TextButton playBtn_{"Audition C3"};
    juce::TextButton copyBtn_{"Copy Selected (Ctrl+C)"};
    juce::TextButton insertBtn_{"Insert Node into Patch"};
    juce::Label dragBadgeLbl_;
    juce::Rectangle<int> previewScopeBounds_;
};

NodeHelpWindow::NodeHelpWindow(
    runtime::PlugitAudioProcessor& hostProcessor,
    const std::string& typeId,
    std::function<void(const std::string& typeId)> onInsertExample,
    std::function<void()> onClose)
    : juce::DocumentWindow("Plugit Interactive Node Help & Playable Example", theme::live(ThemeToken::Background), juce::DocumentWindow::allButtons)
    , onClose_(std::move(onClose))
{
    setUsingNativeTitleBar(true);
    setResizable(true, true);
    setContentOwned(new Content(hostProcessor, typeId, std::move(onInsertExample)), false);
    centreWithSize(1020, 600);
    setVisible(true);
}

NodeHelpWindow::~NodeHelpWindow() = default;

void NodeHelpWindow::switchNodeType(const std::string& typeId)
{
    if (auto* c = dynamic_cast<Content*>(getContentComponent()))
        c->switchNodeType(typeId);
}

std::string NodeHelpWindow::currentNodeTypeId() const
{
    if (const auto* c = dynamic_cast<const Content*>(getContentComponent()))
        return c->currentTypeId();
    return {};
}

NodeHelpIndexSidebar* NodeHelpWindow::indexSidebar() noexcept
{
    if (auto* c = dynamic_cast<Content*>(getContentComponent()))
        return c->sidebar();
    return nullptr;
}

void NodeHelpWindow::closeButtonPressed()
{
    if (onClose_) onClose_();
}

void NodeHelpWindow::resized()
{
    juce::DocumentWindow::resized();
    applyScaledDocumentWindowContent(*this, uiScale_);
}

void NodeHelpWindow::applyScale(float scale)
{
    uiScale_ = std::clamp(scale, 0.90f, 2.0f);
    applyScaledDocumentWindowContent(*this, uiScale_);
}

} // namespace plugit::editor
