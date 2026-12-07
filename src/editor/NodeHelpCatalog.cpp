#include "plugit/editor/NodeHelpCatalog.h"
#include "plugit/editor/NodeHelpCatalog6B.h"

namespace plugit::editor {

juce::File NodeHelpCatalog::findHelpAssetsDir()
{
    const auto cwdHelp = juce::File::getCurrentWorkingDirectory().getChildFile("assets").getChildFile("help");
    if (cwdHelp.isDirectory()) return cwdHelp;
    const auto exeDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
    for (int up = 0; up < 6; ++up) {
        juce::File probe = exeDir;
        for (int k = 0; k < up; ++k) probe = probe.getParentDirectory();
        const auto cand = probe.getChildFile("assets").getChildFile("help");
        if (cand.isDirectory()) return cand;
    }
    return cwdHelp;
}

NodeHelpLesson NodeHelpCatalog::buildPlayableHelpPatch(
    const std::string& typeId,
    const nodes::NodeRegistry& registry,
    model::PatchDocument& outDoc)
{
    NodeHelpLesson lesson;
    lesson.typeId = typeId;
    outDoc.clear(false);

    const auto* meta = registry.find(typeId);
    const std::string disp = meta ? meta->displayName : typeId;
    const std::string cat = meta ? meta->category : "DSP";
    lesson.summary = disp + " (" + cat + ") — live playable tutorial patch. Inspect pins, adjust controls, audition C3, or Copy/Insert directly into your workspace.";

    // 1. Check for authored .plugit asset in assets/help/<typeId>.plugit
    const auto helpFile = findHelpAssetsDir().getChildFile(juce::String(typeId) + ".plugit");
    if (helpFile.existsAsFile() && outDoc.loadFromFile(helpFile.getFullPathName().toStdString(), registry)) {
        lesson.loadedFromDiskAsset = true;
        lesson.numberedSteps = {
            "1. Loaded authored playable help patch from assets/help/" + typeId + ".plugit.",
            "2. Press 'Audition C3' or tweak parameters directly on the live graph canvas.",
            "3. Select any node and press Ctrl+C or click 'Insert Node into Patch' to copy into your project."
        };
    }

    // 2. Synthesize intelligent signal-matched playable tutorial patch if no authored .plugit asset exists
    if (!lesson.loadedFromDiskAsset) {
    auto temp = registry.create(typeId);
    bool hasAudioIn = false, hasAudioOut = false;
    bool hasCvIn = false, hasCvOut = false;
    bool hasMidiIn = false, hasMidiOut = false;
    uint32_t firstAudioIn = 0, firstAudioOut = 0;
    uint32_t firstCvIn = 0, firstCvOut = 0;
    uint32_t firstMidiIn = 0, firstMidiOut = 0;

    if (temp) {
        uint32_t inIdx = 0, outIdx = 0;
        for (const auto& p : temp->getPorts()) {
            if (!p.isOutput) {
                if (p.type == core::SignalType::Audio && !hasAudioIn) { hasAudioIn = true; firstAudioIn = inIdx; }
                if (p.type == core::SignalType::CV && !hasCvIn) { hasCvIn = true; firstCvIn = inIdx; }
                if (p.type == core::SignalType::Midi && !hasMidiIn) { hasMidiIn = true; firstMidiIn = inIdx; }
                ++inIdx;
            } else {
                if (p.type == core::SignalType::Audio && !hasAudioOut) { hasAudioOut = true; firstAudioOut = outIdx; }
                if (p.type == core::SignalType::CV && !hasCvOut) { hasCvOut = true; firstCvOut = outIdx; }
                if (p.type == core::SignalType::Midi && !hasMidiOut) { hasMidiOut = true; firstMidiOut = outIdx; }
                ++outIdx;
            }
        }
    }

    const uint64_t targetId = outDoc.addNode(registry, typeId, 280.0f, 110.0f, false);
    const uint64_t outId = outDoc.addNode(registry, "core.audio_out", 560.0f, 110.0f, false);

    if (hasAudioIn && hasAudioOut) {
        const uint64_t oscId = outDoc.addNode(registry, "osc.basic", 30.0f, 110.0f, false);
        outDoc.setNodeParam(oscId, "waveform", 2.0f, false);
        outDoc.setNodeParam(oscId, "freqHz", 220.0f, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, targetId, firstAudioIn, false);
        outDoc.addCable(core::SignalType::Audio, targetId, firstAudioOut, outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, targetId, firstAudioOut, outId, 1, false);
        lesson.numberedSteps = {
            "1. Source Oscillator (220 Hz Saw) feeds audio into " + disp + ".",
            "2. Adjust " + disp + " parameters live to hear tone/modulation response.",
            "3. Processed audio routes directly to Master Audio Out & real-time scope."
        };
    } else if (!hasAudioIn && hasAudioOut) {
        if (hasMidiIn) {
            const uint64_t midiId = outDoc.addNode(registry, "core.midi_in", 30.0f, 110.0f, false);
            outDoc.addCable(core::SignalType::Midi, midiId, 0, targetId, firstMidiIn, false);
        } else if (hasCvIn) {
            const uint64_t lfoId = outDoc.addNode(registry, "mod.lfo", 30.0f, 110.0f, false);
            outDoc.addCable(core::SignalType::CV, lfoId, 0, targetId, firstCvIn, false);
        }
        outDoc.addCable(core::SignalType::Audio, targetId, firstAudioOut, outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, targetId, firstAudioOut, outId, 1, false);
        lesson.numberedSteps = {
            "1. " + disp + " generates audio directly into Master Audio Out.",
            "2. Click 'Audition C3' to trigger notes or modulate pitch/timbre.",
            "3. Click 'Insert Node into Patch' or copy from this canvas into your own graph."
        };
    } else if (hasCvOut) {
        const uint64_t oscId = outDoc.addNode(registry, "osc.basic", 280.0f, 260.0f, false);
        const uint64_t fltId = outDoc.addNode(registry, "flt.svf", 430.0f, 220.0f, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, fltId, 0, false);
        outDoc.addCable(core::SignalType::CV, targetId, firstCvOut, fltId, 1, false);
        outDoc.addCable(core::SignalType::Audio, fltId, 0, outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, fltId, 0, outId, 1, false);
        lesson.numberedSteps = {
            "1. " + disp + " outputs live CV routed to SVF Filter cutoff modulation.",
            "2. Audition C3 to hear the live CV modulation shaping the Saw oscillator.",
            "3. Hover pins to inspect live CV values or insert into your patch."
        };
    } else if (hasMidiIn || hasMidiOut) {
        const uint64_t midiId = outDoc.addNode(registry, "core.midi_in", 30.0f, 110.0f, false);
        const uint64_t cvId = outDoc.addNode(registry, "midi.note_to_cv", 420.0f, 230.0f, false);
        const uint64_t oscId = outDoc.addNode(registry, "osc.basic", 420.0f, 110.0f, false);
        if (hasMidiIn) outDoc.addCable(core::SignalType::Midi, midiId, 0, targetId, firstMidiIn, false);
        if (hasMidiOut) outDoc.addCable(core::SignalType::Midi, targetId, firstMidiOut, cvId, 0, false);
        outDoc.addCable(core::SignalType::CV, cvId, 0, oscId, 0, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, outId, 1, false);
        lesson.numberedSteps = {
            "1. MIDI In sends C3 audition notes into " + disp + ".",
            "2. Transformed MIDI drives Note-to-CV -> Oscillator -> Audio Out.",
            "3. Experiment with parameters and copy directly to your patch."
        };
    } else {
        const uint64_t oscId = outDoc.addNode(registry, "osc.basic", 30.0f, 110.0f, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, outId, 0, false);
        outDoc.addCable(core::SignalType::Audio, oscId, 0, outId, 1, false);
        lesson.numberedSteps = {
            "1. Inspect " + disp + " ports and parameter descriptors on the interactive canvas.",
            "2. Click 'Audition C3' for reference output or 'Insert Node into Patch' to add it."
        };
    }

    model::GraphGroupFrame frame;
    frame.title = "Tutorial: " + disp;
    frame.x = 12.0f; frame.y = 56.0f; frame.w = 740.0f; frame.h = 310.0f;
    frame.accentColor = 0xff22d3eeu;
    outDoc.addGroupFrame(std::move(frame), false);
    }

    if (const auto* doc6b = findNodeHelpDoc6B(typeId)) {
        lesson.summary = disp + " (" + cat + ") — " + std::string(doc6b->summary);
        std::vector<std::string> curated;
        for (const char* st : doc6b->steps) {
            if (st && st[0] != '\0') curated.emplace_back(st);
        }
        if (!curated.empty()) lesson.numberedSteps = std::move(curated);
    }
    return lesson;
}

} // namespace plugit::editor
