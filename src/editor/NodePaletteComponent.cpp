#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/NodeCatalogSearchFilter.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <array>
#include <cctype>

namespace plugit::editor {

namespace {

std::string toLowerCopy(const std::string& s)
{
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

struct SynonymRule {
    const char* alias;
    const char* targetSubstr;
};

constexpr std::array<SynonymRule, 28> kSynonyms = {{
    {"vca",       "util.gain"},
    {"amp",       "util.gain"},
    {"volume",    "util.gain"},
    {"adsr",      "mod.adsr"},
    {"env",       "mod.adsr"},
    {"envelope",  "mod.adsr"},
    {"lp",        "flt.svf"},
    {"lpf",       "flt.svf"},
    {"lowpass",   "flt.svf"},
    {"hp",        "flt.svf"},
    {"hpf",       "flt.svf"},
    {"moog",      "flt.ladder"},
    {"saturate",  "fx.saturator"},
    {"drive",     "fx.saturator"},
    {"dist",      "fx.saturator"},
    {"verb",      "fx.reverb"},
    {"reverb",    "fx.reverb"},
    {"echo",      "fx.delay"},
    {"comp",      "dyn.compressor"},
    {"vco",       "osc.basic"},
    {"osc",       "osc."},
    {"lfo",       "mod.lfo"},
    {"arp",       "midi.arp"},
    {"poly",      "core.poly_container"},
    {"script",    "datit.vm"},
    {"nucli",     "datit.vm"},
    {"code",      "datit.vm"},
    {"jack",      "ui.jack_"},
}};

constexpr std::array<const char*, 9> kQuickCategories = {
    "All", "Oscillators", "Filters", "Effects", "Modulation", "MIDI", "Utility", "UI", "Core"
};

} // namespace

bool NodePaletteComponent::matchesQueryOrSynonym(const nodes::NodeMetadata& meta, const std::string& lowerQuery)
{
    if (lowerQuery.empty()) return true;
    const auto nameL = toLowerCopy(meta.displayName);
    const auto catL = toLowerCopy(meta.category);
    const auto idL = toLowerCopy(meta.typeId);
    if (nameL.find(lowerQuery) != std::string::npos
        || catL.find(lowerQuery) != std::string::npos
        || idL.find(lowerQuery) != std::string::npos)
        return true;

    for (const auto& rule : kSynonyms) {
        const std::string alias(rule.alias);
        if (lowerQuery == alias || (lowerQuery.size() >= 2 && alias.find(lowerQuery) == 0)) {
            if (idL.find(rule.targetSubstr) != std::string::npos)
                return true;
        }
    }
    return false;
}

NodePaletteComponent::NodePaletteComponent(const nodes::NodeRegistry& registry)
    : registry_(registry)
{
    auto setupModeBtn = [this](juce::TextButton& b, SourceMode m) {
        b.onClick = [this, m]() { setSourceMode(m); };
        addAndMakeVisible(b);
    };
    setupModeBtn(tabNodesBtn_, SourceMode::Nodes);
    setupModeBtn(tabModulesBtn_, SourceMode::Modules);
    setupModeBtn(tabVst3Btn_, SourceMode::Vst3);

    searchBox_.setTextToShowWhenEmpty("Search nodes, synonyms (vca, adsr, lp)...", juce::Colour(theme::kTextMuted));
    StudioAccessibility::configureControlMetadata(searchBox_, "Quick Palette Search", "Type node name or synth alias (vca, adsr, lp)", true);
    StudioAccessibility::configureControlMetadata(listBox_, "Quick Palette Results", "Select node or press Enter to insert", true);
    StudioAccessibility::configureButton(tabNodesBtn_, "Nodes Tab", "Search built-in DSP and MIDI nodes");
    StudioAccessibility::configureButton(tabModulesBtn_, "Modules Tab", "Search packaged modules");
    StudioAccessibility::configureButton(tabVst3Btn_, "VST3 Tab", "Search scanned VST3 plugins");
    searchBox_.onTextChange = [this]() { refilter(); };
    searchBox_.onReturnKey = [this]() { commitSelected(); };
    searchBox_.onEscapeKey = [this]() { if (onDismiss) onDismiss(); };
    addAndMakeVisible(searchBox_);

    for (const char* cat : kQuickCategories) {
        auto pill = std::make_unique<juce::TextButton>(cat);
        const std::string catStr(cat);
        pill->onClick = [this, catStr]() { setCategoryFilter(catStr); };
        addAndMakeVisible(*pill);
        categoryPills_.push_back(std::move(pill));
    }

    listBox_.setModel(this);
    listBox_.setRowHeight(26);
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Surfaces));
    addAndMakeVisible(listBox_);

    setSourceMode(SourceMode::Nodes);
}

void NodePaletteComponent::focusSearch()
{
    searchBox_.grabKeyboardFocus();
}

void NodePaletteComponent::setSourceMode(SourceMode mode)
{
    mode_ = mode;
    auto styleTab = [mode](juce::TextButton& b, SourceMode m) {
        const bool on = (mode == m);
        b.setToggleState(on, juce::dontSendNotification);
        b.setColour(juce::TextButton::buttonColourId, on ? juce::Colour(0xff103d52u) : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId, on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleTab(tabNodesBtn_, SourceMode::Nodes);
    styleTab(tabModulesBtn_, SourceMode::Modules);
    styleTab(tabVst3Btn_, SourceMode::Vst3);
    refilter();
}

void NodePaletteComponent::setSearchText(const juce::String& q)
{
    searchBox_.setText(q, juce::dontSendNotification);
    refilter();
}

void NodePaletteComponent::setCategoryFilter(const std::string& cat)
{
    activeCategory_ = cat.empty() ? "All" : cat;
    for (auto& p : categoryPills_) {
        const bool on = (p->getButtonText().toStdString() == activeCategory_);
        p->setToggleState(on, juce::dontSendNotification);
        p->setColour(juce::TextButton::buttonColourId, on ? juce::Colour(0xff103d52u) : theme::live(ThemeToken::Background));
        p->setColour(juce::TextButton::textColourOffId, on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    }
    refilter();
}

void NodePaletteComponent::setVst3Catalog(std::vector<core::host::ScannedVst3Plugin> plugins)
{
    vst3Catalog_ = std::move(plugins);
    if (mode_ == SourceMode::Vst3) refilter();
}

void NodePaletteComponent::setCompatiblePortFilter(core::SignalType sigType, bool requireInputPort)
{
    hasCompatFilter_ = true;
    compatSignalType_ = sigType;
    compatRequireInput_ = requireInputPort;
    refilter();
}

void NodePaletteComponent::clearCompatiblePortFilter()
{
    if (!hasCompatFilter_) return;
    hasCompatFilter_ = false;
    refilter();
}

void NodePaletteComponent::setModuleCatalog(std::vector<PaletteModuleEntry> modules)
{
    moduleCatalog_ = std::move(modules);
    if (mode_ == SourceMode::Modules) refilter();
}

std::string NodePaletteComponent::firstFilteredTypeId() const
{
    return filtered_.empty() ? std::string{} : filtered_.front()->typeId;
}

void NodePaletteComponent::refilter()
{
    filtered_.clear();
    filteredModules_.clear();
    filteredVst3_.clear();
    const auto q = toLowerCopy(searchBox_.getText().trim().toStdString());
    const auto catLow = toLowerCopy(activeCategory_);

    if (mode_ == SourceMode::Modules) {
        for (const auto& mod : moduleCatalog_) {
            const auto nameLow = toLowerCopy(mod.name);
            const auto catMod = toLowerCopy(mod.category);
            const auto idLow = toLowerCopy(mod.id);
            const auto tagsLow = toLowerCopy(mod.tags);
            if (!q.empty() && nameLow.find(q) == std::string::npos
                && catMod.find(q) == std::string::npos
                && idLow.find(q) == std::string::npos
                && tagsLow.find(q) == std::string::npos) {
                continue;
            }
            if (activeCategory_ != "All" && catMod.find(catLow) == std::string::npos && catLow.find(catMod) == std::string::npos)
                continue;
            filteredModules_.push_back(mod);
        }
    }

    if (mode_ == SourceMode::Vst3) {
        for (const auto& pl : vst3Catalog_) {
            const auto nameLow = toLowerCopy(pl.name);
            const auto mfrLow = toLowerCopy(pl.manufacturer);
            const auto catPl = toLowerCopy(pl.category);
            if (!q.empty() && nameLow.find(q) == std::string::npos
                && mfrLow.find(q) == std::string::npos
                && catPl.find(q) == std::string::npos) {
                continue;
            }
            filteredVst3_.push_back(pl);
        }
    }

    const auto ranked = NodeCatalogSearchFilter::search(registry_, q, NodeCatalogFacet::All);
    auto acceptMeta = [&](const nodes::NodeMetadata* meta) -> bool {
        if (!meta) return false;
        if (mode_ == SourceMode::Modules) {
            const bool isMod = (meta->typeId == "core.poly_container" || meta->typeId == "core.macro_group"
                                || meta->typeId == "mod.module" || meta->typeId == "mod.subgraph"
                                || meta->typeId == "mod.poly_module" || meta->typeId == "mod.parallel_module"
                                || meta->typeId == "mod.rack_canvas" || meta->typeId.rfind("datit.", 0) == 0);
            if (!isMod) return false;
        } else if (mode_ == SourceMode::Vst3) {
            if (!filteredVst3_.empty() || meta->typeId.rfind("host.", 0) != 0)
                return false;
        }
        if (activeCategory_ != "All") {
            const auto mCat = toLowerCopy(meta->category);
            if (mCat.find(catLow) == std::string::npos && catLow.find(mCat) == std::string::npos)
                return false;
        }
        if (hasCompatFilter_) {
            bool hasMatch = false;
            if (auto probe = registry_.create(meta->typeId)) {
                for (const auto& p : probe->getPorts()) {
                    if (p.isOutput != compatRequireInput_ && p.type == compatSignalType_) {
                        hasMatch = true;
                        break;
                    }
                }
            }
            if (!hasMatch) return false;
        }
        return true;
    };

    for (const auto& hit : ranked) {
        if (acceptMeta(hit.meta))
            filtered_.push_back(hit.meta);
    }
    if (!q.empty()) {
        for (const auto* meta : registry_.allMetadata()) {
            if (!acceptMeta(meta)) continue;
            if (std::find(filtered_.begin(), filtered_.end(), meta) != filtered_.end())
                continue;
            if (matchesQueryOrSynonym(*meta, q))
                filtered_.push_back(meta);
        }
    }

    listBox_.updateContent();
    if (!filteredVst3_.empty() || !filteredModules_.empty() || !filtered_.empty())
        listBox_.selectRow(0);
    repaint();
}

void NodePaletteComponent::commitSelected()
{
    const int row = listBox_.getSelectedRow();
    if (mode_ == SourceMode::Vst3 && row >= 0 && row < static_cast<int>(filteredVst3_.size())) {
        if (onVst3PluginChosen) {
            onVst3PluginChosen(filteredVst3_[static_cast<size_t>(row)]);
            return;
        }
    }
    if (mode_ == SourceMode::Modules && row >= 0) {
        if (row < static_cast<int>(filteredModules_.size())) {
            if (onModuleChosen) {
                onModuleChosen(filteredModules_[static_cast<size_t>(row)]);
                return;
            }
        }
        const int nodeRow = row - static_cast<int>(filteredModules_.size());
        if (nodeRow >= 0 && nodeRow < static_cast<int>(filtered_.size()) && onNodeChosen) {
            onNodeChosen(filtered_[static_cast<size_t>(nodeRow)]->typeId);
            return;
        }
    }
    if (row >= 0 && row < static_cast<int>(filtered_.size()) && onNodeChosen)
        onNodeChosen(filtered_[static_cast<size_t>(row)]->typeId);
}

void NodePaletteComponent::paint(juce::Graphics& g)
{
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 8.0f);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.75f));
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 8.0f, 1.5f);
}

void NodePaletteComponent::resized()
{
    auto area = getLocalBounds().reduced(8);
    auto modeRow = area.removeFromTop(24);
    const int mw = (modeRow.getWidth() - 8) / 3;
    tabNodesBtn_.setBounds(modeRow.removeFromLeft(mw)); modeRow.removeFromLeft(4);
    tabModulesBtn_.setBounds(modeRow.removeFromLeft(mw)); modeRow.removeFromLeft(4);
    tabVst3Btn_.setBounds(modeRow);
    area.removeFromTop(6);

    searchBox_.setBounds(area.removeFromTop(26));
    area.removeFromTop(6);

    const int cols = std::max(3, std::min(5, (area.getWidth() + 3) / 54));
    const int px = area.getX();
    const int py = area.getY();
    const int pillW = std::max(36, (area.getWidth() - (cols - 1) * 3) / cols);
    const int rows = static_cast<int>((categoryPills_.size() + static_cast<size_t>(cols) - 1u) / static_cast<size_t>(cols));
    for (size_t i = 0; i < categoryPills_.size(); ++i) {
        const int col = static_cast<int>(i) % cols;
        const int row = static_cast<int>(i) / cols;
        categoryPills_[i]->setBounds(px + col * (pillW + 3), py + row * 22, pillW, 19);
    }
    area.removeFromTop(rows * 22 + 4);
    listBox_.setBounds(area);
}

int NodePaletteComponent::getNumRows()
{
    if (mode_ == SourceMode::Vst3) {
        if (!filteredVst3_.empty()) return static_cast<int>(filteredVst3_.size());
        return filtered_.empty() ? 1 : static_cast<int>(filtered_.size());
    }
    if (mode_ == SourceMode::Modules)
        return static_cast<int>(filteredModules_.size() + filtered_.size());
    return static_cast<int>(filtered_.size());
}

void NodePaletteComponent::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (mode_ == SourceMode::Modules && row >= 0 && row < static_cast<int>(filteredModules_.size())) {
        const auto& mod = filteredModules_[static_cast<size_t>(row)];
        if (selected) {
            g.setColour(theme::live(ThemeToken::Hover));
            g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
        }
        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.setFont(12.5f);
        g.drawText(mod.name, 8, 0, w - 120, h, juce::Justification::centredLeft, true);

        g.setColour(theme::live(ThemeToken::MainAccent));
        g.setFont(10.5f);
        const juce::String rightMeta = juce::String(mod.isFactory ? "[Factory] " : "[File] ") + mod.category;
        g.drawText(rightMeta, w - 116, 0, 108, h, juce::Justification::centredRight, true);
        return;
    }
    const int effRow = (mode_ == SourceMode::Modules) ? (row - static_cast<int>(filteredModules_.size())) : row;
    if (mode_ == SourceMode::Vst3 && row >= 0 && row < static_cast<int>(filteredVst3_.size())) {
        const auto& pl = filteredVst3_[static_cast<size_t>(row)];
        if (selected) {
            g.setColour(theme::live(ThemeToken::Hover));
            g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
        }
        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.setFont(12.5f);
        g.drawText(pl.name, 8, 0, w - 120, h, juce::Justification::centredLeft, true);

        g.setColour(theme::live(ThemeToken::MainAccent));
        g.setFont(10.5f);
        const juce::String rightMeta = juce::String(pl.isInstrument ? "Synth" : "FX")
                                       + (pl.manufacturer.empty() ? "" : (" | " + juce::String(pl.manufacturer)));
        g.drawText(rightMeta, w - 116, 0, 108, h, juce::Justification::centredRight, true);
        return;
    }
    if (filtered_.empty() && mode_ == SourceMode::Vst3) {
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(11.5f);
        g.drawText("No third-party VST3 plugins scanned yet (open Settings -> VST3 Plugins)",
                   8, 0, w - 16, h, juce::Justification::centredLeft, true);
        return;
    }
    if (effRow < 0 || effRow >= static_cast<int>(filtered_.size())) return;
    const auto* meta = filtered_[static_cast<size_t>(effRow)];

    if (selected) {
        g.setColour(theme::live(ThemeToken::Hover));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
    }
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(12.5f);
    g.drawText(meta->displayName, 8, 0, w - 96, h, juce::Justification::centredLeft, true);

    g.setColour(theme::live(ThemeToken::MainAccent));
    g.setFont(10.5f);
    g.drawText(meta->category, w - 92, 0, 84, h, juce::Justification::centredRight, true);
}

void NodePaletteComponent::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    listBox_.selectRow(row);
    commitSelected();
}

void NodePaletteComponent::returnKeyPressed(int)
{
    commitSelected();
}

} // namespace plugit::editor
