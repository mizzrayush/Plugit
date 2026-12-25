#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <unordered_set>

namespace plugit::editor {
namespace {

std::string toLowerSafe(std::string s)
{
    for (char& ch : s)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

void drawMiniatureModuleGlyph(
    juce::Graphics& g,
    juce::Rectangle<float> box,
    const ModulesDrawerComponent::ModuleCardEntry& card)
{
    const auto acc = juce::Colour(card.accentColorArgb);
    g.setColour(acc.withAlpha(0.14f));
    g.fillRoundedRectangle(box, 5.0f);
    g.setColour(acc.withAlpha(0.55f));
    g.drawRoundedRectangle(box, 5.0f, 1.0f);

    const float cx = box.getCentreX();
    const float cy = box.getCentreY();
    const float hw = box.getWidth() * 0.34f;
    const float hh = box.getHeight() * 0.28f;

    g.setColour(acc.brighter(0.25f));
    if (card.kind == model::ModuleItemKind::Subgraph) {
        g.drawRoundedRectangle(box.reduced(4.5f, 4.5f), 3.0f, 1.2f);
        g.fillEllipse(box.getX() + 3.0f, cy - 2.0f, 4.0f, 4.0f);
        g.fillEllipse(box.getRight() - 7.0f, cy - 2.0f, 4.0f, 4.0f);
    } else if (card.isRackReady) {
        // Eurorack twin-knob + patch jack miniature diagram
        g.drawEllipse(cx - hw * 0.8f, cy - hh * 0.85f, hw * 0.7f, hw * 0.7f, 1.2f);
        g.drawEllipse(cx + hw * 0.1f, cy - hh * 0.85f, hw * 0.7f, hw * 0.7f, 1.2f);
        g.fillEllipse(cx - hw * 0.6f, cy + hh * 0.35f, 3.5f, 3.5f);
        g.fillEllipse(cx + hw * 0.35f, cy + hh * 0.35f, 3.5f, 3.5f);
    } else {
        juce::Path p;
        p.startNewSubPath(cx - hw, cy);
        p.cubicTo(cx - hw * 0.35f, cy - hh * 1.4f, cx + hw * 0.35f, cy + hh * 1.4f, cx + hw, cy);
        g.strokePath(p, juce::PathStrokeType(1.4f));
    }

    if (box.getHeight() >= 34.0f) {
        g.setFont(juce::FontOptions(7.5f, juce::Font::bold));
        g.setColour(acc.brighter(0.45f));
        g.drawText(card.glyphTag, box.withTrimmedTop(box.getHeight() * 0.56f), juce::Justification::centred, false);
    }
}

void drawCollectionArtwork(
    juce::Graphics& g,
    juce::Rectangle<float> tileRect,
    ModulesDrawerComponent::ModuleCollectionSection& sec,
    const juce::Image& cover)
{
    g.setColour(theme::live(ThemeToken::NodeBody));
    g.fillRoundedRectangle(tileRect, 5.0f);

    if (cover.isValid()) {
        g.drawImageWithin(cover,
                          static_cast<int>(tileRect.getX()),
                          static_cast<int>(tileRect.getY()),
                          static_cast<int>(tileRect.getWidth()),
                          static_cast<int>(tileRect.getHeight()),
                          juce::RectanglePlacement::fillDestination);
        g.setColour(juce::Colour(sec.accentColorArgb).withAlpha(0.55f));
        g.drawRoundedRectangle(tileRect, 5.0f, 1.0f);
        return;
    }

    // 2x2 miniature module collage matching MNodes collection banner artwork
    const float gap = 2.0f;
    const float subW = (tileRect.getWidth() - 5.0f - gap) * 0.5f;
    const float subH = (tileRect.getHeight() - 5.0f - gap) * 0.5f;
    for (int r = 0; r < 2; ++r) {
        for (int c = 0; c < 2; ++c) {
            const size_t idx = static_cast<size_t>(r * 2 + c);
            const auto cell = juce::Rectangle<float>(
                tileRect.getX() + 2.5f + static_cast<float>(c) * (subW + gap),
                tileRect.getY() + 2.5f + static_cast<float>(r) * (subH + gap),
                subW, subH);
            const uint32_t col = idx < sec.allCards.size() ? sec.allCards[idx].accentColorArgb : sec.accentColorArgb;
            g.setColour(juce::Colour(col).withAlpha(0.24f));
            g.fillRoundedRectangle(cell, 2.0f);
            g.setColour(juce::Colour(col).withAlpha(0.85f));
            g.fillEllipse(cell.getCentreX() - 2.0f, cell.getCentreY() - 2.0f, 4.0f, 4.0f);
        }
    }
    g.setColour(juce::Colour(sec.accentColorArgb).withAlpha(0.5f));
    g.drawRoundedRectangle(tileRect, 5.0f, 1.0f);
}

} // namespace

juce::Image ModulesDrawerComponent::resolveCoverImage(ModuleCollectionSection& sec)
{
    if (sec.cachedCoverImage.isValid())
        return sec.cachedCoverImage;

    if (!sec.coverImagePath.empty()) {
        const juce::File f(sec.coverImagePath.string());
        if (f.existsAsFile()) {
            sec.cachedCoverImage = juce::ImageFileFormat::loadFrom(f);
            if (sec.cachedCoverImage.isValid())
                return sec.cachedCoverImage;
        }
    }
    if (!sec.coverPngBase64.empty()) {
        juce::MemoryOutputStream mos;
        if (juce::Base64::convertFromBase64(mos, sec.coverPngBase64)) {
            sec.cachedCoverImage = juce::ImageFileFormat::loadFrom(mos.getData(), mos.getDataSize());
            if (sec.cachedCoverImage.isValid())
                return sec.cachedCoverImage;
        }
    }
    return {};
}

void ModulesDrawerComponent::rebuildSectionsCatalog()
{
    sections_.clear();

    std::unordered_set<std::string> seenFactoryPackIds{"plugit_factory_6d_master_pack"};
    std::unordered_set<std::string> seenFactoryModIds;

    // 1. All 8 curated Factory Packs containing all 64 commercial modules
    for (const auto& pack : model::FactoryModuleLibrary6B::allPacks()) {
        seenFactoryPackIds.insert(pack.packId);
        ModuleCollectionSection sec;
        sec.key = "factory:" + pack.packId;
        sec.title = pack.packName;
        sec.subtitle = pack.category + " (" + std::to_string(pack.moduleIds.size()) + ")";
        sec.accentColorArgb = pack.accentColorArgb;
        for (const auto& mid : pack.moduleIds) {
            seenFactoryModIds.insert(mid);
            if (const auto* sp = model::FactoryModuleLibrary6B::findSpec(mid)) {
                ModuleCardEntry card;
                card.isFactory = true;
                card.isRackReady = sp->isRackReady;
                card.kind = sp->isRackReady ? model::ModuleItemKind::Rack : model::ModuleItemKind::Module;
                card.id = sp->id;
                card.name = sp->name;
                card.author = "Plugit Factory";
                card.category = sp->category;
                card.description = sp->description;
                card.packId = pack.packId;
                card.packName = pack.packName;
                card.glyphTag = sp->glyphTag;
                card.tags = sp->tags;
                card.widthHp = sp->widthHp;
                card.accentColorArgb = sp->accentColorArgb;
                sec.allCards.push_back(std::move(card));
            }
        }
        if (!sec.allCards.empty())
            sections_.push_back(std::move(sec));
    }

    // 2. Installed user .plugmodpack archives & folder-based packs in resolvedModulesDir()
    const auto modsRoot = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString());
    std::error_code ec;
    if (std::filesystem::is_directory(modsRoot, ec)) {
        ModuleCollectionSection looseSec;
        looseSec.key = "user:installed_loose";
        looseSec.title = "User Installed Modules";
        looseSec.subtitle = "Custom .plugmod files";
        looseSec.isUserPack = true;
        looseSec.accentColorArgb = 0xff10b981u;

        std::filesystem::recursive_directory_iterator it(modsRoot, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::recursive_directory_iterator endIt;
        for (; !ec && it != endIt; it.increment(ec)) {
            const auto& entry = *it;
            std::error_code fEc;
            if (!entry.is_regular_file(fEc))
                continue;
            const auto ext = toLowerSafe(entry.path().extension().string());
            if (ext == ".plugmodpack") {
                model::ModulePackBundle bundle;
                if (model::ModulePackager::loadModulePack(entry.path(), bundle)) {
                    if (seenFactoryPackIds.contains(bundle.packMeta.id))
                        continue;
                    ModuleCollectionSection psec;
                    psec.key = "pack:" + bundle.packMeta.id + ":" + entry.path().filename().string();
                    psec.title = bundle.packMeta.name.empty() ? entry.path().stem().string() : bundle.packMeta.name;
                    psec.subtitle = "Pack by " + bundle.packMeta.author;
                    psec.isUserPack = true;
                    psec.accentColorArgb = bundle.packMeta.accentColorArgb != 0 ? bundle.packMeta.accentColorArgb : 0xffa78bfau;
                    psec.coverPngBase64 = bundle.coverPngBase64;
                    const auto siblingCover = entry.path().parent_path() / "_cover.png";
                    if (std::filesystem::exists(siblingCover, ec))
                        psec.coverImagePath = siblingCover;

                    for (const auto& m : bundle.modules) {
                        ModuleCardEntry card;
                        card.isFactory = false;
                        card.kind = m.meta.itemKind;
                        card.isRackReady = (m.meta.itemKind == model::ModuleItemKind::Rack)
                                        || std::any_of(m.meta.tags.begin(), m.meta.tags.end(),
                                                       [](const std::string& tg) { return toLowerSafe(tg) == "rack"; });
                        card.id = m.meta.id.empty() ? entry.path().string() + "#" + m.meta.name : m.meta.id;
                        card.name = m.meta.name;
                        card.author = m.meta.author;
                        card.category = m.meta.category;
                        card.description = m.meta.description;
                        card.packId = bundle.packMeta.id;
                        card.packName = psec.title;
                        card.glyphTag = m.meta.previewGlyph.empty() ? "USR" : m.meta.previewGlyph;
                        card.tags = m.meta.tags;
                        card.widthHp = std::max(4, m.meta.widthHp);
                        card.accentColorArgb = m.meta.accentColorArgb != 0 ? m.meta.accentColorArgb : psec.accentColorArgb;
                        card.sourcePath = entry.path();
                        psec.allCards.push_back(std::move(card));
                    }
                    if (!psec.allCards.empty())
                        sections_.push_back(std::move(psec));
                }
            } else if (ext == ".plugmod") {
                model::PackagedModuleEntry mod;
                if (model::ModulePackager::loadSingleModule(entry.path(), mod)) {
                    if (seenFactoryModIds.contains(mod.meta.id)
                        || (!mod.meta.packId.empty() && seenFactoryPackIds.contains(mod.meta.packId)))
                        continue;
                    ModuleCardEntry card;
                    card.isFactory = false;
                    card.kind = mod.meta.itemKind;
                    card.isRackReady = (mod.meta.itemKind == model::ModuleItemKind::Rack)
                                    || std::any_of(mod.meta.tags.begin(), mod.meta.tags.end(),
                                                   [](const std::string& tg) { return toLowerSafe(tg) == "rack"; });
                    card.id = entry.path().string();
                    card.name = mod.meta.name.empty() ? entry.path().stem().string() : mod.meta.name;
                    card.author = mod.meta.author;
                    card.category = mod.meta.category;
                    card.description = mod.meta.description;
                    card.packName = looseSec.title;
                    card.glyphTag = mod.meta.previewGlyph.empty() ? "MOD" : mod.meta.previewGlyph;
                    card.tags = mod.meta.tags;
                    card.widthHp = std::max(4, mod.meta.widthHp);
                    card.accentColorArgb = mod.meta.accentColorArgb != 0 ? mod.meta.accentColorArgb : 0xff10b981u;
                    card.sourcePath = entry.path();
                    looseSec.allCards.push_back(std::move(card));
                }
            }
        }
        if (!looseSec.allCards.empty())
            sections_.push_back(std::move(looseSec));
    }

    // 3. Saved reusable Subgraphs (.plugsubgraph)
    const auto subRoot = std::filesystem::path(prefs_.resolvedSubgraphsDir().getFullPathName().toStdString());
    if (std::filesystem::is_directory(subRoot, ec)) {
        ModuleCollectionSection subSec;
        subSec.key = "subgraphs:saved";
        subSec.title = "Saved Subgraphs";
        subSec.subtitle = ".plugsubgraph macros";
        subSec.isSubgraphGroup = true;
        subSec.accentColorArgb = 0xfff59e0bu;
        std::filesystem::recursive_directory_iterator it(subRoot, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::recursive_directory_iterator endIt;
        for (; !ec && it != endIt; it.increment(ec)) {
            const auto& entry = *it;
            std::error_code fEc;
            if (!entry.is_regular_file(fEc)) continue;
            if (toLowerSafe(entry.path().extension().string()) != ".plugsubgraph") continue;
            ModuleCardEntry card;
            card.isFactory = false;
            card.kind = model::ModuleItemKind::Subgraph;
            card.isRackReady = false;
            card.id = "sub:" + entry.path().string();
            card.name = entry.path().stem().string();
            card.author = "User";
            card.category = "Subgraph";
            card.description = "Reusable .plugsubgraph macro patch";
            card.packName = subSec.title;
            card.glyphTag = "SUB";
            card.tags = {"subgraph", "macro"};
            card.widthHp = 10;
            card.accentColorArgb = 0xfff59e0bu;
            card.sourcePath = entry.path();
            subSec.allCards.push_back(std::move(card));
        }
        if (!subSec.allCards.empty())
            sections_.push_back(std::move(subSec));
    }
}

void ModulesDrawerComponent::rebuildVisibleDisplayRows()
{
    displayRows_.clear();
    const int viewW = std::max(180, viewport_->getWidth() - (viewport_->isVerticalScrollBarShown() ? 10 : 2));
    const std::string gq = searchBox_.getText().trim().toStdString();
    const bool globalQueryActive = !gq.empty() || favoritesOnly_ || filterKind_ != FilterKind::All || activeTagFilter_ != "All";

    int y = 4;
    for (size_t sIdx = 0; sIdx < sections_.size(); ++sIdx) {
        auto& sec = sections_[sIdx];
        sec.visibleCards.clear();
        for (const auto& c : sec.allCards) {
            if (cardMatchesFilters(c, sec.inlineSearchOpen ? sec.inlineSearchQuery : std::string{}))
                sec.visibleCards.push_back(c);
        }

        // Hide totally empty sections only when global/type/tag filter filtered everything out
        if (sec.visibleCards.empty() && !sec.inlineSearchOpen && globalQueryActive)
            continue;

        DisplayRow hdr;
        hdr.kind = DisplayRowKind::CollectionHeader;
        hdr.sectionIndex = sIdx;
        hdr.bounds = {4, y, std::max(160, viewW - 8), 44};
        hdr.chevronBounds = {hdr.bounds.getX() + 4, hdr.bounds.getY() + 10, 18, 24};
        hdr.magnifierBounds = {hdr.bounds.getRight() - 28, hdr.bounds.getY() + 9, 24, 26};
        displayRows_.push_back(hdr);
        y += 48;

        const bool expanded = !sec.folded || sec.inlineSearchOpen || !gq.empty();
        if (expanded) {
            if (sec.inlineSearchOpen) {
                DisplayRow sr;
                sr.kind = DisplayRowKind::InlineSearch;
                sr.sectionIndex = sIdx;
                sr.bounds = {8, y, std::max(150, viewW - 16), 28};
                displayRows_.push_back(sr);
                y += 32;
            }
            for (size_t cIdx = 0; cIdx < sec.visibleCards.size(); ++cIdx) {
                DisplayRow cr;
                cr.kind = DisplayRowKind::ModuleCard;
                cr.sectionIndex = sIdx;
                cr.cardIndex = cIdx;
                cr.bounds = {8, y, std::max(150, viewW - 16), cardHeightPx_};
                cr.starBounds = {cr.bounds.getRight() - 24, cr.bounds.getY() + 4, 20, 20};
                displayRows_.push_back(cr);
                y += cardHeightPx_ + 4;
            }
        }
    }

    cardsCanvas_->setSize(viewW, std::max(y + 8, viewport_->getHeight()));
    syncInlineSearchEditorBounds();
    updateFooterSummary();
    cardsCanvas_->repaint();
}

void ModulesDrawerComponent::syncInlineSearchEditorBounds()
{
    bool shown = false;
    for (const auto& row : displayRows_) {
        if (row.kind == DisplayRowKind::InlineSearch && static_cast<int>(row.sectionIndex) == activeInlineSectionIdx_) {
            auto r = row.bounds.reduced(8, 4);
            inlineClearBtn_->setBounds(r.removeFromRight(22));
            r.removeFromRight(3);
            inlineSearchEditor_->setBounds(r);
            inlineSearchEditor_->setVisible(true);
            inlineClearBtn_->setVisible(true);
            shown = true;
            break;
        }
    }
    if (!shown) {
        inlineSearchEditor_->setVisible(false);
        inlineClearBtn_->setVisible(false);
    }
}

void ModulesDrawerComponent::updateFooterSummary()
{
    size_t totalModules = 0;
    size_t totalVisible = 0;
    for (const auto& sec : sections_) {
        totalModules += sec.allCards.size();
        totalVisible += sec.visibleCards.size();
    }
    statusLbl_.setText(juce::String(totalVisible) + "/" + juce::String(totalModules) + " mod", juce::dontSendNotification);
}

void ModulesDrawerComponent::drawCollectionHeaderRow(juce::Graphics& g, const DisplayRow& row, bool isHovered, bool isFocused)
{
    auto& sec = sections_[row.sectionIndex];
    const auto r = row.bounds.toFloat();
    g.setColour(isHovered ? theme::live(ThemeToken::Hover) : theme::live(ThemeToken::NodeBody));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(sec.inlineSearchOpen ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(r, 6.0f, (isFocused || sec.inlineSearchOpen) ? 1.4f : 1.0f);

    const bool expanded = !sec.folded || sec.inlineSearchOpen || !searchBox_.getText().trim().isEmpty();
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(12.0f);
    g.drawText(expanded ? juce::String::charToString(0x25BE) : juce::String::charToString(0x25B8),
               row.chevronBounds, juce::Justification::centred, false);

    const auto artRect = juce::Rectangle<float>(static_cast<float>(row.chevronBounds.getRight()) + 2.0f,
                                                r.getY() + 5.0f, 34.0f, 34.0f);
    drawCollectionArtwork(g, artRect, sec, resolveCoverImage(sec));

    // Magnifier icon on right side
    const auto magR = row.magnifierBounds.toFloat().reduced(5.0f, 6.0f);
    g.setColour(sec.inlineSearchOpen ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    g.drawEllipse(magR.getX() + 1.0f, magR.getY() + 1.0f, 9.5f, 9.5f, 1.5f);
    g.drawLine(magR.getX() + 9.0f, magR.getY() + 9.0f, magR.getRight() - 1.0f, magR.getBottom() - 1.0f, 1.7f);

    // Count pill + Title (using zero-overlap right-to-left budget)
    const juce::String countText = juce::String(sec.visibleCards.size());
    const int pillW = std::max(24, countText.length() * 8 + 10);
    const auto pillR = juce::Rectangle<int>(row.magnifierBounds.getX() - pillW - 4, row.bounds.getY() + 12, pillW, 18);
    g.setColour(juce::Colour(sec.accentColorArgb).withAlpha(0.18f));
    g.fillRoundedRectangle(pillR.toFloat(), 4.0f);
    g.setColour(juce::Colour(sec.accentColorArgb).brighter(0.25f));
    g.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    g.drawText(countText, pillR, juce::Justification::centred, false);

    const int textLeft = static_cast<int>(artRect.getRight()) + 8;
    const int textW = std::max(24, pillR.getX() - textLeft - 4);
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(sec.title, textLeft, row.bounds.getY() + 6, textW, 17, juce::Justification::centredLeft, true);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(9.5f);
    g.drawText(sec.subtitle, textLeft, row.bounds.getY() + 23, textW, 14, juce::Justification::centredLeft, true);
}

void ModulesDrawerComponent::drawModuleCardRow(juce::Graphics& g, const DisplayRow& row, bool isHovered, bool isSelected, bool isFocused)
{
    const auto& card = sections_[row.sectionIndex].visibleCards[row.cardIndex];
    const auto r = row.bounds.toFloat();
    g.setColour(isSelected ? theme::live(ThemeToken::Hover).brighter(0.08f)
                           : (isHovered ? theme::live(ThemeToken::Hover) : theme::live(ThemeToken::NodeBody)));
    g.fillRoundedRectangle(r, 5.0f);

    const auto borderCol = isSelected ? theme::live(ThemeToken::MainAccent)
                                      : (isFocused ? theme::live(ThemeToken::MainAccent).withAlpha(0.75f)
                                                   : theme::live(ThemeToken::Borders));
    g.setColour(borderCol);
    g.drawRoundedRectangle(r, 5.0f, (isSelected || isFocused) ? 1.5f : 1.0f);

    const float artSize = std::clamp(r.getHeight() - 8.0f, 18.0f, 52.0f);
    const auto artBox = juce::Rectangle<float>(r.getX() + 5.0f, r.getCentreY() - artSize * 0.5f, artSize, artSize);
    drawMiniatureModuleGlyph(g, artBox, card);

    const bool fav = prefs_.isFavorite(card.id);
    g.setColour(fav ? theme::live(ThemeToken::WireCv) : theme::live(ThemeToken::SecondaryText).withAlpha(0.55f));
    g.setFont(12.5f);
    g.drawText(fav ? juce::String::charToString(0x2605) : juce::String::charToString(0x2606),
               row.starBounds, juce::Justification::centred, false);

    // Non-overlapping right-aligned badges: RACK / SUB + HP
    std::vector<int> badgeWidths;
    if (card.isRackReady || card.kind == model::ModuleItemKind::Subgraph)
        badgeWidths.push_back(card.kind == model::ModuleItemKind::Subgraph ? 30 : 34);
    if (row.bounds.getWidth() >= 210)
        badgeWidths.push_back(32);

    std::vector<juce::Rectangle<int>> badgeRects;
    const auto hdrZone = juce::Rectangle<int>(
        static_cast<int>(artBox.getRight()) + 4, row.bounds.getY(),
        std::max(30, row.starBounds.getX() - static_cast<int>(artBox.getRight()) - 4), 22);
    const int titleRight = LayoutMetrics::layoutRightAlignedBadges(hdrZone, badgeWidths, badgeRects);

    size_t bIdx = 0;
    if ((card.isRackReady || card.kind == model::ModuleItemKind::Subgraph) && bIdx < badgeRects.size()) {
        const auto br = badgeRects[bIdx++];
        const bool isSub = (card.kind == model::ModuleItemKind::Subgraph);
        g.setColour(juce::Colour(isSub ? 0xfff59e0bu : 0xff22d3eeu).withAlpha(0.20f));
        g.fillRoundedRectangle(br.toFloat(), 3.0f);
        g.setColour(juce::Colour(isSub ? 0xfff59e0bu : 0xff22d3eeu).brighter(0.2f));
        g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
        g.drawText(isSub ? "SUB" : "RACK", br, juce::Justification::centred, false);
    }
    if (bIdx < badgeRects.size()) {
        const auto br = badgeRects[bIdx++];
        g.setColour(theme::live(ThemeToken::Background).withAlpha(0.75f));
        g.fillRoundedRectangle(br.toFloat(), 3.0f);
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(8.5f);
        g.drawText(juce::String(card.widthHp) + "HP", br, juce::Justification::centred, false);
    }

    const int titleX = static_cast<int>(artBox.getRight()) + 7;
    const int titleW = std::max(32, titleRight - titleX - 4);
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(juce::FontOptions(cardHeightPx_ >= 44 ? 11.5f : 10.5f, juce::Font::bold));
    g.drawText(card.name, titleX, row.bounds.getY() + 3, titleW, 16, juce::Justification::centredLeft, true);

    if (cardHeightPx_ >= 44) {
        const int descW = std::max(32, row.starBounds.getX() - titleX - 4);
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(9.5f);
        g.drawText(card.description, titleX, row.bounds.getY() + 20, descW, row.bounds.getHeight() - 24,
                   juce::Justification::topLeft, true);
    }
}

void ModulesDrawerComponent::handleRowMouseDown(const DisplayRow& row, const juce::MouseEvent& e)
{
    if (row.kind == DisplayRowKind::CollectionHeader) {
        if (row.magnifierBounds.contains(e.position.toInt())) {
            const auto& sec = sections_[row.sectionIndex];
            setInlineSearchOpen(row.sectionIndex, !sec.inlineSearchOpen);
            return;
        }
        toggleCollectionFold(row.sectionIndex);
        return;
    }

    if (row.kind != DisplayRowKind::ModuleCard)
        return;

    const auto& sec = sections_[row.sectionIndex];
    if (row.cardIndex >= sec.visibleCards.size())
        return;
    const auto card = sec.visibleCards[row.cardIndex];

    if (row.starBounds.contains(e.position.toInt())) {
        prefs_.toggleFavorite(card.id);
        prefs_.save();
        rebuildVisibleDisplayRows();
        return;
    }

    selectCard(card);
    if (e.mods.isPopupMenu())
        showCardContextMenu(card, e.getScreenPosition());
}

void ModulesDrawerComponent::handleRowMouseDoubleClick(const DisplayRow& row)
{
    if (row.kind != DisplayRowKind::ModuleCard)
        return;
    const auto& sec = sections_[row.sectionIndex];
    if (row.cardIndex >= sec.visibleCards.size())
        return;
    const auto& card = sec.visibleCards[row.cardIndex];

    if (card.isFactory && onInsertFactoryModule)
        onInsertFactoryModule(card.id);
    else if (card.kind == model::ModuleItemKind::Subgraph && onImportSubgraph)
        onImportSubgraph(card.sourcePath);
    else if (!card.isFactory && onInsertPackagedModule)
        onInsertPackagedModule(card.sourcePath, card.id);
}

void ModulesDrawerComponent::handleRowMouseDrag(const DisplayRow& row, const juce::MouseEvent&)
{
    if (row.kind != DisplayRowKind::ModuleCard)
        return;
    const auto& sec = sections_[row.sectionIndex];
    if (row.cardIndex >= sec.visibleCards.size())
        return;
    const auto& card = sec.visibleCards[row.cardIndex];

    auto* dnd = juce::DragAndDropContainer::findParentDragContainerFor(this);
    if (dnd == nullptr)
        return;

    juce::String payload;
    if (card.isFactory)
        payload = "plugit-factory-mod:" + juce::String(card.id);
    else if (card.kind == model::ModuleItemKind::Subgraph)
        payload = "plugit-subgraph:" + juce::String(card.sourcePath.string());
    else if (!card.sourcePath.empty() && toLowerSafe(card.sourcePath.extension().string()) == ".plugmodpack")
        payload = "plugit-mod:" + juce::String(card.sourcePath.string()) + "#" + juce::String(card.id);
    else
        payload = "plugit-mod:" + juce::String(card.sourcePath.string());

    dragStartedForPress_ = true;
    dnd->startDragging(payload, cardsCanvas_.get());
}

void ModulesDrawerComponent::selectCard(const ModuleCardEntry& entry)
{
    selectedCardId_ = entry.id;
    rebuildMorphPresetList(&entry);
    cardsCanvas_->repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

bool ModulesDrawerComponent::keyPressed(const juce::KeyPress& key)
{
    if (displayRows_.empty())
        return false;

    if (key == juce::KeyPress::downKey) {
        focusedRowIdx_ = std::min(static_cast<int>(displayRows_.size()) - 1, focusedRowIdx_ + 1);
        cardsCanvas_->repaint();
        return true;
    }
    if (key == juce::KeyPress::upKey) {
        focusedRowIdx_ = std::max(0, focusedRowIdx_ - 1);
        cardsCanvas_->repaint();
        return true;
    }
    if (key == juce::KeyPress::rightKey || key == juce::KeyPress::leftKey) {
        if (focusedRowIdx_ >= 0 && static_cast<size_t>(focusedRowIdx_) < displayRows_.size()) {
            const auto& row = displayRows_[static_cast<size_t>(focusedRowIdx_)];
            const bool wantFolded = (key == juce::KeyPress::leftKey);
            if (sections_[row.sectionIndex].folded != wantFolded)
                toggleCollectionFold(row.sectionIndex);
            return true;
        }
    }
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey) {
        if (focusedRowIdx_ >= 0 && static_cast<size_t>(focusedRowIdx_) < displayRows_.size()) {
            const auto& row = displayRows_[static_cast<size_t>(focusedRowIdx_)];
            if (row.kind == DisplayRowKind::CollectionHeader)
                toggleCollectionFold(row.sectionIndex);
            else if (row.kind == DisplayRowKind::ModuleCard)
                handleRowMouseDoubleClick(row);
            return true;
        }
    }
    return false;
}

} // namespace plugit::editor
