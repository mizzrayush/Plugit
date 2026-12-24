#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/NodeCatalogSearchFilter.h"
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioPreferences.h"
#include <algorithm>
#include <map>
#include <set>

namespace plugit::editor {
namespace {

class NodesDrawerAccessibilityHandler final : public juce::AccessibilityHandler {
public:
    explicit NodesDrawerAccessibilityHandler(NodesDrawerComponent& owner)
        : juce::AccessibilityHandler(owner, juce::AccessibilityRole::list)
        , owner_(owner)
    {}

    juce::String getTitle() const override { return "Nodes Explorer Drawer"; }
    juce::String getDescription() const override
    {
        return "Matching nodes: " + juce::String(owner_.filteredCount());
    }

private:
    NodesDrawerComponent& owner_;
};

} // namespace

bool NodesDrawerComponent::supportsDualMonoStereo(const nodes::NodeMetadata& meta) noexcept
{
    return meta.typeId.rfind("fx.", 0) == 0
        || meta.typeId.rfind("flt.", 0) == 0
        || meta.typeId.rfind("dyn.", 0) == 0
        || meta.typeId.rfind("dist.", 0) == 0
        || meta.typeId.rfind("ana.", 0) == 0
        || meta.typeId.rfind("route.", 0) == 0
        || meta.typeId.rfind("comp.", 0) == 0;
}

void NodesDrawerComponent::cacheSignalSummaries()
{
    signalCache_.clear();
    for (const auto* meta : registry_.allMetadata()) {
        if (!meta) continue;
        NodeSignalSummary sum;
        if (auto temp = registry_.create(meta->typeId)) {
            for (const auto& p : temp->getPorts()) {
                if (p.isOutput) ++sum.outPorts; else ++sum.inPorts;
                switch (p.type) {
                case core::SignalType::Audio:        sum.mask |= (1u << 0); break;
                case core::SignalType::CV:           sum.mask |= (1u << 1); break;
                case core::SignalType::Midi:         sum.mask |= (1u << 2); break;
                case core::SignalType::Data:         sum.mask |= (1u << 3); break;
                case core::SignalType::SceneObject:
                case core::SignalType::SceneMaterial:
                case core::SignalType::SceneSurface: sum.mask |= (1u << 4); break;
                }
            }
        }
        if (meta->category == "Scene" || meta->typeId.rfind("scene.", 0) == 0 || meta->typeId.rfind("world.", 0) == 0)
            sum.mask |= (1u << 4);
        signalCache_[meta->typeId] = sum;
    }
}

bool NodesDrawerComponent::matchesSignalFilter(const nodes::NodeMetadata& meta) const noexcept
{
    if (signalFilter_ == SignalFilter::All)
        return true;
    const auto it = signalCache_.find(meta.typeId);
    if (it == signalCache_.end())
        return false;
    const uint8_t bit = static_cast<uint8_t>(1u << (static_cast<int>(signalFilter_) - 1));
    return (it->second.mask & bit) != 0;
}

NodesDrawerComponent::NodesDrawerComponent(const nodes::NodeRegistry& registry)
    : registry_(registry)
{
    cacheSignalSummaries();

    titleLabel_.setText("NODES EXPLORER", juce::dontSendNotification);
    titleLabel_.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    titleLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLabel_);

    foldAllBtn_.setTooltip("Toggle grouped category accordions / Fold All");
    foldAllBtn_.onClick = [this]() {
        if (!accordionMode_) {
            accordionMode_ = true;
            unfoldedCategories_.clear(); // Folded by default when grouped
            foldAllBtn_.setButtonText("Unfold All");
        } else if (unfoldedCategories_.empty()) {
            for (const auto* meta : filtered_)
                if (meta) unfoldedCategories_.insert(meta->category);
            if (!filteredVst3_.empty()) unfoldedCategories_.insert("VST3");
            foldAllBtn_.setButtonText("Fold All");
        } else {
            accordionMode_ = false;
            unfoldedCategories_.clear();
            foldAllBtn_.setButtonText("Group");
        }
        rebuildDisplayRows();
    };
    addAndMakeVisible(foldAllBtn_);

    searchBox_.setTextToShowWhenEmpty("Search nodes or synonyms...", theme::live(ThemeToken::SecondaryText).withAlpha(0.7f));
    searchBox_.onTextChange = [this]() { refilter(); };
    addAndMakeVisible(searchBox_);

    static constexpr std::array<const char*, 4> kQuickNames = {"All", "Fav", "Rec", "Tmpl"};
    for (size_t i = 0; i < kQuickNames.size(); ++i) {
        auto btn = std::make_unique<juce::TextButton>(kQuickNames[i]);
        const auto qs = static_cast<QuickScope>(i);
        btn->onClick = [this, qs]() { setQuickScope(qs); };
        addAndMakeVisible(*btn);
        quickScopePills_[i] = std::move(btn);
    }

    static constexpr std::array<const char*, 6> kSigNames = {"All", "Audio", "CV", "MIDI", "Data", "Panel"};
    for (size_t i = 0; i < kSigNames.size(); ++i) {
        auto btn = std::make_unique<juce::TextButton>(kSigNames[i]);
        const auto sf = static_cast<SignalFilter>(i);
        btn->onClick = [this, sf]() { setSignalFilter(sf); };
        addAndMakeVisible(*btn);
        signalPills_[i] = std::move(btn);
    }

    std::set<std::string> cats;
    for (const auto* meta : registry_.allMetadata())
        if (meta) cats.insert(meta->category);

    std::vector<std::string> pillList;
    pillList.push_back("All");
    pillList.push_back("VST3");
    for (const auto& c : cats) {
        if (pillList.size() >= 12) break;
        pillList.push_back(c);
    }

    for (const auto& cat : pillList) {
        auto btn = std::make_unique<juce::TextButton>(cat);
        btn->onClick = [this, cat]() { setCategoryFilter(cat); };
        addAndMakeVisible(*btn);
        categoryPills_.push_back(std::move(btn));
    }

    listBox_.setModel(this);
    listBox_.setRowHeight(30);
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Surfaces));
    addAndMakeVisible(listBox_);

    sizeLbl_.setFont(10.5f);
    sizeLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(sizeLbl_);

    sizeSlider_.setRange(24.0, 64.0, 1.0);
    sizeSlider_.setValue(30.0, juce::dontSendNotification);
    sizeSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    sizeSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    sizeSlider_.onValueChange = [this]() {
        listBox_.setRowHeight(static_cast<int>(sizeSlider_.getValue()));
        listBox_.repaint();
    };
    addAndMakeVisible(sizeSlider_);

    setQuickScope(QuickScope::All);
    setSignalFilter(SignalFilter::All);
    setCategoryFilter("All");
}

void NodesDrawerComponent::setQuickScope(QuickScope qs)
{
    quickScope_ = qs;
    for (size_t i = 0; i < quickScopePills_.size(); ++i) {
        const bool on = (static_cast<size_t>(qs) == i);
        quickScopePills_[i]->setToggleState(on, juce::dontSendNotification);
        quickScopePills_[i]->setColour(juce::TextButton::buttonColourId,
                                       on ? theme::live(ThemeToken::MainAccent).withAlpha(0.28f) : theme::live(ThemeToken::Background));
        quickScopePills_[i]->setColour(juce::TextButton::textColourOffId,
                                       on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    }
    refilter();
}

void NodesDrawerComponent::focusSearch()
{
    searchBox_.grabKeyboardFocus();
}

void NodesDrawerComponent::setSignalFilter(SignalFilter sf)
{
    signalFilter_ = sf;
    for (size_t i = 0; i < signalPills_.size(); ++i) {
        const bool on = (static_cast<size_t>(sf) == i);
        signalPills_[i]->setToggleState(on, juce::dontSendNotification);
        signalPills_[i]->setColour(juce::TextButton::buttonColourId,
                                   on ? theme::live(ThemeToken::MainAccent).withAlpha(0.24f) : theme::live(ThemeToken::Background));
        signalPills_[i]->setColour(juce::TextButton::textColourOffId,
                                   on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    }
    refilter();
}

void NodesDrawerComponent::setAccordionMode(bool enabled)
{
    accordionMode_ = enabled;
    if (!accordionMode_)
        foldAllBtn_.setButtonText("Group");
    else
        foldAllBtn_.setButtonText(unfoldedCategories_.empty() ? "Unfold All" : "Fold All");
    rebuildDisplayRows();
}

void NodesDrawerComponent::setAllAccordionsFolded(bool folded)
{
    accordionMode_ = true;
    unfoldedCategories_.clear();
    if (!folded) {
        for (const auto* meta : filtered_)
            if (meta) unfoldedCategories_.insert(meta->category);
        if (!filteredVst3_.empty()) unfoldedCategories_.insert("VST3");
    }
    foldAllBtn_.setButtonText(folded ? "Unfold All" : "Fold All");
    rebuildDisplayRows();
}

void NodesDrawerComponent::setCategoryFilter(const std::string& cat)
{
    activeCategory_ = cat.empty() ? "All" : cat;
    for (auto& b : categoryPills_) {
        const bool on = (b->getButtonText().toStdString() == activeCategory_);
        b->setToggleState(on, juce::dontSendNotification);
        b->setColour(juce::TextButton::buttonColourId, on ? juce::Colour(0xff103d52u) : theme::live(ThemeToken::Background));
        b->setColour(juce::TextButton::textColourOffId, on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    }
    refilter();
}

void NodesDrawerComponent::setVst3Catalog(std::vector<core::host::ScannedVst3Plugin> plugins)
{
    vst3Catalog_ = std::move(plugins);
    refilter();
}

void NodesDrawerComponent::refilter()
{
    filtered_.clear();
    filteredVst3_.clear();
    const auto q = searchBox_.getText().trim().toLowerCase().toStdString();

    if ((activeCategory_ == "All" || activeCategory_ == "VST3") && signalFilter_ == SignalFilter::All) {
        for (const auto& pl : vst3Catalog_) {
            const auto nameLow = juce::String(pl.name).toLowerCase().toStdString();
            const auto mfrLow = juce::String(pl.manufacturer).toLowerCase().toStdString();
            const auto catLow = juce::String(pl.category).toLowerCase().toStdString();
            if (!q.empty() && nameLow.find(q) == std::string::npos
                && mfrLow.find(q) == std::string::npos && catLow.find(q) == std::string::npos) {
                continue;
            }
            filteredVst3_.push_back(pl);
        }
    }

    if (activeCategory_ != "VST3") {
        const auto rankedHits = NodeCatalogSearchFilter::search(registry_, q, NodeCatalogFacet::All);
        std::vector<const nodes::NodeMetadata*> seen;
        seen.reserve(rankedHits.size());
        for (const auto& hit : rankedHits) {
            if (!hit.meta) continue;
            if (activeCategory_ != "All" && hit.meta->category != activeCategory_)
                continue;
            if (!matchesSignalFilter(*hit.meta))
                continue;
            filtered_.push_back(hit.meta);
            seen.push_back(hit.meta);
        }
        if (!q.empty()) {
            for (const auto* meta : registry_.allMetadata()) {
                if (!meta) continue;
                if (activeCategory_ != "All" && meta->category != activeCategory_)
                    continue;
                if (!matchesSignalFilter(*meta))
                    continue;
                if (std::find(seen.begin(), seen.end(), meta) != seen.end())
                    continue;
                if (NodePaletteComponent::matchesQueryOrSynonym(*meta, q))
                    filtered_.push_back(meta);
            }
        }
    }

    rebuildDisplayRows();
}

void NodesDrawerComponent::rebuildDisplayRows()
{
    displayRows_.clear();
    const auto q = searchBox_.getText().trim().toLowerCase().toStdString();
    const bool qActive = !q.empty();

    if (quickScope_ == QuickScope::Templates) {
        if (prefs_) {
            for (size_t i = 0; i < prefs_->userNodeTemplates.size(); ++i) {
                const auto& tmpl = prefs_->userNodeTemplates[i];
                if (qActive && juce::String(tmpl.name).toLowerCase().toStdString().find(q) == std::string::npos
                    && juce::String(tmpl.typeId).toLowerCase().toStdString().find(q) == std::string::npos)
                    continue;
                DisplayRow r;
                r.isTemplate = true;
                r.tmplIdx = i;
                displayRows_.push_back(std::move(r));
            }
        }
        listBox_.updateContent();
        repaint();
        return;
    }

    if (quickScope_ == QuickScope::Favorites || quickScope_ == QuickScope::Recents) {
        if (prefs_) {
            const auto& list = (quickScope_ == QuickScope::Favorites) ? prefs_->favoriteNodeTypes : prefs_->recentNodeTypes;
            for (const auto& tid : list) {
                for (const auto* m : filtered_) {
                    if (m && m->typeId == tid) {
                        DisplayRow r;
                        r.meta = m;
                        displayRows_.push_back(std::move(r));
                        break;
                    }
                }
            }
        }
        listBox_.updateContent();
        repaint();
        return;
    }

    if (!accordionMode_ || qActive || activeCategory_ != "All") {
        for (const auto* meta : filtered_) {
            DisplayRow r;
            r.isHeader = false;
            r.meta = meta;
            displayRows_.push_back(std::move(r));
        }
        for (size_t i = 0; i < filteredVst3_.size(); ++i) {
            DisplayRow r;
            r.isHeader = false;
            r.isVst3 = true;
            r.vst3Idx = i;
            displayRows_.push_back(std::move(r));
        }
    } else {
        std::map<std::string, std::vector<const nodes::NodeMetadata*>> byCat;
        for (const auto* m : filtered_) {
            if (m) byCat[m->category].push_back(m);
        }
        for (const auto& [cat, items] : byCat) {
            DisplayRow hdr;
            hdr.isHeader = true;
            hdr.headerTitle = cat;
            hdr.headerCount = static_cast<int>(items.size());
            displayRows_.push_back(std::move(hdr));
            if (unfoldedCategories_.count(cat) > 0) {
                for (const auto* m : items) {
                    DisplayRow r;
                    r.meta = m;
                    displayRows_.push_back(std::move(r));
                }
            }
        }
        if (!filteredVst3_.empty()) {
            DisplayRow hdr;
            hdr.isHeader = true;
            hdr.headerTitle = "VST3";
            hdr.headerCount = static_cast<int>(filteredVst3_.size());
            displayRows_.push_back(std::move(hdr));
            if (unfoldedCategories_.count("VST3") > 0) {
                for (size_t i = 0; i < filteredVst3_.size(); ++i) {
                    DisplayRow r;
                    r.isVst3 = true;
                    r.vst3Idx = i;
                    displayRows_.push_back(std::move(r));
                }
            }
        }
    }
    listBox_.updateContent();
    repaint();
}

int NodesDrawerComponent::getNumRows()
{
    return static_cast<int>(displayRows_.size());
}

void NodesDrawerComponent::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= displayRows_.size())
        return;
    const auto& dr = displayRows_[static_cast<size_t>(row)];

    if (dr.isHeader) {
        const bool unfolded = unfoldedCategories_.count(dr.headerTitle) > 0;
        g.setColour(theme::live(ThemeToken::NodeBody));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f, 1.0f);
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText((unfolded ? juce::String::charToString(0x25BE) : juce::String::charToString(0x25B8))
                       + "  " + dr.headerTitle,
                   8, 0, std::max(40, w - 48), h, juce::Justification::centredLeft, true);
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(10.0f);
        g.drawText(juce::String(dr.headerCount), w - 40, 0, 32, h, juce::Justification::centredRight, false);
        return;
    }

    if (dr.isTemplate) {
        if (!prefs_ || dr.tmplIdx >= prefs_->userNodeTemplates.size()) return;
        const auto& tmpl = prefs_->userNodeTemplates[dr.tmplIdx];
        if (selected) {
            g.setColour(theme::live(ThemeToken::Hover));
            g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
        }
        g.setColour(tmpl.accentColor != 0 ? juce::Colour(tmpl.accentColor) : theme::live(ThemeToken::MainAccent));
        g.fillEllipse(8.0f, static_cast<float>(h) * 0.5f - 3.5f, 7.0f, 7.0f);
        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.setFont(12.0f);
        g.drawText(tmpl.name, 20, 2, std::max(40, w - 104), h - 4, juce::Justification::centredLeft, true);
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(10.0f);
        g.drawText("TMPL", w - 76, 2, 70, h - 4, juce::Justification::centredRight, true);
        return;
    }

    if (dr.isVst3) {
        if (dr.vst3Idx >= filteredVst3_.size()) return;
        const auto& pl = filteredVst3_[dr.vst3Idx];
        if (selected) {
            g.setColour(theme::live(ThemeToken::Hover));
            g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
        }
        g.setColour(juce::Colour(0xff10b981u));
        g.fillEllipse(8.0f, static_cast<float>(h) * 0.5f - 3.5f, 7.0f, 7.0f);
        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.setFont(12.0f);
        g.drawText(pl.name, 20, 2, std::max(40, w - 92), h - 4, juce::Justification::centredLeft, true);
        g.setColour(juce::Colour(0xff34d399u));
        g.setFont(10.0f);
        g.drawText("VST3", w - 68, 2, 62, h - 4, juce::Justification::centredRight, true);
        return;
    }

    const auto* meta = dr.meta;
    if (!meta) return;

    if (selected) {
        g.setColour(theme::live(ThemeToken::Hover));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
    }

    juce::Colour dot = theme::live(ThemeToken::MainAccent);
    if (meta->category == "MIDI") dot = theme::live(ThemeToken::WireMidi);
    else if (meta->category == "Modulation") dot = theme::live(ThemeToken::WireCv);
    else if (meta->category == "Filters" || meta->category == "Effects") dot = theme::live(ThemeToken::WireAudio);
    else if (meta->category == "Core") dot = theme::live(ThemeToken::SceneNodes);

    const bool cardMode = (h >= 44);
    g.setColour(dot);
    g.fillEllipse(8.0f, cardMode ? 11.0f : static_cast<float>(h) * 0.5f - 3.5f, 7.0f, 7.0f);

    const bool dual = supportsDualMonoStereo(*meta);
    const int helpReserve = 24;
    const int rightReserve = (dual ? 98 : 68) + helpReserve;
    const int topH = cardMode ? 22 : (h - 4);
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(juce::FontOptions(12.0f, cardMode ? juce::Font::bold : juce::Font::plain));
    g.drawText(meta->displayName, 20, 2, std::max(40, w - 20 - rightReserve), topH, juce::Justification::centredLeft, true);

    if (cardMode) {
        int inC = 0, outC = 0;
        if (const auto it = signalCache_.find(meta->typeId); it != signalCache_.end()) {
            inC = it->second.inPorts;
            outC = it->second.outPorts;
        }
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(9.5f);
        g.drawText(juce::String(meta->category) + "  •  In " + juce::String(inC) + " / Out " + juce::String(outC)
                       + "  (" + juce::String(meta->typeId) + ")",
                   20, 22, std::max(40, w - 26 - helpReserve), h - 24, juce::Justification::topLeft, true);
    }

    if (dual) {
        const juce::Rectangle<float> monoR(static_cast<float>(w - 94 - helpReserve), 4.0f, 42.0f, static_cast<float>(topH - 4));
        const juce::Rectangle<float> stR(static_cast<float>(w - 48 - helpReserve), 4.0f, 44.0f, static_cast<float>(topH - 4));
        g.setColour(selected ? juce::Colour(0xff103d52u) : theme::live(ThemeToken::Background));
        g.fillRoundedRectangle(monoR, 3.0f);
        g.fillRoundedRectangle(stR, 3.0f);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(monoR, 3.0f, 1.0f);
        g.drawRoundedRectangle(stR, 3.0f, 1.0f);
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.setFont(9.0f);
        g.drawText("MONO", monoR, juce::Justification::centred);
        g.drawText("STEREO", stR, juce::Justification::centred);
    } else if (!cardMode) {
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(10.0f);
        g.drawText(meta->category, w - 66 - helpReserve, 2, 60, h - 4, juce::Justification::centredRight, true);
    }

    // Per-node clickable '?' Help badge at far right (zero overlap)
    const juce::Rectangle<float> helpR(static_cast<float>(w - 22), 4.0f, 18.0f, static_cast<float>(std::max(14, topH - 4)));
    g.setColour(theme::live(ThemeToken::NodeBody));
    g.fillRoundedRectangle(helpR, 4.0f);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.65f));
    g.drawRoundedRectangle(helpR, 4.0f, 1.0f);
    g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    g.drawText("?", helpR, juce::Justification::centred, false);
}

void NodesDrawerComponent::listBoxItemClicked(int row, const juce::MouseEvent& e)
{
    if (row < 0 || static_cast<size_t>(row) >= displayRows_.size()) return;
    const auto& dr = displayRows_[static_cast<size_t>(row)];
    if (dr.isHeader) {
        if (unfoldedCategories_.count(dr.headerTitle) > 0)
            unfoldedCategories_.erase(dr.headerTitle);
        else
            unfoldedCategories_.insert(dr.headerTitle);
        foldAllBtn_.setButtonText(unfoldedCategories_.empty() ? "Unfold All" : "Fold All");
        rebuildDisplayRows();
        return;
    }
    if (dr.isTemplate) {
        if (!prefs_ || dr.tmplIdx >= prefs_->userNodeTemplates.size()) return;
        const auto tmpl = prefs_->userNodeTemplates[dr.tmplIdx];
        if (e.mods.isPopupMenu()) {
            juce::PopupMenu menu;
            menu.addItem(1, "Insert Template '" + juce::String(tmpl.name) + "'");
            menu.addItem(2, "Delete Template");
            juce::Component::SafePointer<NodesDrawerComponent> safeThis(this);
            menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, tmpl](int res) {
                if (!safeThis) return;
                if (res == 1) {
                    if (safeThis->onSpawnNodeTemplate) safeThis->onSpawnNodeTemplate(tmpl.typeId, tmpl.params, tmpl.accentColor);
                    else if (safeThis->onSpawnNode) safeThis->onSpawnNode(tmpl.typeId);
                } else if (res == 2 && safeThis->prefs_) {
                    safeThis->prefs_->deleteUserNodeTemplate(tmpl.id);
                    safeThis->refilter();
                }
            });
            return;
        }
        if (e.getNumberOfClicks() >= 2) {
            if (onSpawnNodeTemplate) onSpawnNodeTemplate(tmpl.typeId, tmpl.params, tmpl.accentColor);
            else if (onSpawnNode) onSpawnNode(tmpl.typeId);
        }
        return;
    }
    if (dr.isVst3) {
        if (dr.vst3Idx < filteredVst3_.size() && e.getNumberOfClicks() >= 2 && onSpawnVst3Plugin)
            onSpawnVst3Plugin(filteredVst3_[dr.vst3Idx]);
        return;
    }
    const auto* meta = dr.meta;
    if (!meta) return;
    const int w = listBox_.getWidth();
    constexpr int helpReserve = 24;
    if (e.x >= w - 24 && e.x <= w - 2) {
        if (onOpenNodeHelp)
            onOpenNodeHelp(meta->typeId);
        return;
    }
    if (e.mods.isPopupMenu()) {
        juce::PopupMenu menu;
        menu.addItem(1, "Insert " + juce::String(meta->displayName) + " onto Canvas");
        if (prefs_) {
            const bool isFav = prefs_->isFavoriteNodeType(meta->typeId);
            menu.addItem(3, isFav ? "Unpin from Favorites" : "Pin to Favorites");
        }
        menu.addItem(2, "Open Interactive Help (F1)...");
        juce::Component::SafePointer<NodesDrawerComponent> safeThis(this);
        const std::string tid = meta->typeId;
        menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, tid](int res) {
            if (!safeThis || res <= 0) return;
            if (res == 1 && safeThis->onSpawnNode) safeThis->onSpawnNode(tid);
            else if (res == 2 && safeThis->onOpenNodeHelp) safeThis->onOpenNodeHelp(tid);
            else if (res == 3 && safeThis->prefs_) {
                safeThis->prefs_->toggleFavoriteNodeType(tid);
                safeThis->refilter();
            }
        });
        return;
    }
    if (supportsDualMonoStereo(*meta)) {
        if (e.x >= w - 94 - helpReserve && e.x < w - 50 - helpReserve) {
            if (onSpawnNodeWithTopology) onSpawnNodeWithTopology(meta->typeId, false);
            else if (onSpawnNode) onSpawnNode(meta->typeId);
            return;
        }
        if (e.x >= w - 48 - helpReserve && e.x <= w - 4 - helpReserve) {
            if (onSpawnNodeWithTopology) onSpawnNodeWithTopology(meta->typeId, true);
            else if (onSpawnNode) onSpawnNode(meta->typeId);
            return;
        }
    }
    if (e.getNumberOfClicks() >= 2 && onSpawnNode)
        onSpawnNode(meta->typeId);
}

void NodesDrawerComponent::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || static_cast<size_t>(row) >= displayRows_.size()) return;
    const auto& dr = displayRows_[static_cast<size_t>(row)];
    if (dr.isHeader) return;
    if (dr.isTemplate) {
        if (prefs_ && dr.tmplIdx < prefs_->userNodeTemplates.size()) {
            const auto& tmpl = prefs_->userNodeTemplates[dr.tmplIdx];
            if (onSpawnNodeTemplate) onSpawnNodeTemplate(tmpl.typeId, tmpl.params, tmpl.accentColor);
            else if (onSpawnNode) onSpawnNode(tmpl.typeId);
        }
        return;
    }
    if (dr.isVst3) {
        if (dr.vst3Idx < filteredVst3_.size() && onSpawnVst3Plugin)
            onSpawnVst3Plugin(filteredVst3_[dr.vst3Idx]);
        return;
    }
    if (dr.meta && onSpawnNode)
        onSpawnNode(dr.meta->typeId);
}

void NodesDrawerComponent::returnKeyPressed(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= displayRows_.size()) return;
    const auto& dr = displayRows_[static_cast<size_t>(row)];
    if (dr.isHeader) {
        if (unfoldedCategories_.count(dr.headerTitle) > 0) unfoldedCategories_.erase(dr.headerTitle);
        else unfoldedCategories_.insert(dr.headerTitle);
        rebuildDisplayRows();
        return;
    }
    if (dr.isTemplate) {
        if (prefs_ && dr.tmplIdx < prefs_->userNodeTemplates.size()) {
            const auto& tmpl = prefs_->userNodeTemplates[dr.tmplIdx];
            if (onSpawnNodeTemplate) onSpawnNodeTemplate(tmpl.typeId, tmpl.params, tmpl.accentColor);
            else if (onSpawnNode) onSpawnNode(tmpl.typeId);
        }
        return;
    }
    if (dr.isVst3) {
        if (dr.vst3Idx < filteredVst3_.size() && onSpawnVst3Plugin)
            onSpawnVst3Plugin(filteredVst3_[dr.vst3Idx]);
        return;
    }
    if (dr.meta && onSpawnNode)
        onSpawnNode(dr.meta->typeId);
}

juce::var NodesDrawerComponent::dragDescriptionForRow(int row) const
{
    if (row < 0 || static_cast<size_t>(row) >= displayRows_.size()) return {};
    const auto& dr = displayRows_[static_cast<size_t>(row)];
    if (dr.isHeader) return {};
    if (dr.isVst3) {
        if (dr.vst3Idx < filteredVst3_.size())
            return juce::String("plugit-vst3:") + juce::String(filteredVst3_[dr.vst3Idx].filePath);
        return {};
    }
    return dr.meta ? juce::var(juce::String("plugit-node:") + juce::String(dr.meta->typeId)) : juce::var{};
}

juce::var NodesDrawerComponent::getDragSourceDescription(const juce::SparseSet<int>& rowsToDescribe)
{
    if (rowsToDescribe.size() <= 0) return {};
    return dragDescriptionForRow(rowsToDescribe[0]);
}

void NodesDrawerComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawLine(static_cast<float>(getWidth()) - 0.5f, 0.0f, static_cast<float>(getWidth()) - 0.5f, static_cast<float>(getHeight()), 1.0f);
}

void NodesDrawerComponent::resized()
{
    auto area = getLocalBounds().reduced(8, 8);
    auto hdr = area.removeFromTop(20);
    foldAllBtn_.setBounds(hdr.removeFromRight(68));
    hdr.removeFromRight(4);
    titleLabel_.setBounds(hdr);
    area.removeFromTop(4);
    searchBox_.setBounds(area.removeFromTop(24));
    area.removeFromTop(4);

    auto qRow = area.removeFromTop(20);
    const int qGap = 2;
    const int qw = std::max(32, (qRow.getWidth() - qGap * 3) / 4);
    for (size_t i = 0; i < quickScopePills_.size(); ++i) {
        const int w = (i + 1 == quickScopePills_.size()) ? std::max(0, qRow.getWidth()) : std::min(qw, qRow.getWidth());
        quickScopePills_[i]->setBounds(qRow.removeFromLeft(w));
        if (i + 1 < quickScopePills_.size()) qRow.removeFromLeft(qGap);
    }
    area.removeFromTop(4);

    auto sigRow = area.removeFromTop(20);
    const int sGap = 2;
    const int sw = std::max(28, (sigRow.getWidth() - sGap * 5) / 6);
    for (size_t i = 0; i < signalPills_.size(); ++i) {
        const int w = (i + 1 == signalPills_.size()) ? std::max(0, sigRow.getWidth()) : std::min(sw, sigRow.getWidth());
        signalPills_[i]->setBounds(sigRow.removeFromLeft(w));
        if (i + 1 < signalPills_.size()) sigRow.removeFromLeft(sGap);
    }
    area.removeFromTop(5);

    const int cols = 3;
    const int pillW = std::max(44, (area.getWidth() - (cols - 1) * 3) / cols);
    const int rows = static_cast<int>((categoryPills_.size() + cols - 1) / cols);
    for (size_t i = 0; i < categoryPills_.size(); ++i) {
        const int c = static_cast<int>(i) % cols;
        const int r = static_cast<int>(i) / cols;
        categoryPills_[i]->setBounds(area.getX() + c * (pillW + 3), area.getY() + r * 21, pillW, 18);
    }
    area.removeFromTop(rows * 21 + 4);

    auto footer = area.removeFromBottom(20);
    sizeLbl_.setBounds(footer.removeFromLeft(34));
    sizeSlider_.setBounds(footer);
    area.removeFromBottom(4);

    listBox_.setBounds(area);
}

std::unique_ptr<juce::AccessibilityHandler> NodesDrawerComponent::createAccessibilityHandler()
{
    return std::make_unique<NodesDrawerAccessibilityHandler>(*this);
}

} // namespace plugit::editor
