#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/AudioPlayerNode.h"
#include "plugit/nodes/DatitVmNode.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace plugit::editor {

namespace {

class FeedRowComponent final : public juce::Component, public juce::FileDragAndDropTarget {
public:
    FeedRowComponent(runtime::PlugitAudioProcessor& proc,
                     uint64_t nodeId,
                     uint32_t feedIndex,
                     std::string feedName,
                     std::function<void()> onChanged)
        : processor_(proc)
        , nodeId_(nodeId)
        , feedIndex_(feedIndex)
        , feedName_(std::move(feedName))
        , onChanged_(std::move(onChanged))
    {
        titleLabel_.setText("Feed: " + (feedName_.empty() ? ("#" + juce::String(feedIndex_)) : juce::String(feedName_)),
                            juce::dontSendNotification);
        titleLabel_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        titleLabel_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
        addAndMakeVisible(titleLabel_);

        statusLabel_.setText("Drop .wav or click Load", juce::dontSendNotification);
        statusLabel_.setFont(10.0f);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextMuted));
        addAndMakeVisible(statusLabel_);

        loadBtn_.setTooltip("Load .wav file into Datit feed worker");
        loadBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
        loadBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        loadBtn_.onClick = [this]() { openWavPicker(); };
        addAndMakeVisible(loadBtn_);

        testBtn_.setTooltip("Generate 4800-sample sine sweep into feed block");
        testBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
        testBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
        testBtn_.onClick = [this]() { triggerTestSweep(); };
        addAndMakeVisible(testBtn_);
    }

    void paint(juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced(1.0f);
        g.setColour(juce::Colour(dragHover_ ? 0xff163348u : 0xff111923u));
        g.fillRoundedRectangle(b, 5.0f);
        g.setColour(juce::Colour(dragHover_ ? theme::kAccentCyan : theme::kBorderSubtle));
        g.drawRoundedRectangle(b, 5.0f, dragHover_ ? 1.5f : 1.0f);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(6, 4);
        auto right = area.removeFromRight(104);
        testBtn_.setBounds(right.removeFromRight(42).reduced(1, 3));
        right.removeFromRight(3);
        loadBtn_.setBounds(right.reduced(1, 3));
        area.removeFromRight(4);
        titleLabel_.setBounds(area.removeFromTop(18));
        statusLabel_.setBounds(area);
    }

    bool isInterestedInFileDrag(const juce::StringArray& files) override
    {
        for (const auto& f : files) {
            if (juce::File(f).getFileExtension().toLowerCase() == ".wav")
                return true;
        }
        return false;
    }

    void fileDragEnter(const juce::StringArray&, int, int) override
    {
        dragHover_ = true;
        repaint();
    }

    void fileDragExit(const juce::StringArray&) override
    {
        dragHover_ = false;
        repaint();
    }

    void filesDropped(const juce::StringArray& files, int, int) override
    {
        dragHover_ = false;
        if (files.isEmpty()) { repaint(); return; }
        const juce::File f(files[0]);
        if (f.existsAsFile() && f.getFileExtension().toLowerCase() == ".wav")
            applyWavFile(f);
        else
            repaint();
    }

private:
    void applyWavFile(const juce::File& file)
    {
        bool ok = false;
        const std::string pathStr = file.getFullPathName().toStdString();
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
                if (auto* vm = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get())) {
                    ok = vm->triggerFeedFile(feedIndex_, pathStr);
                    if (ok) nm->state["lastFeedPath"] = pathStr;
                }
            }
        }
        statusLabel_.setText(ok ? ("Fed: " + file.getFileName()) : "WAV load failed", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(ok ? 0xff34d399u : 0xfff87171u));
        repaint();
        if (ok && onChanged_) onChanged_();
    }

    void openWavPicker()
    {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Load .wav for Feed \"" + juce::String(feedName_) + "\"",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.wav");
        juce::Component::SafePointer<FeedRowComponent> safeThis(this);
        chooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (safeThis == nullptr) return;
                const auto f = fc.getResult();
                if (f.existsAsFile())
                    safeThis->applyWavFile(f);
            });
    }

    void triggerTestSweep()
    {
        constexpr size_t kN = 4800;
        std::vector<float> ch0(kN), ch1(kN);
        double ph = 0.0;
        for (size_t i = 0; i < kN; ++i) {
            const double frac = static_cast<double>(i) / static_cast<double>(kN);
            const double freq = 110.0 * std::pow(16.0, frac);
            ph += 6.28318530717958647692 * freq / 48000.0;
            const float env = static_cast<float>(std::sin(3.14159265358979323846 * frac));
            ch0[i] = env * static_cast<float>(std::sin(ph));
            ch1[i] = env * static_cast<float>(std::cos(ph));
        }

        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
                if (auto* vm = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get()))
                    ok = vm->triggerFeedSamples(feedIndex_, ch0, ch1, 48000.0);
            }
        }
        statusLabel_.setText(ok ? "Fed 4800-spl stereo sweep" : "Feed trigger unavailable", juce::dontSendNotification);
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(ok ? 0xff34d399u : 0xfff87171u));
        repaint();
        if (ok && onChanged_) onChanged_();
    }

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    uint32_t feedIndex_ = 0;
    std::string feedName_;
    std::function<void()> onChanged_;
    bool dragHover_ = false;
    std::unique_ptr<juce::FileChooser> chooser_;

    juce::Label titleLabel_;
    juce::Label statusLabel_;
    juce::TextButton loadBtn_{"Load .wav"};
    juce::TextButton testBtn_{"Test"};
};

class AudioPlayerFileRowComponent final : public juce::Component {
public:
    AudioPlayerFileRowComponent(runtime::PlugitAudioProcessor& proc,
                                uint64_t nodeId,
                                std::function<void()> onChanged)
        : processor_(proc)
        , nodeId_(nodeId)
        , onChanged_(std::move(onChanged))
    {
        titleLabel_.setText("Audio File (WAV / AIFF / FLAC)", juce::dontSendNotification);
        titleLabel_.setFont(11.0f);
        titleLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        addAndMakeVisible(titleLabel_);

        pathEdit_.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
        pathEdit_.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
        pathEdit_.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
        pathEdit_.setFont(11.0f);
        pathEdit_.onReturnKey = [this]() { applyPath(pathEdit_.getText().toStdString()); };
        pathEdit_.onFocusLost = [this]() { applyPath(pathEdit_.getText().toStdString()); };
        addAndMakeVisible(pathEdit_);

        browseBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
        browseBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        browseBtn_.onClick = [this]() { openPicker(); };
        addAndMakeVisible(browseBtn_);

        syncFromNode();
    }

    void resized() override
    {
        auto r = getLocalBounds();
        titleLabel_.setBounds(r.removeFromTop(16));
        browseBtn_.setBounds(r.removeFromRight(68).reduced(1, 2));
        pathEdit_.setBounds(r.reduced(0, 2));
    }

private:
    void syncFromNode()
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
            const auto src = std::string(nm->processor->getProgramSource());
            pathEdit_.setText(juce::String::fromUTF8(src.c_str()), juce::dontSendNotification);
            if (const auto* player = dynamic_cast<const nodes::AudioPlayerNode*>(nm->processor.get())) {
                const auto st = player->loadState();
                browseBtn_.setButtonText(st == nodes::AudioPlayerNode::LoadState::MissingFile ? "Locate..." : "Load...");
            }
        }
    }

    void applyPath(const std::string& pathStr)
    {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
                if (nm->processor->getProgramSource() == pathStr)
                    return;
                processor_.patchDocument().commitHistoryCheckpoint("Set Audio Player File");
                (void)nm->processor->setProgramSource(pathStr);
                if (!nm->state.is_object())
                    nm->state = nlohmann::json::object();
                nm->state["source"] = pathStr;
                nm->state["assetPath"] = pathStr;
            }
        }
        syncFromNode();
        if (onChanged_)
            onChanged_();
    }

    void openPicker()
    {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Load Audio File (.wav, .aif, .flac)",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.wav;*.aif;*.aiff;*.flac");
        juce::Component::SafePointer<AudioPlayerFileRowComponent> safeThis(this);
        chooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (safeThis == nullptr)
                    return;
                const auto f = fc.getResult();
                if (f.existsAsFile())
                    safeThis->applyPath(f.getFullPathName().toStdString());
            });
    }

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    std::function<void()> onChanged_;
    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Label titleLabel_;
    juce::TextEditor pathEdit_;
    juce::TextButton browseBtn_{"Load..."};
};

} // namespace

void NodeInspectorComponent::appendFeedRowForNode(uint64_t nodeId, uint32_t feedIndex, const std::string& feedName)
{
    auto row = std::make_unique<FeedRowComponent>(
        processor_, nodeId, feedIndex, feedName,
        [this]() { if (onMutated) onMutated(); });
    if (auto* viewed = viewport_.getViewedComponent())
        viewed->addAndMakeVisible(*row);
    feedRows_.push_back(std::move(row));
}

void NodeInspectorComponent::appendAudioPlayerFileRow(uint64_t nodeId)
{
    auto row = std::make_unique<AudioPlayerFileRowComponent>(
        processor_, nodeId,
        [this]() { if (onMutated) onMutated(); });
    if (auto* viewed = viewport_.getViewedComponent())
        viewed->addAndMakeVisible(*row);
    feedRows_.push_back(std::move(row));
}

} // namespace plugit::editor
