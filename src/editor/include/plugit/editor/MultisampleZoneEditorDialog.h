#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/dsp/MultisampleModel.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace plugit::editor {

// Studio Zone Mapping Editor Modal (7.194): interactive key/velocity grid,
// filename token auto-mapping, split tools, and SFZ / .plugsamplepack I/O.
class MultisampleZoneEditorDialog final : public juce::Component,
                                          public juce::FileDragAndDropTarget {
public:
    MultisampleZoneEditorDialog(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    // Headless & Studio API actions
    void createRegionForTest(const std::string& samplePath, int loKey, int hiKey, int rootKey, int loVel, int hiVel);
    bool splitSelectedRegionByKey(int splitKey);
    bool splitSelectedRegionByVel(int splitVel);
    void autoMapFilenameTokens();
    bool exportSfzToFile(const std::filesystem::path& outPath, std::string* errOut = nullptr) const;
    bool importSfzFromFile(const std::filesystem::path& sfzPath, std::string* errOut = nullptr);
    bool packSamplePackToFile(const std::filesystem::path& packPath, std::string* errOut = nullptr) const;

    [[nodiscard]] size_t regionCount() const noexcept { return bank_.regions.size(); }
    [[nodiscard]] int selectedRegionIndex() const noexcept { return selectedIndex_; }
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;

    std::function<void()> onClose;
    std::function<void()> onBankApplied;

private:
    void pullFromNode();
    void pushToNode();
    void syncInspectorFields();
    void applyInspectorFields();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    core::dsp::MultisampleBank bank_;
    int selectedIndex_ = -1;

    juce::Rectangle<int> cardBounds_;
    juce::Rectangle<int> gridBounds_;

    juce::Label headerLbl_;
    juce::Label statusLbl_;
    juce::TextButton closeBtn_{"Close"};
    juce::TextButton addWavBtn_{"Add WAV..."};
    juce::TextButton autoMapBtn_{"Auto-Map"};
    juce::TextButton splitKeyBtn_{"Split Key"};
    juce::TextButton splitVelBtn_{"Split Vel"};
    juce::TextButton importSfzBtn_{"Import SFZ"};
    juce::TextButton exportSfzBtn_{"Export SFZ"};
    juce::TextButton packBtn_{"Pack..."};

    juce::Label loKeyLbl_{{}, "LoKey"}, hiKeyLbl_{{}, "HiKey"}, rootLbl_{{}, "Root"},
                loVelLbl_{{}, "LoVel"}, hiVelLbl_{{}, "HiVel"};
    juce::TextEditor loKeyEdit_, hiKeyEdit_, rootEdit_, loVelEdit_, hiVelEdit_;

    std::unique_ptr<juce::FileChooser> chooser_;
};

} // namespace plugit::editor
