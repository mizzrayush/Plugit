#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/ModuleAuthoringDialog.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {
namespace {

bool icontainsMod(std::string_view hay, std::string_view needle)
{
    if (needle.empty())
        return true;
    auto lc = [](unsigned char c) { return static_cast<unsigned char>(std::tolower(c)); };
    return std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                       [&](char a, char b) {
                           return lc(static_cast<unsigned char>(a)) == lc(static_cast<unsigned char>(b));
                       }) != hay.end();
}

class ModulesDrawerAccessibilityHandler final : public juce::AccessibilityHandler {
public:
    explicit ModulesDrawerAccessibilityHandler(ModulesDrawerComponent& owner)
        : juce::AccessibilityHandler(
              owner,
              juce::AccessibilityRole::list,
              juce::AccessibilityActions().addAction(
                  juce::AccessibilityActionType::showMenu,
                  [&owner]() { owner.setAllFolded(false); }))
        , owner_(owner)
    {}

    juce::String getTitle() const override
    {
        return "Modules Browser Drawer";
    }

    juce::String getDescription() const override
    {
        return "Collections: " + juce::String(owner_.sectionCount())
             + ", Visible rows: " + juce::String(owner_.displayRows().size())
             + ", Selected: " + juce::String(owner_.selectedCardId());
    }

private:
    ModulesDrawerComponent& owner_;
};

} // namespace

class ModulesDrawerComponent::CardsCanvas final : public juce::Component {
public:
    explicit CardsCanvas(ModulesDrawerComponent& owner) : owner_(owner)
    {
        setInterceptsMouseClicks(true, true);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Background).darker(0.08f));
        const auto& rows = owner_.displayRows_;
        const bool hasFocus = owner_.hasKeyboardFocus(true);
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            if (!g.getClipBounds().intersects(row.bounds))
                continue;
            const bool isHovered = (static_cast<int>(i) == owner_.hoveredRowIdx_);
            const bool isFocused = (hasFocus && static_cast<int>(i) == owner_.focusedRowIdx_);
            if (row.kind == DisplayRowKind::CollectionHeader) {
                owner_.drawCollectionHeaderRow(g, row, isHovered, isFocused);
            } else if (row.kind == DisplayRowKind::InlineSearch) {
                g.setColour(theme::live(ThemeToken::Surfaces));
                g.fillRoundedRectangle(row.bounds.reduced(4, 2).toFloat(), 5.0f);
                g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.55f));
                g.drawRoundedRectangle(row.bounds.reduced(4, 2).toFloat(), 5.0f, 1.0f);
            } else {
                const auto& sec = owner_.sections_[row.sectionIndex];
                if (row.cardIndex < sec.visibleCards.size()) {
                    const bool isSel = (sec.visibleCards[row.cardIndex].id == owner_.selectedCardId_);
                    owner_.drawModuleCardRow(g, row, isHovered, isSel, isFocused);
                }
            }
        }
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        int nextH = -1;
        const auto p = e.position.toInt();
        for (size_t i = 0; i < owner_.displayRows_.size(); ++i) {
            if (owner_.displayRows_[i].bounds.contains(p)) {
                nextH = static_cast<int>(i);
                break;
            }
        }
        if (nextH != owner_.hoveredRowIdx_) {
            owner_.hoveredRowIdx_ = nextH;
            repaint();
        }
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (owner_.hoveredRowIdx_ != -1) {
            owner_.hoveredRowIdx_ = -1;
            repaint();
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        owner_.dragStartedForPress_ = false;
        const auto p = e.position.toInt();
        for (size_t i = 0; i < owner_.displayRows_.size(); ++i) {
            if (owner_.displayRows_[i].bounds.contains(p)) {
                owner_.focusedRowIdx_ = static_cast<int>(i);
                owner_.handleRowMouseDown(owner_.displayRows_[i], e);
                return;
            }
        }
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        const auto p = e.position.toInt();
        for (const auto& row : owner_.displayRows_) {
            if (row.bounds.contains(p)) {
                owner_.handleRowMouseDoubleClick(row);
                return;
            }
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (owner_.dragStartedForPress_ || e.getDistanceFromDragStart() < 6)
            return;
        const auto p = e.getMouseDownPosition();
        for (const auto& row : owner_.displayRows_) {
            if (row.bounds.contains(p)) {
                owner_.handleRowMouseDrag(row, e);
                return;
            }
        }
    }

private:
    ModulesDrawerComponent& owner_;
};

ModulesDrawerComponent::ModulesDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    setWantsKeyboardFocus(true);

    titleLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(titleLbl_);

    foldAllBtn_.setTooltip("Fold / Unfold all module collections");
    foldAllBtn_.onClick = [this]() { setAllFolded(!allFoldedState_); };
    addAndMakeVisible(foldAllBtn_);

    favFilterBtn_.setTooltip("Filter starred favorites");
    favFilterBtn_.setClickingTogglesState(true);
    favFilterBtn_.onClick = [this]() { setFavoritesOnly(favFilterBtn_.getToggleState()); };
    addAndMakeVisible(favFilterBtn_);

    installPackBtn_.setTooltip("Install .plugmod / .plugmodpack or sync 8 Factory Packs");
    installPackBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "Install .plugmod / .plugmodpack Archive...");
        m.addItem(2, "Install / Sync 8 Factory Packs (64 Modules + Covers)");
        m.addItem(4, "Author New Module (.plugmod Wizard)...");
        if (onOpenPackager)
            m.addItem(3, "Open Module Packager Dialog...");
        juce::Component::SafePointer<ModulesDrawerComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&installPackBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 4) {
                safeThis->openAuthoringDialog();
                return;
            }
            if (r == 2) {
                (void)safeThis->installFactoryLibrary(true);
                return;
            }
            if (r == 3 && safeThis->onOpenPackager) {
                safeThis->onOpenPackager();
                return;
            }
            safeThis->fileChooser_ = std::make_unique<juce::FileChooser>(
                "Install Module, Pack, or Subgraph",
                safeThis->prefs_.resolvedModulesDir(),
                "*.plugmodpack;*.plugmod;*.plugsubgraph");
            safeThis->fileChooser_->launchAsync(
                juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [safeThis](const juce::FileChooser& fc) {
                    if (!safeThis) return;
                    const auto f = fc.getResult();
                    if (safeThis->installArchiveFile(f)) {
                        safeThis->refreshCatalog(false);
                        if (auto* handler = safeThis->getAccessibilityHandler())
                            handler->notifyAccessibilityEvent(juce::AccessibilityEvent::structureChanged);
                    }
                });
        });
    };
    StudioAccessibility::configureButton(installPackBtn_, "Install Module Pack", "Install .plugmod/.plugmodpack or sync factory library");
    addAndMakeVisible(installPackBtn_);

    packagerBtn_.setTooltip("Open Module Packager & Factory Library Tools");
    packagerBtn_.onClick = [this]() { if (onOpenPackager) onOpenPackager(); };
    addAndMakeVisible(packagerBtn_);

    auto initTab = [this](juce::TextButton& btn, FilterKind kind) {
        btn.onClick = [this, kind]() { setFilterKind(kind); };
        addAndMakeVisible(btn);
    };
    initTab(tabAllBtn_, FilterKind::All);
    initTab(tabModulesBtn_, FilterKind::Modules);
    initTab(tabRacksBtn_, FilterKind::Racks);
    initTab(tabSubgraphsBtn_, FilterKind::Subgraphs);

    overflowTabsBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "All", true, filterKind_ == FilterKind::All);
        m.addItem(2, "Modules", true, filterKind_ == FilterKind::Modules);
        m.addItem(3, "Racks", true, filterKind_ == FilterKind::Racks);
        m.addItem(4, "Subgraphs", true, filterKind_ == FilterKind::Subgraphs);
        juce::Component::SafePointer<ModulesDrawerComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&overflowTabsBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            safeThis->setFilterKind(static_cast<FilterKind>(r - 1));
        });
    };
    addChildComponent(overflowTabsBtn_);

    searchBox_.setTextToShowWhenEmpty("Search 64 modules, tags, 'rack'...", theme::live(ThemeToken::SecondaryText));
    searchBox_.onTextChange = [this]() { setGlobalSearch(searchBox_.getText()); };
    addAndMakeVisible(searchBox_);

    clearSearchBtn_.setTooltip("Clear global search");
    clearSearchBtn_.onClick = [this]() {
        searchBox_.clear();
        setGlobalSearch({});
    };
    addAndMakeVisible(clearSearchBtn_);

    tagCombo_.addItemList(
        {"All Tags", "Synth", "Filter", "Reverb", "Delay", "Saturation", "Dynamics", "Sequencer", "CV", "Rack"}, 1);
    tagCombo_.setSelectedId(1, juce::dontSendNotification);
    tagCombo_.onChange = [this]() {
        const int id = tagCombo_.getSelectedId();
        setTagFilter(id <= 1 ? "All" : tagCombo_.getText().toStdString());
    };
    addAndMakeVisible(tagCombo_);

    cardsCanvas_ = std::make_unique<CardsCanvas>(*this);
    viewport_ = std::make_unique<juce::Viewport>();
    viewport_->setViewedComponent(cardsCanvas_.get(), false);
    viewport_->setScrollBarsShown(true, false);
    addAndMakeVisible(*viewport_);

    inlineSearchEditor_ = std::make_unique<juce::TextEditor>();
    inlineSearchEditor_->setTextToShowWhenEmpty("Filter collection (e.g. rack)...", theme::live(ThemeToken::SecondaryText));
    inlineSearchEditor_->onTextChange = [this]() {
        if (activeInlineSectionIdx_ >= 0 && static_cast<size_t>(activeInlineSectionIdx_) < sections_.size()) {
            sections_[static_cast<size_t>(activeInlineSectionIdx_)].inlineSearchQuery =
                inlineSearchEditor_->getText().toStdString();
            rebuildVisibleDisplayRows();
        }
    };
    inlineSearchEditor_->onEscapeKey = [this]() {
        if (activeInlineSectionIdx_ >= 0)
            setInlineSearchOpen(static_cast<size_t>(activeInlineSectionIdx_), false);
    };
    cardsCanvas_->addChildComponent(*inlineSearchEditor_);

    inlineClearBtn_ = std::make_unique<juce::TextButton>("x");
    inlineClearBtn_->setTooltip("Clear / close collection search");
    inlineClearBtn_->onClick = [this]() {
        if (activeInlineSectionIdx_ >= 0) {
            if (inlineSearchEditor_->getText().isNotEmpty()) {
                inlineSearchEditor_->clear();
                setInlineSearchQuery(static_cast<size_t>(activeInlineSectionIdx_), {});
            } else {
                setInlineSearchOpen(static_cast<size_t>(activeInlineSectionIdx_), false);
            }
        }
    };
    cardsCanvas_->addChildComponent(*inlineClearBtn_);

    // Morph & .plugmprst footer controls
    morphToggleBtn_.onClick = [this]() {
        morphExpanded_ = !morphExpanded_;
        resized();
        repaint();
    };
    addAndMakeVisible(morphToggleBtn_);
    addAndMakeVisible(morphTargetLbl_);

    presetACombo_.onChange = [this]() {
        if (quadMorphEnabled_) applyMorphQuadXY(quadMorphX_, quadMorphY_);
        else applyMorphBlend(static_cast<float>(morphSlider_.getValue()));
    };
    presetBCombo_.onChange = [this]() {
        if (quadMorphEnabled_) applyMorphQuadXY(quadMorphX_, quadMorphY_);
        else applyMorphBlend(static_cast<float>(morphSlider_.getValue()));
    };
    presetCCombo_.onChange = [this]() { if (quadMorphEnabled_) applyMorphQuadXY(quadMorphX_, quadMorphY_); };
    presetDCombo_.onChange = [this]() { if (quadMorphEnabled_) applyMorphQuadXY(quadMorphX_, quadMorphY_); };
    StudioAccessibility::configureCombo(presetACombo_, "Morph Preset A");
    StudioAccessibility::configureCombo(presetBCombo_, "Morph Preset B");
    StudioAccessibility::configureCombo(presetCCombo_, "Morph Corner C");
    StudioAccessibility::configureCombo(presetDCombo_, "Morph Corner D");
    addAndMakeVisible(presetACombo_);
    addAndMakeVisible(presetBCombo_);
    addChildComponent(presetCCombo_);
    addChildComponent(presetDCombo_);

    quadToggleBtn_.setClickingTogglesState(true);
    quadToggleBtn_.setTooltip("Toggle 4-Corner Bilinear A/B/C/D State Morph Pad");
    quadToggleBtn_.onClick = [this]() { setQuadMorphEnabled(quadToggleBtn_.getToggleState()); };
    StudioAccessibility::configureButton(quadToggleBtn_, "Quad A/B/C/D Morph Mode", "Switch between linear A/B morph slider and 4-corner XY pad");
    addAndMakeVisible(quadToggleBtn_);

    arpToggleBtn_.setClickingTogglesState(true);
    arpToggleBtn_.setTooltip("Switch audition between C3 sustained note and C-E-G-B arpeggio");
    arpToggleBtn_.onClick = [this]() { setArpAuditionMode(arpToggleBtn_.getToggleState()); };
    StudioAccessibility::configureButton(arpToggleBtn_, "Arpeggio Audition Toggle", "Use C-E-G-B step arpeggio when auditioning");
    addAndMakeVisible(arpToggleBtn_);

    morphSlider_.setRange(0.0, 1.0, 0.01);
    morphSlider_.setValue(0.5, juce::dontSendNotification);
    morphSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    morphSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    morphSlider_.onValueChange = [this]() {
        const float t = static_cast<float>(morphSlider_.getValue());
        morphValLbl_.setText(juce::String(static_cast<int>(std::round(t * 100.0f))) + "%", juce::dontSendNotification);
        applyMorphBlend(t);
    };
    addAndMakeVisible(morphSlider_);

    morphValLbl_.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    morphValLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    morphValLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(morphValLbl_);

    applyABtn_.onClick = [this]() { morphSlider_.setValue(0.0, juce::sendNotificationSync); };
    applyBBtn_.onClick = [this]() { morphSlider_.setValue(1.0, juce::sendNotificationSync); };
    saveMprstBtn_.setButtonText("Save");
    saveMprstBtn_.setTooltip("Save current node/module snapshot as .plugmprst");
    saveMprstBtn_.onClick = [this]() { saveSelectedNodePresetInteractive(); };
    rndPresetBtn_.setTooltip("Randomize active module preset parameters");
    rndPresetBtn_.onClick = [this]() { (void)randomizeActivePreset(0); };
    breedPresetBtn_.setTooltip("Breed Preset A and B with controlled mutation");
    breedPresetBtn_.onClick = [this]() { (void)breedActivePresets(0); };
    auditionBtn_.onClick = [this]() { auditionTestNoteC3(); };
    addAndMakeVisible(applyABtn_);
    addAndMakeVisible(applyBBtn_);
    addAndMakeVisible(saveMprstBtn_);
    addAndMakeVisible(rndPresetBtn_);
    addAndMakeVisible(breedPresetBtn_);
    addAndMakeVisible(auditionBtn_);

    sizeLbl_.setFont(10.5f);
    sizeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(sizeLbl_);

    sizeSlider_.setRange(28.0, 96.0, 1.0);
    sizeSlider_.setValue(static_cast<double>(cardHeightPx_), juce::dontSendNotification);
    sizeSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    sizeSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    sizeSlider_.onValueChange = [this]() {
        setCardThumbnailHeight(static_cast<int>(std::round(sizeSlider_.getValue())));
    };
    addAndMakeVisible(sizeSlider_);

    statusLbl_.setFont(10.0f);
    statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    statusLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(statusLbl_);

    StudioAccessibility::configureControlMetadata(searchBox_, "Search Modules & Packs", "Filter 64 modules, tags, rack, or user packs", true);
    StudioAccessibility::configureButton(clearSearchBtn_, "Clear Module Search", "Clear search query");
    StudioAccessibility::configureCombo(tagCombo_, "Module Tag Filter");
    StudioAccessibility::configureButton(foldAllBtn_, "Fold or Unfold Collections", "Collapse or expand all module pack sections");
    StudioAccessibility::configureButton(favFilterBtn_, "Filter Starred Modules", "Show only favorited modules");
    StudioAccessibility::configureButton(packagerBtn_, "Open Module Packager", "Create or inspect .plugmod/.plugmodpack bundles");
    StudioAccessibility::configureButton(tabAllBtn_, "All Items Tab", "Show Modules, Racks, and Subgraphs");
    StudioAccessibility::configureButton(tabModulesBtn_, "Modules Tab", "Show standard Modules");
    StudioAccessibility::configureButton(tabRacksBtn_, "Racks Tab", "Show Rack-ready Eurorack modules");
    StudioAccessibility::configureButton(tabSubgraphsBtn_, "Subgraphs Tab", "Show reusable .plugsubgraph macros");
    StudioAccessibility::configureControlMetadata(*viewport_, "Modules Catalog Viewport", "Scrollable module collections list", true);
    StudioAccessibility::configureButton(morphToggleBtn_, "Toggle Morph Footer", "Expand or collapse .plugmprst state morph controls");
    StudioAccessibility::configureSlider(morphSlider_, "Module Preset Morph Blend", "%");
    StudioAccessibility::configureButton(applyABtn_, "Snap Morph to A", "Load Preset A state cleanly");
    StudioAccessibility::configureButton(applyBBtn_, "Snap Morph to B", "Load Preset B state cleanly");
    StudioAccessibility::configureButton(saveMprstBtn_, "Save .plugmprst Preset", "Capture current module subgraph snapshot");
    StudioAccessibility::configureButton(auditionBtn_, "Audition Selected Module", "Trigger test C3 note or arpeggio preview");
    StudioAccessibility::configureSlider(sizeSlider_, "Module Card Size", "px");

    setFilterKind(FilterKind::All);
    refreshCatalog(true);
}

ModulesDrawerComponent::~ModulesDrawerComponent()
{
    stopTimer();
    if (auditionActive_ && arpLastMidiNote_ >= 0)
        processor_.pushEditorMidi(0x80, static_cast<uint8_t>(arpLastMidiNote_), 0);
    if (viewport_)
        viewport_->setViewedComponent(nullptr, false);
}

void ModulesDrawerComponent::setFilterKind(FilterKind kind)
{
    filterKind_ = kind;
    auto styleTab = [](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId,
                    active ? theme::live(ThemeToken::MainAccent).withAlpha(0.24f) : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    active ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::InterfaceText));
    };
    styleTab(tabAllBtn_, kind == FilterKind::All);
    styleTab(tabModulesBtn_, kind == FilterKind::Modules);
    styleTab(tabRacksBtn_, kind == FilterKind::Racks);
    styleTab(tabSubgraphsBtn_, kind == FilterKind::Subgraphs);
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::setGlobalSearch(const juce::String& query)
{
    if (searchBox_.getText() != query)
        searchBox_.setText(query, juce::dontSendNotification);
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::setTagFilter(const std::string& tag)
{
    activeTagFilter_ = tag.empty() ? "All" : tag;
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::setFavoritesOnly(bool only)
{
    favoritesOnly_ = only;
    favFilterBtn_.setToggleState(only, juce::dontSendNotification);
    favFilterBtn_.setColour(juce::TextButton::buttonColourId,
                            only ? theme::live(ThemeToken::WireCv).withAlpha(0.26f) : theme::live(ThemeToken::NodeBody));
    favFilterBtn_.setColour(juce::TextButton::textColourOffId,
                            only ? theme::live(ThemeToken::WireCv) : theme::live(ThemeToken::InterfaceText));
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::setAllFolded(bool folded)
{
    allFoldedState_ = folded;
    foldAllBtn_.setButtonText(folded ? "Unfold All" : "Fold All");
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    for (auto& sec : sections_) {
        sec.folded = folded;
        if (folded)
            sec.inlineSearchOpen = false;
        processor_.patchDocument().setModulesCollectionFolded(sec.key, folded);
    }
    activeInlineSectionIdx_ = -1;
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::toggleCollectionFold(size_t sectionIdx)
{
    if (sectionIdx >= sections_.size())
        return;
    auto& sec = sections_[sectionIdx];
    sec.folded = !sec.folded;
    if (sec.folded && activeInlineSectionIdx_ == static_cast<int>(sectionIdx)) {
        sec.inlineSearchOpen = false;
        activeInlineSectionIdx_ = -1;
    }
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().setModulesCollectionFolded(sec.key, sec.folded);
    }
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::setInlineSearchOpen(size_t sectionIdx, bool open)
{
    if (sectionIdx >= sections_.size())
        return;
    for (size_t i = 0; i < sections_.size(); ++i)
        sections_[i].inlineSearchOpen = (i == sectionIdx) ? open : false;

    activeInlineSectionIdx_ = open ? static_cast<int>(sectionIdx) : -1;
    if (open) {
        sections_[sectionIdx].folded = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().setModulesCollectionFolded(sections_[sectionIdx].key, false);
        }
        inlineSearchEditor_->setText(sections_[sectionIdx].inlineSearchQuery, juce::dontSendNotification);
        inlineSearchEditor_->setVisible(true);
        inlineClearBtn_->setVisible(true);
        rebuildVisibleDisplayRows();
        inlineSearchEditor_->grabKeyboardFocus();
    } else {
        sections_[sectionIdx].inlineSearchQuery.clear();
        inlineSearchEditor_->clear();
        inlineSearchEditor_->setVisible(false);
        inlineClearBtn_->setVisible(false);
        rebuildVisibleDisplayRows();
    }
}

void ModulesDrawerComponent::setInlineSearchQuery(size_t sectionIdx, const std::string& query)
{
    if (sectionIdx >= sections_.size())
        return;
    sections_[sectionIdx].inlineSearchQuery = query;
    if (activeInlineSectionIdx_ == static_cast<int>(sectionIdx))
        inlineSearchEditor_->setText(query, juce::dontSendNotification);
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::setCardThumbnailHeight(int heightPx)
{
    cardHeightPx_ = std::clamp(heightPx, 28, 96);
    if (static_cast<int>(std::round(sizeSlider_.getValue())) != cardHeightPx_)
        sizeSlider_.setValue(static_cast<double>(cardHeightPx_), juce::dontSendNotification);
    rebuildVisibleDisplayRows();
}

bool ModulesDrawerComponent::cardMatchesFilters(const ModuleCardEntry& c, const std::string& inlineQuery) const
{
    if (filterKind_ == FilterKind::Modules && c.kind != model::ModuleItemKind::Module)
        return false;
    if (filterKind_ == FilterKind::Racks && (!c.isRackReady && c.kind != model::ModuleItemKind::Rack))
        return false;
    if (filterKind_ == FilterKind::Subgraphs && c.kind != model::ModuleItemKind::Subgraph)
        return false;
    if (favoritesOnly_ && !prefs_.isFavorite(c.id))
        return false;

    std::string combined = c.name + " " + c.category + " " + c.packName + " " + c.description + " " + c.glyphTag;
    if (c.isRackReady)
        combined += " rack";
    for (const auto& t : c.tags)
        combined += " " + t;

    if (activeTagFilter_ != "All" && !icontainsMod(combined, activeTagFilter_))
        return false;
    const auto gq = searchBox_.getText().trim().toStdString();
    if (!gq.empty() && !icontainsMod(combined, gq))
        return false;
    if (!inlineQuery.empty() && !icontainsMod(combined, inlineQuery))
        return false;
    return true;
}

void ModulesDrawerComponent::refreshCatalog(bool syncFoldFromDocument)
{
    rebuildSectionsCatalog();
    if (syncFoldFromDocument) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        bool anyOpen = false;
        for (auto& sec : sections_) {
            sec.folded = doc.isModulesCollectionFolded(sec.key, true);
            if (!sec.folded)
                anyOpen = true;
        }
        allFoldedState_ = !anyOpen;
        foldAllBtn_.setButtonText(allFoldedState_ ? "Unfold All" : "Fold All");
    }
    rebuildVisibleDisplayRows();
}

void ModulesDrawerComponent::focusSearch()
{
    searchBox_.grabKeyboardFocus();
}

void ModulesDrawerComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawLine(static_cast<float>(getWidth()) - 0.5f, 0.0f, static_cast<float>(getWidth()) - 0.5f, static_cast<float>(getHeight()), 1.0f);
}

void ModulesDrawerComponent::resized()
{
    auto area = getLocalBounds().reduced(8, 6);
    auto topHdr = area.removeFromTop(24);
    titleLbl_.setBounds(topHdr.removeFromLeft(66));
    packagerBtn_.setBounds(topHdr.removeFromRight(28));
    topHdr.removeFromRight(3);
    installPackBtn_.setBounds(topHdr.removeFromRight(58));
    topHdr.removeFromRight(3);
    favFilterBtn_.setBounds(topHdr.removeFromRight(42));
    topHdr.removeFromRight(3);
    foldAllBtn_.setBounds(topHdr.removeFromRight(std::min(72, std::max(44, topHdr.getWidth()))));

    area.removeFromTop(4);
    auto tabsRow = area.removeFromTop(22);
    const std::vector<int> tabWidths{42, 66, 54, 72};
    const auto tabsSolved = LayoutMetrics::layoutHorizontalRowWithOverflow(tabsRow, tabWidths, 3, 28);
    juce::TextButton* tabBtns[4]{&tabAllBtn_, &tabModulesBtn_, &tabRacksBtn_, &tabSubgraphsBtn_};
    for (size_t i = 0; i < 4; ++i) {
        const bool vis = !tabsSolved.visibleBounds[i].isEmpty();
        tabBtns[i]->setVisible(vis);
        tabBtns[i]->setBounds(tabsSolved.visibleBounds[i]);
    }
    overflowTabsBtn_.setVisible(!tabsSolved.overflowButtonBounds.isEmpty());
    overflowTabsBtn_.setBounds(tabsSolved.overflowButtonBounds);

    area.removeFromTop(4);
    auto searchRow = area.removeFromTop(24);
    clearSearchBtn_.setBounds(searchRow.removeFromRight(22));
    searchRow.removeFromRight(3);
    searchBox_.setBounds(searchRow);

    area.removeFromTop(4);
    tagCombo_.setBounds(area.removeFromTop(22));
    area.removeFromTop(5);

    auto sizeRow = area.removeFromBottom(20);
    sizeLbl_.setBounds(sizeRow.removeFromLeft(28));
    statusLbl_.setBounds(sizeRow.removeFromRight(std::min(92, std::max(54, sizeRow.getWidth() / 2))));
    sizeSlider_.setBounds(sizeRow);
    area.removeFromBottom(4);

    const int morphH = morphExpanded_ ? (quadMorphEnabled_ ? 196 : 128) : 24;
    if (area.getHeight() > morphH + 64) {
        auto morphArea = area.removeFromBottom(morphH);
        layoutMorphFooter(morphArea);
        area.removeFromBottom(4);
    }

    if (authoringOverlay_)
        authoringOverlay_->setBounds(getLocalBounds());
    viewport_->setBounds(area);
    rebuildVisibleDisplayRows();
}

std::unique_ptr<juce::AccessibilityHandler> ModulesDrawerComponent::createAccessibilityHandler()
{
    return std::make_unique<ModulesDrawerAccessibilityHandler>(*this);
}

} // namespace plugit::editor
