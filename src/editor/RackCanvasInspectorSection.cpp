#include "plugit/editor/RackCanvasInspectorSection.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>

namespace plugit::editor {

RackCanvasInspectorSection::RackCanvasInspectorSection()
{
    header_.setText("Rack Canvas (19 Params)", juce::dontSendNotification);
    header_.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    header_.setColour(juce::Label::textColourId, juce::Colour(0xff22d3ee));
    addAndMakeVisible(header_);

    statsLbl_.setText("Modules: 0 | Cables: 0", juce::dontSendNotification);
    statsLbl_.setFont(juce::FontOptions(11.0f));
    statsLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextMuted));
    addAndMakeVisible(statsLbl_);

    auto initLbl = [this](juce::Label& l, const char* txt) {
        l.setText(txt, juce::dontSendNotification);
        l.setFont(juce::FontOptions(10.5f));
        l.setColour(juce::Label::textColourId, juce::Colour(theme::kTextMuted));
        addAndMakeVisible(l);
    };
    initLbl(rowsLbl_, "Rows / HP per Row");
    initLbl(rowGeomLbl_, "Row H / Rail Gap / Px/HP");
    initLbl(panLbl_, "Pan X / Pan Y");
    initLbl(zoomLbl_, "Zoom / Min / Max");
    initLbl(cableLbl_, "Cable Alpha / Droop / Thick");

    auto initEd = [this](juce::TextEditor& ed, const char* tip) {
        ed.setTooltip(tip);
        ed.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0d1117));
        ed.setColour(juce::TextEditor::textColourId, juce::Colours::white);
        ed.onTextChange = [this]() {
            if (!updating_ && onChange_) onChange_();
        };
        addAndMakeVisible(ed);
    };
    initEd(rowsEd_, "rows (1..8)");
    initEd(hpPerRowEd_, "hpPerRow (16..256)");
    initEd(rowHeightEd_, "rowHeightPx");
    initEd(railGapEd_, "railGapPx");
    initEd(pxPerHpEd_, "pxPerHp");
    initEd(panXEd_, "panX");
    initEd(panYEd_, "panY");
    initEd(zoomEd_, "zoom");
    initEd(minZoomEd_, "minZoom");
    initEd(maxZoomEd_, "maxZoom");
    initEd(cableAlphaEd_, "cableAlpha (0..1)");
    initEd(cableDroopEd_, "cableDroop (0..1)");
    initEd(cableThicknessEd_, "cableThickness (px)");

    auto initTog = [this](juce::ToggleButton& tb) {
        tb.setColour(juce::ToggleButton::textColourId, juce::Colour(theme::kTextPrimary));
        tb.onClick = [this]() {
            if (!updating_ && onChange_) onChange_();
        };
        addAndMakeVisible(tb);
    };
    initTog(snapToHpBtn_);
    initTog(autoPushBtn_);
    initTog(showToolbarBtn_);
    initTog(allowAddBtn_);
    initTog(allowMoveBtn_);
    initTog(allowRemoveBtn_);

    resetViewBtn_.onClick = [this]() {
        updating_ = true;
        panXEd_.setText("0", juce::dontSendNotification);
        panYEd_.setText("0", juce::dontSendNotification);
        zoomEd_.setText("1.00", juce::dontSendNotification);
        updating_ = false;
        if (onChange_) onChange_();
    };
    addAndMakeVisible(resetViewBtn_);
}

void RackCanvasInspectorSection::loadFromState(const model::RackCanvasState& st)
{
    updating_ = true;
    statsLbl_.setText("Modules: " + juce::String(static_cast<int>(st.modules.size()))
                          + " | Cables: " + juce::String(static_cast<int>(st.cables.size())),
                      juce::dontSendNotification);

    rowsEd_.setText(juce::String(st.rows), juce::dontSendNotification);
    hpPerRowEd_.setText(juce::String(st.hpPerRow), juce::dontSendNotification);
    rowHeightEd_.setText(juce::String(st.rowHeightPx, 1), juce::dontSendNotification);
    railGapEd_.setText(juce::String(st.railGapPx, 1), juce::dontSendNotification);
    pxPerHpEd_.setText(juce::String(st.pxPerHp, 1), juce::dontSendNotification);
    panXEd_.setText(juce::String(st.panX, 1), juce::dontSendNotification);
    panYEd_.setText(juce::String(st.panY, 1), juce::dontSendNotification);
    zoomEd_.setText(juce::String(st.zoom, 2), juce::dontSendNotification);
    minZoomEd_.setText(juce::String(st.minZoom, 2), juce::dontSendNotification);
    maxZoomEd_.setText(juce::String(st.maxZoom, 2), juce::dontSendNotification);
    cableAlphaEd_.setText(juce::String(st.cableAlpha, 2), juce::dontSendNotification);
    cableDroopEd_.setText(juce::String(st.cableDroop, 2), juce::dontSendNotification);
    cableThicknessEd_.setText(juce::String(st.cableThickness, 2), juce::dontSendNotification);

    snapToHpBtn_.setToggleState(st.snapToHp, juce::dontSendNotification);
    autoPushBtn_.setToggleState(st.autoPushOverlap, juce::dontSendNotification);
    showToolbarBtn_.setToggleState(st.showToolbar, juce::dontSendNotification);
    allowAddBtn_.setToggleState(st.allowPerformAdd, juce::dontSendNotification);
    allowMoveBtn_.setToggleState(st.allowPerformMove, juce::dontSendNotification);
    allowRemoveBtn_.setToggleState(st.allowPerformRemove, juce::dontSendNotification);
    updating_ = false;
}

void RackCanvasInspectorSection::writeToState(model::RackCanvasState& st) const
{
    auto pf = [](const juce::TextEditor& ed, float cur, float lo, float hi) {
        const auto s = ed.getText().trim();
        return s.isEmpty() ? cur : std::clamp(s.getFloatValue(), lo, hi);
    };
    auto pi = [](const juce::TextEditor& ed, int cur, int lo, int hi) {
        const auto s = ed.getText().trim();
        return s.isEmpty() ? cur : std::clamp(s.getIntValue(), lo, hi);
    };

    st.rows = pi(rowsEd_, st.rows, 1, 8);
    st.hpPerRow = pi(hpPerRowEd_, st.hpPerRow, 16, 256);
    st.rowHeightPx = pf(rowHeightEd_, st.rowHeightPx, 64.0f, 360.0f);
    st.railGapPx = pf(railGapEd_, st.railGapPx, 0.0f, 48.0f);
    st.pxPerHp = pf(pxPerHpEd_, st.pxPerHp, 4.0f, 32.0f);
    st.panX = pf(panXEd_, st.panX, -2000.0f, 2000.0f);
    st.panY = pf(panYEd_, st.panY, -2000.0f, 2000.0f);
    st.minZoom = pf(minZoomEd_, st.minZoom, 0.1f, 2.0f);
    st.maxZoom = pf(maxZoomEd_, st.maxZoom, std::max(0.5f, st.minZoom), 6.0f);
    st.zoom = pf(zoomEd_, st.zoom, st.minZoom, st.maxZoom);
    st.cableAlpha = pf(cableAlphaEd_, st.cableAlpha, 0.05f, 1.0f);
    st.cableDroop = pf(cableDroopEd_, st.cableDroop, 0.0f, 1.5f);
    st.cableThickness = pf(cableThicknessEd_, st.cableThickness, 0.8f, 6.0f);

    st.snapToHp = snapToHpBtn_.getToggleState();
    st.autoPushOverlap = autoPushBtn_.getToggleState();
    st.showToolbar = showToolbarBtn_.getToggleState();
    st.allowPerformAdd = allowAddBtn_.getToggleState();
    st.allowPerformMove = allowMoveBtn_.getToggleState();
    st.allowPerformRemove = allowRemoveBtn_.getToggleState();
}

void RackCanvasInspectorSection::resized()
{
    const int w = getWidth();
    int y = 0;
    header_.setBounds(0, y, w, 20); y += 22;
    statsLbl_.setBounds(0, y, w, 16); y += 18;

    rowsLbl_.setBounds(0, y, w, 14); y += 15;
    {
        const int hw = std::max(40, (w - 4) / 2);
        rowsEd_.setBounds(0, y, hw, 22);
        hpPerRowEd_.setBounds(hw + 4, y, hw, 22);
        y += 26;
    }

    rowGeomLbl_.setBounds(0, y, w, 14); y += 15;
    {
        const int tw = std::max(30, (w - 8) / 3);
        rowHeightEd_.setBounds(0, y, tw, 22);
        railGapEd_.setBounds(tw + 4, y, tw, 22);
        pxPerHpEd_.setBounds((tw + 4) * 2, y, tw, 22);
        y += 26;
    }

    panLbl_.setBounds(0, y, w, 14); y += 15;
    {
        const int hw = std::max(40, (w - 4) / 2);
        panXEd_.setBounds(0, y, hw, 22);
        panYEd_.setBounds(hw + 4, y, hw, 22);
        y += 26;
    }

    zoomLbl_.setBounds(0, y, w, 14); y += 15;
    {
        const int tw = std::max(30, (w - 8) / 3);
        zoomEd_.setBounds(0, y, tw, 22);
        minZoomEd_.setBounds(tw + 4, y, tw, 22);
        maxZoomEd_.setBounds((tw + 4) * 2, y, tw, 22);
        y += 26;
    }

    cableLbl_.setBounds(0, y, w, 14); y += 15;
    {
        const int tw = std::max(30, (w - 8) / 3);
        cableAlphaEd_.setBounds(0, y, tw, 22);
        cableDroopEd_.setBounds(tw + 4, y, tw, 22);
        cableThicknessEd_.setBounds((tw + 4) * 2, y, tw, 22);
        y += 26;
    }

    auto rowTog = [&](juce::ToggleButton& tb) {
        tb.setBounds(0, y, w, 20);
        y += 22;
    };
    rowTog(snapToHpBtn_);
    rowTog(autoPushBtn_);
    rowTog(showToolbarBtn_);
    rowTog(allowAddBtn_);
    rowTog(allowMoveBtn_);
    rowTog(allowRemoveBtn_);

    resetViewBtn_.setBounds(0, y + 4, w, 24);
}

} // namespace plugit::editor
