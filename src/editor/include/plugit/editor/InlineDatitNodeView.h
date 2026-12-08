#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/DatitVisualGraphView.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <string>

namespace plugit::editor {

class InlineDatitNodeView final : public juce::Component,
                                  private juce::CodeDocument::Listener,
                                  private juce::Timer {
public:
    InlineDatitNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineDatitNodeView() override;

    void syncFromModelIfNeeded();
    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onGraphOrSourceChanged;
    std::function<void(uint64_t nodeId)> onPopOutToIde;
    std::function<void(uint64_t nodeId)> onCollapseRequested;

private:
    class ScopeStrip final : public juce::Component {
    public:
        ScopeStrip(runtime::PlugitAudioProcessor& proc, uint64_t nid) : processor_(proc), nodeId_(nid)
        {
            setInterceptsMouseClicks(false, false);
        }
        void paint(juce::Graphics& g) override;
    private:
        runtime::PlugitAudioProcessor& processor_;
        uint64_t nodeId_ = 0;
    };

    void codeDocumentTextInserted(const juce::String&, int) override;
    void codeDocumentTextDeleted(int, int) override;
    void timerCallback() override;
    void compileAndApply(bool resetState, bool recordUndo);
    void showExamplesMenu();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    ScopeStrip scopeStrip_;
    juce::TextButton newBtn_{"New"};
    juce::TextButton runBtn_{"Run"};
    juce::TextButton examplesBtn_{"Examples"};
    juce::TextButton popOutBtn_{"IDE"};
    juce::TextButton collapseBtn_{"_"};
    juce::Label statusLbl_{"", "OK"};

    juce::CodeDocument codeDoc_;
    DatitTokeniser tokeniser_;
    juce::CodeEditorComponent codeEditor_;
    DatitVisualGraphView visualGraph_;

    std::string lastSyncedSource_;
    bool suppressDocSync_ = false;
    bool pendingDebouncedCompile_ = false;
    int debounceCountdownTicks_ = 0;
};

} // namespace plugit::editor
