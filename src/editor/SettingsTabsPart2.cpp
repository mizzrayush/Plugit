#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/editor/SettingsVst3Tab.h"
#include <nlohmann/json.hpp>
#include <fstream>

namespace plugit::editor {

// ============================================================================
// Tab 4: Live Appearance Engine (22 Tokens, Contrast, Eyedropper, 14 Swatches, Randomise)
// ============================================================================
class SettingsDialogComponent::AppearanceTabPanel final : public juce::Component {
public:
    AppearanceTabPanel(StudioPreferences& prefs, std::function<void()> onLiveChanged)
        : prefs_(prefs)
        , onLiveChanged_(std::move(onLiveChanged))
    {
        skinLbl_.setText("Skin Preset", juce::dontSendNotification);
        addAndMakeVisible(skinLbl_);

        const auto& skins = StudioTheme::builtInSkins();
        for (size_t i = 0; i < skins.size(); ++i)
            skinCombo_.addItem(skins[i].name, static_cast<int>(i + 1));
        skinCombo_.setSelectedId(1, juce::dontSendNotification);
        skinCombo_.onChange = [this]() {
            const int id = skinCombo_.getSelectedId();
            const auto& all = StudioTheme::builtInSkins();
            if (id >= 1 && static_cast<size_t>(id - 1) < all.size()) {
                pushUndoSnapshot();
                const auto& sk = all[static_cast<size_t>(id - 1)];
                prefs_.themeColors = sk.tokens;
                prefs_.textContrast = sk.textContrast;
                contrastSlider_.setValue(std::round(prefs_.textContrast * 100.0f), juce::dontSendNotification);
                refreshSwatchColors();
                applyLive();
            }
        };
        addAndMakeVisible(skinCombo_);

        importLookBtn_.onClick = [this]() { importPluglookFile(); };
        addAndMakeVisible(importLookBtn_);

        exportLookBtn_.onClick = [this]() { exportPluglookFile(); };
        addAndMakeVisible(exportLookBtn_);

        undoThemeBtn_.onClick = [this]() { undoTheme(); };
        undoThemeBtn_.setEnabled(false);
        addAndMakeVisible(undoThemeBtn_);

        redoThemeBtn_.onClick = [this]() { redoTheme(); };
        redoThemeBtn_.setEnabled(false);
        addAndMakeVisible(redoThemeBtn_);

        contrastLbl_.setText("Text Contrast", juce::dontSendNotification);
        addAndMakeVisible(contrastLbl_);

        contrastSlider_.setRange(0.0, 100.0, 1.0);
        contrastSlider_.setValue(std::round(prefs_.textContrast * 100.0f), juce::dontSendNotification);
        contrastSlider_.setTextValueSuffix("%");
        contrastSlider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 22);
        contrastSlider_.onDragStart = [this]() { pushUndoSnapshot(); };
        contrastSlider_.onValueChange = [this]() {
            prefs_.textContrast = static_cast<float>(contrastSlider_.getValue()) * 0.01f;
            applyLive();
        };
        addAndMakeVisible(contrastSlider_);

        eyedropperBtn_.onClick = [this]() { toggleEyedropper(); };
        addAndMakeVisible(eyedropperBtn_);

        randomiseBtn_.onClick = [this]() {
            pushUndoSnapshot();
            prefs_.themeColors = StudioTheme::instance().generateHarmoniousRandom();
            refreshSwatchColors();
            applyLive();
        };
        addAndMakeVisible(randomiseBtn_);

        resetBtn_.onClick = [this]() {
            pushUndoSnapshot();
            prefs_.resetThemeToFactory();
            contrastSlider_.setValue(100.0, juce::dontSendNotification);
            skinCombo_.setSelectedId(1, juce::dontSendNotification);
            refreshSwatchColors();
            applyLive();
        };
        addAndMakeVisible(resetBtn_);

        hexLbl_.setText("Token Hex:", juce::dontSendNotification);
        addAndMakeVisible(hexLbl_);

        hexEdit_.setText(juce::String::toHexString(static_cast<int>(prefs_.themeColors[selectedToken_])).paddedLeft('0', 8),
                         juce::dontSendNotification);
        hexEdit_.onReturnKey = [this]() { commitHexEdit(); };
        hexEdit_.onFocusLost = [this]() { commitHexEdit(); };
        addAndMakeVisible(hexEdit_);

        pickerBtn_.onClick = [this]() { openColorPickerPopover(); };
        addAndMakeVisible(pickerBtn_);

        swatchesLbl_.setText("Custom Swatches (click to apply to selected token, right-click to save current):", juce::dontSendNotification);
        swatchesLbl_.setFont(11.0f);
        addAndMakeVisible(swatchesLbl_);

        for (size_t i = 0; i < tokenButtons_.size(); ++i) {
            auto& b = tokenButtons_[i];
            b.setButtonText(StudioTheme::tokenName(i));
            b.onClick = [this, i]() {
                selectedToken_ = i;
                hexEdit_.setText(juce::Colour(prefs_.themeColors[i]).toDisplayString(false), juce::dontSendNotification);
                refreshSwatchColors();
                openColorPickerPopover();
            };
            addAndMakeVisible(b);
        }

        for (size_t i = 0; i < customSwatchBtns_.size(); ++i) {
            auto& b = customSwatchBtns_[i];
            b.onClick = [this, i]() {
                if (juce::ModifierKeys::getCurrentModifiers().isRightButtonDown()
                    || juce::ModifierKeys::getCurrentModifiers().isShiftDown()) {
                    prefs_.customSwatches[i] = prefs_.themeColors[selectedToken_];
                } else {
                    pushUndoSnapshot();
                    prefs_.themeColors[selectedToken_] = prefs_.customSwatches[i];
                    applyLive();
                }
                refreshSwatchColors();
            };
            addAndMakeVisible(b);
        }

        refreshSwatchColors();
    }

    bool cancelEyedropperIfActive()
    {
        if (!eyedropperActive_) return false;
        eyedropperActive_ = false;
        eyedropperBtn_.setButtonText("Eyedropper");
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint();
        return true;
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (eyedropperActive_) {
            if (auto* top = getTopLevelComponent()) {
                const auto pt = e.getEventRelativeTo(top).getPosition();
                auto snap = top->createComponentSnapshot(top->getLocalBounds());
                if (snap.isValid() && snap.getBounds().contains(pt)) {
                    pushUndoSnapshot();
                    prefs_.themeColors[selectedToken_] = snap.getPixelAt(pt.x, pt.y).withAlpha(1.0f).getARGB();
                    refreshSwatchColors();
                    applyLive();
                }
            }
            cancelEyedropperIfActive();
        }
    }

    void paint(juce::Graphics& g) override
    {
        if (eyedropperActive_) {
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.18f));
            g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.0f);
            g.setColour(theme::live(ThemeToken::MainAccent));
            g.drawText("EYEDROPPER ACTIVE — Click anywhere inside panel to sample pixel, or press Esc to cancel",
                       getLocalBounds().removeFromTop(20), juce::Justification::centred);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds();

        auto skinRow = b.removeFromTop(26);
        skinLbl_.setBounds(skinRow.removeFromLeft(74));
        skinCombo_.setBounds(skinRow.removeFromLeft(std::min(190, std::max(100, skinRow.getWidth() - 250))));
        skinRow.removeFromLeft(6);
        importLookBtn_.setBounds(skinRow.removeFromLeft(110));
        skinRow.removeFromLeft(4);
        exportLookBtn_.setBounds(skinRow.removeFromLeft(110));
        b.removeFromTop(6);

        auto top = b.removeFromTop(26);
        resetBtn_.setBounds(top.removeFromRight(58));
        top.removeFromRight(4);
        randomiseBtn_.setBounds(top.removeFromRight(80));
        top.removeFromRight(4);
        eyedropperBtn_.setBounds(top.removeFromRight(82));
        top.removeFromRight(4);
        redoThemeBtn_.setBounds(top.removeFromRight(46));
        top.removeFromRight(3);
        undoThemeBtn_.setBounds(top.removeFromRight(46));
        top.removeFromRight(6);
        contrastLbl_.setBounds(top.removeFromLeft(std::min(82, top.getWidth())));
        contrastSlider_.setBounds(top);
        b.removeFromTop(6);

        auto hexRow = b.removeFromTop(24);
        hexLbl_.setBounds(hexRow.removeFromLeft(78));
        hexEdit_.setBounds(hexRow.removeFromLeft(100));
        hexRow.removeFromLeft(6);
        pickerBtn_.setBounds(hexRow.removeFromLeft(std::min(156, hexRow.getWidth())));
        b.removeFromTop(6);

        const bool twoRows = (b.getWidth() < 420);
        auto swArea = b.removeFromBottom(twoRows ? 54 : 26);
        b.removeFromBottom(2);
        swatchesLbl_.setBounds(b.removeFromBottom(16));
        b.removeFromBottom(6);

        const int colsPerRow = twoRows ? 7 : static_cast<int>(customSwatchBtns_.size());
        const int swW = std::max(22, (swArea.getWidth() - (colsPerRow - 1) * 4) / colsPerRow);
        for (size_t i = 0; i < customSwatchBtns_.size(); ++i) {
            const int c = static_cast<int>(i) % colsPerRow;
            const int r = static_cast<int>(i) / colsPerRow;
            customSwatchBtns_[i].setBounds(swArea.getX() + c * (swW + 4), swArea.getY() + r * 26, swW, 23);
        }

        const int cols = 4;
        const int cellW = (b.getWidth() - (cols - 1) * 6) / cols;
        const int cellH = std::clamp((b.getHeight() - 5 * 5) / 6, 22, 36);
        for (size_t i = 0; i < tokenButtons_.size(); ++i) {
            const int c = static_cast<int>(i) % cols;
            const int r = static_cast<int>(i) / cols;
            tokenButtons_[i].setBounds(b.getX() + c * (cellW + 6), b.getY() + r * (cellH + 5), cellW, cellH);
        }
    }

private:
    struct ThemeSnapshot {
        std::array<uint32_t, StudioPreferences::kThemeTokenCount> colors{};
        float contrast = 1.0f;
    };

    void pushUndoSnapshot()
    {
        undoStack_.push_back(ThemeSnapshot{prefs_.themeColors, prefs_.textContrast});
        if (undoStack_.size() > 64)
            undoStack_.erase(undoStack_.begin());
        redoStack_.clear();
        updateUndoRedoButtons();
    }

    void undoTheme()
    {
        if (undoStack_.empty()) return;
        redoStack_.push_back(ThemeSnapshot{prefs_.themeColors, prefs_.textContrast});
        const auto snap = undoStack_.back();
        undoStack_.pop_back();
        prefs_.themeColors = snap.colors;
        prefs_.textContrast = snap.contrast;
        contrastSlider_.setValue(std::round(prefs_.textContrast * 100.0f), juce::dontSendNotification);
        refreshSwatchColors();
        applyLive();
        updateUndoRedoButtons();
    }

    void redoTheme()
    {
        if (redoStack_.empty()) return;
        undoStack_.push_back(ThemeSnapshot{prefs_.themeColors, prefs_.textContrast});
        const auto snap = redoStack_.back();
        redoStack_.pop_back();
        prefs_.themeColors = snap.colors;
        prefs_.textContrast = snap.contrast;
        contrastSlider_.setValue(std::round(prefs_.textContrast * 100.0f), juce::dontSendNotification);
        refreshSwatchColors();
        applyLive();
        updateUndoRedoButtons();
    }

    void updateUndoRedoButtons()
    {
        undoThemeBtn_.setEnabled(!undoStack_.empty());
        redoThemeBtn_.setEnabled(!redoStack_.empty());
    }

    void importPluglookFile()
    {
        lookChooser_ = std::make_unique<juce::FileChooser>(
            "Import .pluglook Theme", StudioPreferences::libraryRootDir(), "*.pluglook;*.json");
        juce::Component::SafePointer<AppearanceTabPanel> safeThis(this);
        lookChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (!f.existsAsFile()) return;
                const auto j = nlohmann::json::parse(f.loadFileAsString().toStdString(), nullptr, false);
                std::array<uint32_t, StudioPreferences::kThemeTokenCount> parsed{};
                float contrast = safeThis->prefs_.textContrast;
                if (StudioTheme::parsePluglookJson(j, parsed, contrast)) {
                    safeThis->pushUndoSnapshot();
                    safeThis->prefs_.themeColors = parsed;
                    safeThis->prefs_.textContrast = contrast;
                    safeThis->contrastSlider_.setValue(std::round(contrast * 100.0f), juce::dontSendNotification);
                    safeThis->refreshSwatchColors();
                    safeThis->applyLive();
                }
            });
    }

    void exportPluglookFile()
    {
        lookChooser_ = std::make_unique<juce::FileChooser>(
            "Export .pluglook Theme", StudioPreferences::libraryRootDir(), "*.pluglook");
        juce::Component::SafePointer<AppearanceTabPanel> safeThis(this);
        lookChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                auto dest = fc.getResult();
                if (dest == juce::File{}) return;
                if (!dest.hasFileExtension(".pluglook"))
                    dest = dest.withFileExtension(".pluglook");
                StudioTheme::instance().apply(safeThis->prefs_.themeColors, safeThis->prefs_.textContrast);
                const auto j = StudioTheme::instance().toPluglookJson(dest.getFileNameWithoutExtension().toStdString());
                dest.replaceWithText(j.dump(2));
            });
    }

    class ColorChangeListener final : public juce::ChangeListener {
    public:
        std::function<void(juce::Colour)> onChanged;
        void changeListenerCallback(juce::ChangeBroadcaster* src) override
        {
            if (auto* cs = dynamic_cast<juce::ColourSelector*>(src); cs && onChanged)
                onChanged(cs->getCurrentColour());
        }
    };

    void toggleEyedropper()
    {
        eyedropperActive_ = !eyedropperActive_;
        eyedropperBtn_.setButtonText(eyedropperActive_ ? "Esc Cancel" : "Eyedropper");
        setMouseCursor(eyedropperActive_ ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }

    void commitHexEdit()
    {
        auto txt = hexEdit_.getText().trim().trimCharactersAtStart("#");
        if (txt.length() == 6) txt = "ff" + txt;
        if (txt.length() == 8) {
            pushUndoSnapshot();
            prefs_.themeColors[selectedToken_] = static_cast<uint32_t>(txt.getHexValue32());
            refreshSwatchColors();
            applyLive();
        }
    }

    void openColorPickerPopover()
    {
        pushUndoSnapshot();
        auto selector = std::make_unique<juce::ColourSelector>(
            juce::ColourSelector::showColourAtTop | juce::ColourSelector::showSliders | juce::ColourSelector::showColourspace);
        selector->setSize(280, 260);
        selector->setCurrentColour(juce::Colour(prefs_.themeColors[selectedToken_]), juce::dontSendNotification);
        juce::Component::SafePointer<AppearanceTabPanel> safeThis(this);
        colorListener_.onChanged = [safeThis](juce::Colour col) {
            if (!safeThis) return;
            safeThis->prefs_.themeColors[safeThis->selectedToken_] = col.getARGB();
            safeThis->hexEdit_.setText(col.toDisplayString(false), juce::dontSendNotification);
            safeThis->refreshSwatchColors();
            safeThis->applyLive();
        };
        if (activeColorSelector_)
            activeColorSelector_->removeChangeListener(&colorListener_);
        activeColorSelector_ = selector.get();
        selector->addChangeListener(&colorListener_);
        juce::CallOutBox::launchAsynchronously(std::move(selector), tokenButtons_[selectedToken_].getScreenBounds(), nullptr);
    }

public:
    ~AppearanceTabPanel() override
    {
        if (activeColorSelector_)
            activeColorSelector_->removeChangeListener(&colorListener_);
        colorListener_.onChanged = nullptr;
    }

private:
    void refreshSwatchColors()
    {
        for (size_t i = 0; i < tokenButtons_.size(); ++i) {
            const auto c = juce::Colour(prefs_.themeColors[i]);
            tokenButtons_[i].setColour(juce::TextButton::buttonColourId, c);
            tokenButtons_[i].setColour(juce::TextButton::textColourOffId,
                                       c.getPerceivedBrightness() > 0.55f ? juce::Colours::black : juce::Colours::white);
            tokenButtons_[i].setToggleState(i == selectedToken_, juce::dontSendNotification);
        }
        for (size_t i = 0; i < customSwatchBtns_.size(); ++i)
            customSwatchBtns_[i].setColour(juce::TextButton::buttonColourId, juce::Colour(prefs_.customSwatches[i]));
    }

    void applyLive()
    {
        StudioTheme::instance().apply(prefs_.themeColors, prefs_.textContrast);
        if (onLiveChanged_) onLiveChanged_();
    }

    StudioPreferences& prefs_;
    std::function<void()> onLiveChanged_;
    size_t selectedToken_ = 1; // Main / Accent
    bool eyedropperActive_ = false;
    ColorChangeListener colorListener_;
    std::vector<ThemeSnapshot> undoStack_;
    std::vector<ThemeSnapshot> redoStack_;
    std::unique_ptr<juce::FileChooser> lookChooser_;

    juce::Label skinLbl_, contrastLbl_, hexLbl_, swatchesLbl_;
    juce::ComboBox skinCombo_;
    juce::TextButton importLookBtn_{"Import .pluglook"};
    juce::TextButton exportLookBtn_{"Export .pluglook"};
    juce::TextButton undoThemeBtn_{"Undo"};
    juce::TextButton redoThemeBtn_{"Redo"};
    juce::Slider contrastSlider_;
    juce::TextButton eyedropperBtn_{"Eyedropper"};
    juce::TextButton randomiseBtn_{"Randomise"};
    juce::TextButton resetBtn_{"Reset"};
    juce::TextEditor hexEdit_;
    juce::TextButton pickerBtn_{"HSV Colour Picker..."};
    juce::Component::SafePointer<juce::ColourSelector> activeColorSelector_;
    std::array<juce::TextButton, StudioPreferences::kThemeTokenCount> tokenButtons_;
    std::array<juce::TextButton, StudioPreferences::kCustomSwatchCount> customSwatchBtns_;
};

// ============================================================================
// Tab 5: Shortcuts Remapper + Mouse Pan/Wheel Preferences
// ============================================================================
class SettingsDialogComponent::ShortcutsTabPanel final : public juce::Component {
public:
    ShortcutsTabPanel(StudioPreferences& prefs, ShortcutManager& mgr, std::function<void()> onChanged)
        : prefs_(prefs)
        , mgr_(mgr)
        , onChanged_(std::move(onChanged))
    {
        setWantsKeyboardFocus(true);

        bannerLbl_.setFont(11.5f);
        bannerLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        bannerLbl_.setText("Plain keys are ignored while a text field has focus. Click Learn then press any key combo.",
                           juce::dontSendNotification);
        addAndMakeVisible(bannerLbl_);

        panLbl_.setText("Pan the canvas:", juce::dontSendNotification);
        addAndMakeVisible(panLbl_);
        panToggleBtn_.onClick = [this]() {
            prefs_.panWithAltDrag = !prefs_.panWithAltDrag;
            refreshMouseLabels();
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(panToggleBtn_);

        wheelLbl_.setText("Mouse wheel:", juce::dontSendNotification);
        addAndMakeVisible(wheelLbl_);
        wheelToggleBtn_.onClick = [this]() {
            prefs_.mouseWheelZooms = !prefs_.mouseWheelZooms;
            refreshMouseLabels();
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(wheelToggleBtn_);

        resetAllBtn_.onClick = [this]() {
            learningCmdId_.clear();
            mgr_.resetAllToDefaults();
            prefs_.customShortcuts.clear();
            bannerLbl_.setText("Restored all default command bindings (Mouse preferences preserved).", juce::dontSendNotification);
            refreshRows();
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(resetAllBtn_);

        viewport_.setScrollBarsShown(true, false);
        viewport_.setViewedComponent(&listContent_, false);
        addAndMakeVisible(viewport_);

        buildCommandRows();
        refreshMouseLabels();
        refreshRows();
    }

    bool handleLearnKeyPress(const juce::KeyPress& kp)
    {
        if (learningCmdId_.empty()) return false;
        if (kp == juce::KeyPress::escapeKey) {
            learningCmdId_.clear();
            bannerLbl_.setText("Learn cancelled — previous binding preserved.", juce::dontSendNotification);
            refreshRows();
            return true;
        }
        const auto res = mgr_.assignBinding(learningCmdId_, kp);
        const std::string targetId = learningCmdId_;
        learningCmdId_.clear();
        if (res.changed) {
            prefs_.customShortcuts = mgr_.exportOverrides();
            if (!res.movedFromCommandId.empty()) {
                bannerLbl_.setText("Moved '" + juce::String(res.bindingText) + "' from '"
                                       + juce::String(res.movedFromLabel) + "' to '" + juce::String(targetId) + "'.",
                                   juce::dontSendNotification);
            } else {
                bannerLbl_.setText("Assigned '" + juce::String(res.bindingText) + "' to '" + juce::String(targetId) + "'.",
                                   juce::dontSendNotification);
            }
            if (onChanged_) onChanged_();
        }
        refreshRows();
        return true;
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto top = b.removeFromTop(26);
        resetAllBtn_.setBounds(top.removeFromRight(92));
        top.removeFromRight(8);
        bannerLbl_.setBounds(top);
        b.removeFromTop(6);

        auto mRow = b.removeFromTop(26);
        panLbl_.setBounds(mRow.removeFromLeft(102));
        panToggleBtn_.setBounds(mRow.removeFromLeft(178));
        mRow.removeFromLeft(14);
        wheelLbl_.setBounds(mRow.removeFromLeft(88));
        wheelToggleBtn_.setBounds(mRow);
        b.removeFromTop(8);

        viewport_.setBounds(b);
        layoutRows(std::max(380, b.getWidth() - 18));
    }

private:
    struct CmdRow {
        std::string cmdId;
        std::unique_ptr<juce::Label> nameLbl;
        std::unique_ptr<juce::Label> keyLbl;
        std::unique_ptr<juce::TextButton> learnBtn;
        std::unique_ptr<juce::TextButton> clearBtn;
    };

    void buildCommandRows()
    {
        rows_.clear();
        for (const auto& spec : mgr_.commands()) {
            CmdRow r;
            r.cmdId = spec.id;
            r.nameLbl = std::make_unique<juce::Label>("", spec.category + "  —  " + spec.label);
            r.nameLbl->setFont(12.0f);
            listContent_.addAndMakeVisible(*r.nameLbl);

            r.keyLbl = std::make_unique<juce::Label>();
            r.keyLbl->setJustificationType(juce::Justification::centred);
            r.keyLbl->setFont(juce::FontOptions(11.5f, juce::Font::bold));
            listContent_.addAndMakeVisible(*r.keyLbl);

            r.learnBtn = std::make_unique<juce::TextButton>("Learn");
            r.learnBtn->onClick = [this, id = spec.id]() {
                learningCmdId_ = (learningCmdId_ == id) ? std::string{} : id;
                if (!learningCmdId_.empty()) {
                    bannerLbl_.setText("Press new shortcut combination for '" + juce::String(id) + "' (Esc to cancel)...",
                                       juce::dontSendNotification);
                    grabKeyboardFocus();
                }
                refreshRows();
            };
            listContent_.addAndMakeVisible(*r.learnBtn);

            r.clearBtn = std::make_unique<juce::TextButton>("x");
            r.clearBtn->onClick = [this, id = spec.id]() {
                learningCmdId_.clear();
                mgr_.clearBinding(id);
                prefs_.customShortcuts = mgr_.exportOverrides();
                refreshRows();
                if (onChanged_) onChanged_();
            };
            listContent_.addAndMakeVisible(*r.clearBtn);
            rows_.push_back(std::move(r));
        }
    }

    void refreshMouseLabels()
    {
        panToggleBtn_.setButtonText(prefs_.panWithAltDrag ? "Alt + left-drag (or Space)" : "Middle-drag (or Space + left)");
        wheelToggleBtn_.setButtonText(prefs_.mouseWheelZooms ? "Zoom (Ctrl scrolls)" : "Scroll (Ctrl zooms)");
    }

    void refreshRows()
    {
        for (auto& r : rows_) {
            const bool learning = (r.cmdId == learningCmdId_);
            const auto bind = mgr_.bindingFor(r.cmdId);
            r.keyLbl->setText(learning ? "[ Press key... ]" : (bind.empty() ? "(Unassigned)" : bind), juce::dontSendNotification);
            r.keyLbl->setColour(juce::Label::textColourId,
                                learning ? juce::Colour(theme::kAccentAmber)
                                         : (bind.empty() ? theme::live(ThemeToken::SecondaryText) : theme::live(ThemeToken::MainAccent)));
            r.learnBtn->setButtonText(learning ? "Cancel" : "Learn");
            r.learnBtn->setToggleState(learning, juce::dontSendNotification);
        }
    }

    void layoutRows(int w)
    {
        int y = 4;
        for (auto& r : rows_) {
            r.nameLbl->setBounds(4, y, std::max(140, w - 252), 24);
            r.keyLbl->setBounds(w - 244, y, 146, 24);
            r.learnBtn->setBounds(w - 94, y, 60, 24);
            r.clearBtn->setBounds(w - 30, y, 26, 24);
            y += 28;
        }
        listContent_.setSize(w, y + 6);
    }

    StudioPreferences& prefs_;
    ShortcutManager& mgr_;
    std::function<void()> onChanged_;
    std::string learningCmdId_;

    juce::Label bannerLbl_, panLbl_, wheelLbl_;
    juce::TextButton panToggleBtn_, wheelToggleBtn_;
    juce::TextButton resetAllBtn_{"Reset all"};
    juce::Viewport viewport_;
    juce::Component listContent_;
    std::vector<CmdRow> rows_;
};

// ============================================================================
// SettingsDialogComponent Tab Switching & Key Routing
// ============================================================================
void SettingsDialogComponent::selectTab(Tab t)
{
    activeTab_ = t;
    auto styleTab = [t](juce::TextButton& b, Tab me) {
        const bool on = (t == me);
        b.setToggleState(on, juce::dontSendNotification);
        b.setColour(juce::TextButton::buttonColourId,
                    on ? theme::live(ThemeToken::MainAccent).withAlpha(0.18f).overlaidWith(theme::live(ThemeToken::Surfaces))
                       : theme::live(ThemeToken::Chrome));
        b.setColour(juce::TextButton::textColourOffId,
                    on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleTab(tabGeneralBtn_, Tab::General);
    styleTab(tabGraphBtn_, Tab::Graph);
    styleTab(tabAudioBtn_, Tab::AudioMidi);
    styleTab(tabLibBtn_, Tab::Library);
    styleTab(tabAppearBtn_, Tab::Appearance);
    styleTab(tabShortcutsBtn_, Tab::Shortcuts);
    styleTab(tabVst3Btn_, Tab::Vst3Plugins);
    styleTab(tabAiAssistBtn_, Tab::AiAssist);

    const bool g = (t == Tab::General);
    skipWelcomeToggle_.setVisible(g); openPerformToggle_.setVisible(g);
    middleC4Toggle_.setVisible(g); splitPanelToggle_.setVisible(g);
    minimapToggle_.setVisible(g); statsToggle_.setVisible(g);
    showTooltipsToggle_.setVisible(g); cableTooltipsToggle_.setVisible(g);
    startWithLbl_.setVisible(g); startWithCombo_.setVisible(g);
    uiScaleLbl_.setVisible(g); uiScaleCombo_.setVisible(g);
    fontScaleLbl_.setVisible(g); fontScaleCombo_.setVisible(g);
    highContrastToggle_.setVisible(g);
    reducedMotionToggle_.setVisible(g);
    screenReaderToggle_.setVisible(g);
    optInUpdatesToggle_.setVisible(g);
    updateFeedLbl_.setVisible(g);
    updateFeedEdit_.setVisible(g);
    optInCrashDumpsToggle_.setVisible(g);
    checkUpdatesBtn_.setVisible(g);
    revealCrashReportsBtn_.setVisible(g);
    revealLogsBtn_.setVisible(g);

    const bool gr = (t == Tab::Graph);
    snapToggle_.setVisible(gr); snapCablesToggle_.setVisible(gr);
    gridLinesToggle_.setVisible(gr); cablesOnTopToggle_.setVisible(gr);
    highlightCablesToggle_.setVisible(gr); showCpuToggle_.setVisible(gr);
    showLatencyToggle_.setVisible(gr); gridStepLbl_.setVisible(gr);
    gridStepCombo_.setVisible(gr); tensionLbl_.setVisible(gr);
    tensionSlider_.setVisible(gr); fadedLbl_.setVisible(gr); fadedSlider_.setVisible(gr);

    const bool au = (t == Tab::AudioMidi);
    if (au) ensureAudioSelectorCreated();
    audioHeaderLbl_.setVisible(au);
    audioTestBtn_.setVisible(au);
    gamepadStatusLbl_.setVisible(au);
    audioViewport_.setVisible(au);

    const bool li = (t == Tab::Library);
    for (size_t i = 0; i < kLibFolderCount; ++i) {
        libFolderNames_[i].setVisible(li);
        libFolderPaths_[i].setVisible(li);
        libFolderPickBtns_[i].setVisible(li);
        libFolderResetBtns_[i].setVisible(li);
    }
    rescanFoldersBtn_.setVisible(li);
    keepVersionsToggle_.setVisible(li); readableJsonToggle_.setVisible(li);
    sdkLbl_.setVisible(li); sdkEdit_.setVisible(li);
    depsLbl_.setVisible(li); depsEdit_.setVisible(li);

    const bool ap = (t == Tab::Appearance);
    if (ap && !appearancePanel_) {
        appearancePanel_ = std::make_unique<AppearanceTabPanel>(prefs_, [this]() {
            if (onPreferencesApplied) onPreferencesApplied();
            repaint();
        });
        addChildComponent(*appearancePanel_);
    }
    if (appearancePanel_) appearancePanel_->setVisible(ap);

    const bool sc = (t == Tab::Shortcuts);
    if (sc && !shortcutsPanel_) {
        shortcutsPanel_ = std::make_unique<ShortcutsTabPanel>(prefs_, *shortcuts_, [this]() {
            if (onPreferencesApplied) onPreferencesApplied();
        });
        addChildComponent(*shortcutsPanel_);
    }
    if (shortcutsPanel_) shortcutsPanel_->setVisible(sc);

    const bool v3 = (t == Tab::Vst3Plugins);
    if (v3 && !vst3Panel_) {
        vst3Panel_ = std::make_unique<SettingsVst3Tab>(prefs_, processor_);
        addChildComponent(*vst3Panel_);
    }
    if (vst3Panel_) vst3Panel_->setVisible(v3);

    const bool ai = (t == Tab::AiAssist);
    if (ai && !aiAssistPanel_) {
        aiAssistPanel_ = std::make_unique<SettingsAiAssistTab>(prefs_, processor_);
        addChildComponent(*aiAssistPanel_);
    }
    if (aiAssistPanel_) aiAssistPanel_->setVisible(ai);

    resized();
}

bool SettingsDialogComponent::keyPressed(const juce::KeyPress& key)
{
    if (activeTab_ == Tab::Shortcuts && shortcutsPanel_) {
        if (auto* sp = dynamic_cast<ShortcutsTabPanel*>(shortcutsPanel_.get()); sp && sp->handleLearnKeyPress(key))
            return true;
    }
    if (activeTab_ == Tab::Appearance && appearancePanel_ && key == juce::KeyPress::escapeKey) {
        if (auto* ap = dynamic_cast<AppearanceTabPanel*>(appearancePanel_.get()); ap && ap->cancelEyedropperIfActive())
            return true;
    }
    if (key == juce::KeyPress::escapeKey && onClose) {
        onClose();
        return true;
    }
    return false;
}

} // namespace plugit::editor
