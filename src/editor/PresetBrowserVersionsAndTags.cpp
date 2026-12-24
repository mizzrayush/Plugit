#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include "plugit/model/PatchVersioning.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace plugit::editor {

void PresetBrowserComponent::setActiveTagFilters(std::vector<std::string> tags)
{
    activeTags_ = std::move(tags);
    tagsBtn_.setButtonText(activeTags_.empty()
        ? "Tags"
        : ("Tags (" + juce::String(static_cast<int>(activeTags_.size())) + ")"));
    refilter();
}

void PresetBrowserComponent::showTagsFilterMenu()
{
    std::set<std::string> allTags = {"Analog", "Bass", "Pad", "Lead", "Pluck", "Keys", "FX", "Ambient", "Warm", "Bright", "Aggressive", "Lo-Fi"};
    for (const auto& r : allRows_) {
        if (!r.category.empty() && r.category != "Sample")
            allTags.insert(r.category);
        if (prefs_) {
            if (const auto it = prefs_->presetCustomTags.find(r.idOrPath); it != prefs_->presetCustomTags.end()) {
                for (const auto& t : it->second) allTags.insert(t);
            }
        }
    }

    juce::PopupMenu m;
    m.addItem(1, "Clear All Tag Filters", !activeTags_.empty());
    m.addSeparator();
    std::vector<std::string> list(allTags.begin(), allTags.end());
    for (size_t i = 0; i < list.size(); ++i) {
        const bool checked = std::find(activeTags_.begin(), activeTags_.end(), list[i]) != activeTags_.end();
        m.addItem(static_cast<int>(i) + 10, list[i], true, checked);
    }

    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&tagsBtn_), [safeThis, list](int res) {
        if (!safeThis || res <= 0) return;
        if (res == 1) {
            safeThis->setActiveTagFilters({});
            return;
        }
        const size_t idx = static_cast<size_t>(res - 10);
        if (idx >= list.size()) return;
        auto next = safeThis->activeTags_;
        const auto it = std::find(next.begin(), next.end(), list[idx]);
        if (it != next.end()) next.erase(it);
        else next.push_back(list[idx]);
        safeThis->setActiveTagFilters(std::move(next));
    });
}

void PresetBrowserComponent::showVersionsMenu()
{
    std::string projSlug;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        projSlug = processor_.patchDocument().name();
    }
    const auto libRoot = std::filesystem::path(StudioPreferences::libraryRootDir().getFullPathName().toStdString());
    const auto versions = model::PatchVersioning::listVersions(libRoot, projSlug);

    juce::PopupMenu m;
    m.addItem(1, "Save Named Snapshot...");
    m.addSeparator();
    if (versions.empty()) {
        m.addItem(2, "(No snapshots saved yet)", false, false);
    } else {
        for (size_t i = 0; i < std::min<size_t>(versions.size(), 20); ++i) {
            const auto& v = versions[i];
            const juce::String title = (v.isNamedBookmark && !v.label.empty())
                ? ("[Snap] " + juce::String(v.label))
                : juce::String(v.filename);
            m.addItem(static_cast<int>(i) + 100, "Restore: " + title);
        }
    }

    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&versionsBtn_), [safeThis, libRoot, versions](int res) {
        if (!safeThis || res <= 0) return;
        if (res == 1) {
            auto* aw = new juce::AlertWindow("Save Version Snapshot", "Milestone name (e.g. v1_bass):", juce::AlertWindow::NoIcon);
            aw->addTextEditor("label", "v1_milestone", "Label:");
            aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
            aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
            aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, libRoot](int btn) {
                std::unique_ptr<juce::AlertWindow> holder(aw);
                if (!safeThis || btn != 1) return;
                const auto lbl = aw->getTextEditorContents("label").trim().toStdString();
                if (lbl.empty()) return;
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                (void)model::PatchVersioning::saveVersionSnapshot(libRoot, safeThis->processor_.patchDocument(), lbl, true);
            }), false);
            return;
        }
        const size_t idx = static_cast<size_t>(res - 100);
        if (idx < versions.size()) {
            bool ok = false;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                ok = model::PatchVersioning::restoreVersion(
                    std::filesystem::path(versions[idx].fullPath),
                    libRoot,
                    safeThis->processor_.patchDocument(),
                    safeThis->processor_.registry());
            }
            if (ok) {
                safeThis->processor_.recompileGraph();
                if (safeThis->onPresetLoaded) safeThis->onPresetLoaded();
            }
        }
    });
}

bool PresetBrowserComponent::renderPresetPreviewWav(
    const nodes::NodeRegistry& registry,
    const model::PatchDocument& doc,
    const juce::File& outWavFile,
    double sampleRateHz)
{
    model::PatchDocument clone;
    std::string err;
    if (!clone.fromJson(doc.toJson(), registry, &err))
        return false;
    const double sr = std::max(8000.0, sampleRateHz);
    auto compiled = clone.compile(sr, 64, registry, false);
    if (!compiled.tape)
        return false;

    const int numFrames = static_cast<int>(std::min(sr * 1.2, 48000.0));
    juce::AudioBuffer<float> buf(2, numFrames);
    buf.clear();

    std::array<core::MidiEvent, 3> chord{{{0x90, 60, 100, 0}, {0x90, 64, 96, 0}, {0x90, 67, 98, 0}}};
    std::array<core::MidiEvent, 3> chordOff{{{0x80, 60, 0, 0}, {0x80, 64, 0, 0}, {0x80, 67, 0, 0}}};
    std::array<core::MidiEvent, 32> midiOut{};
    uint32_t midiOutCount = 0;
    alignas(16) std::array<float, 64> inL{}, inR{}, outL{}, outR{};
    float peak = 0.0f;

    for (int off = 0; off < numFrames; off += 64) {
        const size_t n = static_cast<size_t>(std::min(64, numFrames - off));
        outL.fill(0.0f); outR.fill(0.0f);
        core::ProcessContext ctx{};
        ctx.sampleRate = sr;
        ctx.numSamples = n;
        ctx.samplePosition = static_cast<size_t>(off);
        ctx.isPlaying = true;
        ctx.bpm = 120.0;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioIn[0] = inL.data();
        ctx.hostAudioIn[1] = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        ctx.hostAudioOut[0] = outL.data();
        ctx.hostAudioOut[1] = outR.data();
        ctx.hostNumAudioInChannels = 2;
        ctx.hostNumAudioOutChannels = 2;
        midiOutCount = 0;
        ctx.hostMidiOutBuffer = midiOut.data();
        ctx.hostMidiOutCount = &midiOutCount;
        ctx.hostMidiOutCapacity = static_cast<uint32_t>(midiOut.size());
        if (off == 0) ctx.hostMidiIn = chord;
        else if (off >= numFrames / 2 && off < numFrames / 2 + 64) ctx.hostMidiIn = chordOff;
        compiled.tape->executeSubBlock(ctx);
        for (size_t i = 0; i < n; ++i) {
            const float l = std::isfinite(outL[i]) ? std::clamp(outL[i], -1.0f, 1.0f) : 0.0f;
            const float r = std::isfinite(outR[i]) ? std::clamp(outR[i], -1.0f, 1.0f) : 0.0f;
            buf.setSample(0, off + static_cast<int>(i), l);
            buf.setSample(1, off + static_cast<int>(i), r);
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
        }
    }

    if (peak > 1.0e-5f) {
        const float norm = std::min(4.0f, 0.85f / peak);
        buf.applyGain(norm);
    }

    outWavFile.getParentDirectory().createDirectory();
    if (outWavFile.existsAsFile()) outWavFile.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> fos(outWavFile.createOutputStream());
    if (!fos) return false;
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wav.createWriterFor(fos.get(), sr, 2, 16, {}, 0));
    if (!writer) return false;
    fos.release();
    return writer->writeFromAudioSampleBuffer(buf, 0, numFrames);
}

} // namespace plugit::editor
