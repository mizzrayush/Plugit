#pragma once
#include "plugit/model/RackCanvasModel.h"
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

namespace plugit::editor {

// Exposes all 19 RackCanvasState parameters inside SceneEditComponent's right inspector
// whenever a SceneWidgetKind::RackCanvas widget is selected.
class RackCanvasInspectorSection : public juce::Component {
public:
    RackCanvasInspectorSection();

    void loadFromState(const model::RackCanvasState& st);
    void writeToState(model::RackCanvasState& st) const;
    void setOnChange(std::function<void()> cb) { onChange_ = std::move(cb); }

    [[nodiscard]] int preferredHeight() const noexcept { return 472; }
    void resized() override;

private:
    std::function<void()> onChange_;
    bool updating_ = false;

    juce::Label header_;
    juce::Label statsLbl_;
    juce::TextButton resetViewBtn_{"Reset Rack Pan/Zoom"};

    juce::TextEditor rowsEd_, hpPerRowEd_, rowHeightEd_, railGapEd_, pxPerHpEd_;
    juce::TextEditor panXEd_, panYEd_, zoomEd_, minZoomEd_, maxZoomEd_;
    juce::TextEditor cableAlphaEd_, cableDroopEd_, cableThicknessEd_;
    juce::ToggleButton snapToHpBtn_{"Snap Modules to 1 HP"};
    juce::ToggleButton autoPushBtn_{"Auto-Push Overlap"};
    juce::ToggleButton showToolbarBtn_{"Show Rack Toolbar"};
    juce::ToggleButton allowAddBtn_{"Perform: Allow Add"};
    juce::ToggleButton allowMoveBtn_{"Perform: Allow Move"};
    juce::ToggleButton allowRemoveBtn_{"Perform: Allow Remove"};

    juce::Label rowsLbl_, rowGeomLbl_, zoomLbl_, panLbl_, cableLbl_;
};

} // namespace plugit::editor
