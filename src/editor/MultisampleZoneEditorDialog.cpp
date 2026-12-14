#include "plugit/editor/MultisampleZoneEditorDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/core/dsp/SamplePackArchive.h"
#include "plugit/core/dsp/SfzParser.h"
#include "plugit/nodes/MultisamplerNode.h"
#include <algorithm>
#include <fstream>

namespace plugit::editor {

MultisampleZoneEditorDialog::MultisampleZoneEditorDialog(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    headerLbl_.setText("Multisampler Zone Mapping Editor (Key x Velocity)", juce::dontSendNotification);
    headerLbl_.setFont(juce::FontOptions(15.0f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(headerLbl_);

    statusLbl_.setFont(juce::FontOptions(11.5f));
    statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(statusLbl_);

    auto setupBtn = [this](juce::TextButton& b, const char* title, const char* desc) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e293b));
        b.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        StudioAccessibility::configureButton(b, title, desc);
        addAndMakeVisible(b);
    };

    setupBtn(closeBtn_, "Close Zone Editor", "Return to patch canvas");
    setupBtn(addWavBtn_, "Add WAV Samples", "Add audio file(s) as mapped regions");
    setupBtn(autoMapBtn_, "Auto-Map Tokens", "Infer key/velocity/RR from filenames");
    setupBtn(splitKeyBtn_, "Split Region By Key", "Split selected zone across key midpoint");
    setupBtn(splitVelBtn_, "Split Region By Velocity", "Split selected zone across velocity midpoint");
    setupBtn(importSfzBtn_, "Import SFZ", "Load .sfz instrument mapping");
    setupBtn(exportSfzBtn_, "Export SFZ", "Save .sfz mapping file");
    setupBtn(packBtn_, "Pack Archive", "Package into checksummed .plugsamplepack");

    closeBtn_.onClick = [this]() { if (onClose) onClose(); };
    autoMapBtn_.onClick = [this]() { autoMapFilenameTokens(); };
    splitKeyBtn_.onClick = [this]() {
        if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(bank_.regions.size())) {
            const auto& r = bank_.regions[static_cast<size_t>(selectedIndex_)];
            splitSelectedRegionByKey((r.lokey + r.hikey) / 2);
        }
    };
    splitVelBtn_.onClick = [this]() {
        if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(bank_.regions.size())) {
            const auto& r = bank_.regions[static_cast<size_t>(selectedIndex_)];
            splitSelectedRegionByVel((r.lovel + r.hivel) / 2);
        }
    };
    addWavBtn_.onClick = [this]() {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Add Sample(s)", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.wav;*.aif;*.flac");
        juce::Component::SafePointer<MultisampleZoneEditorDialog> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (!f.existsAsFile()) return;
                int rk = 60, vlo = 0, vhi = 127, rr = 1;
                (void)core::dsp::parseFilenameKeyVelocity(f.getFileName().toStdString(), rk, vlo, vhi, rr);
                safeThis->createRegionForTest(f.getFullPathName().toStdString(), rk, rk, rk, vlo, vhi);
            });
    };
    importSfzBtn_.onClick = [this]() {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Import SFZ", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.sfz");
        juce::Component::SafePointer<MultisampleZoneEditorDialog> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (f.existsAsFile()) {
                    std::string err;
                    safeThis->importSfzFromFile(std::filesystem::path(f.getFullPathName().toStdString()), &err);
                }
            });
    };
    exportSfzBtn_.onClick = [this]() {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Export SFZ", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.sfz");
        juce::Component::SafePointer<MultisampleZoneEditorDialog> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (f != juce::File{}) {
                    std::string err;
                    safeThis->exportSfzToFile(std::filesystem::path(f.getFullPathName().toStdString()), &err);
                }
            });
    };
    packBtn_.onClick = [this]() {
        chooser_ = std::make_unique<juce::FileChooser>(
            "Export .plugsamplepack", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.plugsamplepack");
        juce::Component::SafePointer<MultisampleZoneEditorDialog> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (f != juce::File{}) {
                    std::string err;
                    safeThis->packSamplePackToFile(std::filesystem::path(f.getFullPathName().toStdString()), &err);
                }
            });
    };

    auto setupField = [this](juce::Label& lbl, juce::TextEditor& ed, const char* name) {
        lbl.setFont(juce::FontOptions(11.0f));
        lbl.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(lbl);

        ed.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
        ed.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
        ed.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
        ed.onReturnKey = [this]() { applyInspectorFields(); };
        ed.onFocusLost = [this]() { applyInspectorFields(); };
        StudioAccessibility::configureControlMetadata(ed, name, name, true);
        addAndMakeVisible(ed);
    };
    setupField(loKeyLbl_, loKeyEdit_, "Zone Low Key");
    setupField(hiKeyLbl_, hiKeyEdit_, "Zone High Key");
    setupField(rootLbl_, rootEdit_, "Zone Root Key");
    setupField(loVelLbl_, loVelEdit_, "Zone Low Velocity");
    setupField(hiVelLbl_, hiVelEdit_, "Zone High Velocity");

    pullFromNode();
}

void MultisampleZoneEditorDialog::pullFromNode()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    if (const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
        if (const auto* ms = dynamic_cast<const nodes::MultisamplerNode*>(nm->processor.get())) {
            const auto snap = ms->snapshot();
            bank_ = snap.model;
            if (bank_.bankName.empty())
                bank_.bankName = nm->label;
            selectedIndex_ = bank_.regions.empty() ? -1 : 0;
        }
    }
    syncInspectorFields();
    statusLbl_.setText("Regions: " + juce::String(static_cast<int>(bank_.regions.size())), juce::dontSendNotification);
}

void MultisampleZoneEditorDialog::pushToNode()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
            if (auto* ms = dynamic_cast<nodes::MultisamplerNode*>(nm->processor.get())) {
                std::string err;
                (void)ms->applyAuthoredBank(bank_, &err);
                if (!nm->state.is_object())
                    nm->state = nlohmann::json::object();
                const auto sfzStr = bank_.exportToSfz();
                nm->state["sfzText"] = sfzStr;
                nm->state["source"] = "sfz:" + sfzStr;
            }
        }
    }
    statusLbl_.setText("Regions: " + juce::String(static_cast<int>(bank_.regions.size())), juce::dontSendNotification);
    if (onBankApplied)
        onBankApplied();
    repaint();
}

void MultisampleZoneEditorDialog::syncInspectorFields()
{
    if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(bank_.regions.size())) {
        const auto& r = bank_.regions[static_cast<size_t>(selectedIndex_)];
        loKeyEdit_.setText(juce::String(r.lokey), juce::dontSendNotification);
        hiKeyEdit_.setText(juce::String(r.hikey), juce::dontSendNotification);
        rootEdit_.setText(juce::String(r.pitchKeycenter), juce::dontSendNotification);
        loVelEdit_.setText(juce::String(r.lovel), juce::dontSendNotification);
        hiVelEdit_.setText(juce::String(r.hivel), juce::dontSendNotification);
    } else {
        loKeyEdit_.clear();
        hiKeyEdit_.clear();
        rootEdit_.clear();
        loVelEdit_.clear();
        hiVelEdit_.clear();
    }
}

void MultisampleZoneEditorDialog::applyInspectorFields()
{
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(bank_.regions.size()))
        return;
    auto& r = bank_.regions[static_cast<size_t>(selectedIndex_)];
    r.lokey = std::clamp(loKeyEdit_.getText().getIntValue(), 0, 127);
    r.hikey = std::clamp(hiKeyEdit_.getText().getIntValue(), r.lokey, 127);
    r.pitchKeycenter = std::clamp(rootEdit_.getText().getIntValue(), 0, 127);
    r.lovel = std::clamp(loVelEdit_.getText().getIntValue(), 0, 127);
    r.hivel = std::clamp(hiVelEdit_.getText().getIntValue(), r.lovel, 127);
    pushToNode();
}

void MultisampleZoneEditorDialog::createRegionForTest(
    const std::string& samplePath, int loKey, int hiKey, int rootKey, int loVel, int hiVel)
{
    core::dsp::MultisampleRegion r;
    r.id = static_cast<uint32_t>(bank_.regions.size() + 1);
    r.samplePath = samplePath;
    r.resolvedPath = samplePath;
    r.lokey = std::clamp(loKey, 0, 127);
    r.hikey = std::clamp(hiKey, r.lokey, 127);
    r.pitchKeycenter = std::clamp(rootKey, 0, 127);
    r.lovel = std::clamp(loVel, 0, 127);
    r.hivel = std::clamp(hiVel, r.lovel, 127);
    bank_.regions.push_back(std::move(r));
    selectedIndex_ = static_cast<int>(bank_.regions.size()) - 1;
    syncInspectorFields();
    pushToNode();
}

bool MultisampleZoneEditorDialog::splitSelectedRegionByKey(int splitKey)
{
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(bank_.regions.size()))
        return false;
    auto orig = bank_.regions[static_cast<size_t>(selectedIndex_)];
    if (splitKey <= orig.lokey || splitKey > orig.hikey)
        return false;
    auto right = orig;
    orig.hikey = splitKey - 1;
    right.lokey = splitKey;
    right.id = static_cast<uint32_t>(bank_.regions.size() + 1);
    bank_.regions[static_cast<size_t>(selectedIndex_)] = orig;
    bank_.regions.push_back(std::move(right));
    syncInspectorFields();
    pushToNode();
    return true;
}

bool MultisampleZoneEditorDialog::splitSelectedRegionByVel(int splitVel)
{
    if (selectedIndex_ < 0 || selectedIndex_ >= static_cast<int>(bank_.regions.size()))
        return false;
    auto orig = bank_.regions[static_cast<size_t>(selectedIndex_)];
    if (splitVel <= orig.lovel || splitVel > orig.hivel)
        return false;
    auto top = orig;
    orig.hivel = splitVel - 1;
    top.lovel = splitVel;
    top.id = static_cast<uint32_t>(bank_.regions.size() + 1);
    bank_.regions[static_cast<size_t>(selectedIndex_)] = orig;
    bank_.regions.push_back(std::move(top));
    syncInspectorFields();
    pushToNode();
    return true;
}

void MultisampleZoneEditorDialog::autoMapFilenameTokens()
{
    for (auto& r : bank_.regions) {
        int rk = r.pitchKeycenter, vlo = r.lovel, vhi = r.hivel, rr = r.seqPosition;
        if (core::dsp::parseFilenameKeyVelocity(r.samplePath, rk, vlo, vhi, rr)) {
            r.pitchKeycenter = rk;
            r.lokey = rk;
            r.hikey = rk;
            r.lovel = vlo;
            r.hivel = vhi;
            if (rr > 1)
                r.seqPosition = rr;
        }
    }
    syncInspectorFields();
    pushToNode();
}

bool MultisampleZoneEditorDialog::exportSfzToFile(const std::filesystem::path& outPath, std::string* errOut) const
{
    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Cannot open SFZ output file";
        return false;
    }
    ofs << bank_.exportToSfz();
    return ofs.good();
}

bool MultisampleZoneEditorDialog::importSfzFromFile(const std::filesystem::path& sfzPath, std::string* errOut)
{
    const auto res = core::dsp::SfzParser::parseFile(sfzPath);
    if (!res.success) {
        if (errOut)
            *errOut = res.diagnostics.empty() ? "Failed to import SFZ" : res.diagnostics.front().message;
        return false;
    }
    bank_ = res.bank;
    selectedIndex_ = bank_.regions.empty() ? -1 : 0;
    syncInspectorFields();
    pushToNode();
    return true;
}

bool MultisampleZoneEditorDialog::packSamplePackToFile(const std::filesystem::path& packPath, std::string* errOut) const
{
    return core::dsp::SamplePackArchive::packFromBank(bank_, packPath, errOut);
}

bool MultisampleZoneEditorDialog::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files) {
        const auto ext = juce::File(f).getFileExtension().toLowerCase();
        if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac" || ext == ".sfz")
            return true;
    }
    return false;
}

void MultisampleZoneEditorDialog::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (files.isEmpty()) return;
    const juce::File jf(files[0]);
    if (jf.getFileExtension().equalsIgnoreCase(".sfz")) {
        std::string err;
        importSfzFromFile(std::filesystem::path(jf.getFullPathName().toStdString()), &err);
        return;
    }
    int key = 60, vel = 127;
    if (gridBounds_.contains(x, y)) {
        const float kx = static_cast<float>(x - gridBounds_.getX()) / std::max(1.0f, static_cast<float>(gridBounds_.getWidth()));
        const float vy = 1.0f - static_cast<float>(y - gridBounds_.getY()) / std::max(1.0f, static_cast<float>(gridBounds_.getHeight()));
        key = std::clamp(static_cast<int>(std::lround(kx * 127.0f)), 0, 127);
        vel = std::clamp(static_cast<int>(std::lround(vy * 127.0f)), 1, 127);
    } else {
        int vlo = 0, vhi = 127, rr = 1;
        (void)core::dsp::parseFilenameKeyVelocity(jf.getFileName().toStdString(), key, vlo, vhi, rr);
        vel = vhi;
    }
    createRegionForTest(jf.getFullPathName().toStdString(), key, key, key, 0, vel);
}

void MultisampleZoneEditorDialog::mouseDown(const juce::MouseEvent& e)
{
    if (!gridBounds_.contains(e.getPosition()))
        return;
    const float kx = static_cast<float>(e.x - gridBounds_.getX()) / std::max(1.0f, static_cast<float>(gridBounds_.getWidth()));
    const float vy = 1.0f - static_cast<float>(e.y - gridBounds_.getY()) / std::max(1.0f, static_cast<float>(gridBounds_.getHeight()));
    const int k = std::clamp(static_cast<int>(std::lround(kx * 127.0f)), 0, 127);
    const int v = std::clamp(static_cast<int>(std::lround(vy * 127.0f)), 0, 127);
    for (int i = static_cast<int>(bank_.regions.size()) - 1; i >= 0; --i) {
        const auto& r = bank_.regions[static_cast<size_t>(i)];
        if (k >= r.lokey && k <= r.hikey && v >= r.lovel && v <= r.hivel) {
            selectedIndex_ = i;
            syncInspectorFields();
            repaint();
            return;
        }
    }
}

void MultisampleZoneEditorDialog::resized()
{
    const int cw = std::clamp(getWidth() - 40, 560, 860);
    const int ch = std::clamp(getHeight() - 40, 420, 620);
    cardBounds_ = getLocalBounds().withSizeKeepingCentre(cw, ch);
    auto r = cardBounds_.reduced(16, 14);

    auto topRow = r.removeFromTop(28);
    closeBtn_.setBounds(topRow.removeFromRight(68));
    topRow.removeFromRight(8);
    statusLbl_.setBounds(topRow.removeFromRight(110));
    headerLbl_.setBounds(topRow);
    r.removeFromTop(8);

    auto toolRow = r.removeFromTop(26);
    const int bw = std::max(54, (toolRow.getWidth() - 6 * 6) / 7);
    auto placeBtn = [&](juce::TextButton& b) {
        b.setBounds(toolRow.removeFromLeft(bw));
        toolRow.removeFromLeft(6);
    };
    placeBtn(addWavBtn_);
    placeBtn(autoMapBtn_);
    placeBtn(splitKeyBtn_);
    placeBtn(splitVelBtn_);
    placeBtn(importSfzBtn_);
    placeBtn(exportSfzBtn_);
    packBtn_.setBounds(toolRow);
    r.removeFromTop(8);

    auto inspRow = r.removeFromBottom(26);
    const int pairW = std::max(80, inspRow.getWidth() / 5);
    auto placeInsp = [&](juce::Label& l, juce::TextEditor& ed) {
        auto seg = inspRow.removeFromLeft(pairW);
        l.setBounds(seg.removeFromLeft(44));
        ed.setBounds(seg.reduced(2, 0));
    };
    placeInsp(loKeyLbl_, loKeyEdit_);
    placeInsp(hiKeyLbl_, hiKeyEdit_);
    placeInsp(rootLbl_, rootEdit_);
    placeInsp(loVelLbl_, loVelEdit_);
    placeInsp(hiVelLbl_, hiVelEdit_);

    r.removeFromBottom(8);
    gridBounds_ = r;
}

void MultisampleZoneEditorDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc8090c10));
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(cardBounds_.toFloat(), 10.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(cardBounds_.toFloat(), 10.0f, 1.5f);

    if (gridBounds_.isEmpty())
        return;

    const auto gb = gridBounds_.toFloat();
    g.setColour(juce::Colour(0xff0b1220));
    g.fillRoundedRectangle(gb, 6.0f);
    g.setColour(juce::Colour(0xff1e293b));
    g.drawRoundedRectangle(gb, 6.0f, 1.0f);

    // Draw octave verticals
    g.setColour(juce::Colour(0x28475569));
    for (int oct = 1; oct <= 10; ++oct) {
        const float x = gb.getX() + gb.getWidth() * (static_cast<float>(oct * 12) / 127.0f);
        g.drawVerticalLine(static_cast<int>(x), gb.getY(), gb.getBottom());
    }

    // Draw mapped regions (Key x Velocity)
    for (size_t i = 0; i < bank_.regions.size(); ++i) {
        const auto& r = bank_.regions[i];
        const float x0 = gb.getX() + gb.getWidth() * (static_cast<float>(r.lokey) / 127.0f);
        const float x1 = gb.getX() + gb.getWidth() * (static_cast<float>(r.hikey + 1) / 128.0f);
        const float yBottom = gb.getBottom() - gb.getHeight() * (static_cast<float>(r.lovel) / 127.0f);
        const float yTop = gb.getBottom() - gb.getHeight() * (static_cast<float>(r.hivel + 1) / 128.0f);
        const juce::Rectangle<float> zr(x0, yTop, std::max(6.0f, x1 - x0), std::max(6.0f, yBottom - yTop));
        const bool sel = (static_cast<int>(i) == selectedIndex_);
        g.setColour(sel ? juce::Colour(0x9938bdf8) : juce::Colour(0x5522d3ee));
        g.fillRoundedRectangle(zr, 3.0f);
        g.setColour(sel ? juce::Colour(0xfffef08a) : juce::Colour(0xff38bdf8));
        g.drawRoundedRectangle(zr, 3.0f, sel ? 1.5f : 1.0f);
    }
}

bool MultisampleZoneEditorDialog::hasAnyChildOverlap() const noexcept
{
    for (int i = 0; i < getNumChildComponents(); ++i) {
        const auto* a = getChildComponent(i);
        if (!a || !a->isVisible()) continue;
        for (int j = i + 1; j < getNumChildComponents(); ++j) {
            const auto* b = getChildComponent(j);
            if (!b || !b->isVisible()) continue;
            if (a->getBounds().intersects(b->getBounds()))
                return true;
        }
    }
    return false;
}

} // namespace plugit::editor
