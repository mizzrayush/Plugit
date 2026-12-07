#include "plugit/model/AssistEngine.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

namespace {

std::string toLowerSurg(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (char c : sv)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

bool hasAny(const std::string& lc, std::initializer_list<const char*> kws)
{
    for (const char* k : kws) {
        if (lc.find(k) != std::string::npos)
            return true;
    }
    return false;
}

std::string mapFxStageRealType(std::string_view stage)
{
    if (stage == "Filter")           return "flt.moog_ladder_nl";
    if (stage == "Drive")            return "fx.tape_sat";
    if (stage == "Bitcrush")         return "fx.bitcrusher_pro";
    if (stage == "Fold")             return "fx.wavefolder_pro";
    if (stage == "Transient Shaper") return "fx.transient_shaper";
    if (stage == "Compressor")       return "fx.compressor";
    if (stage == "OTT")              return "fx.ott_multiband";
    if (stage == "Chorus")           return "fx.chorus";
    if (stage == "Unison")           return "fx.comb_chorus";
    if (stage == "Flanger")          return "fx.flanger";
    if (stage == "Phaser")           return "fx.phaser";
    if (stage == "Tremolo")          return "fx.tremolo";
    if (stage == "Vibrato")          return "fx.phaser_allpass";
    if (stage == "Wow & Flutter")    return "fx.tape_damage";
    if (stage == "Tape Damage")      return "fx.tape_damage";
    if (stage == "Pitch Shift")      return "fx.freq_shifter";
    if (stage == "Echo")             return "fx.delay";
    if (stage == "Two Reverbs")      return "fx.fdn_reverb";
    if (stage == "Stereo Width")     return "fx.stereo_enhancer";
    if (stage == "Limiter")          return "sys.safety_limiter";
    return "fx.chorus";
}

bool parseTrailingNumber(const std::string& lc, std::string_view prefix, float& outVal)
{
    const size_t pos = lc.find(prefix);
    if (pos == std::string::npos)
        return false;
    size_t idx = pos + prefix.size();
    while (idx < lc.size() && (lc[idx] == ' ' || lc[idx] == '=' || lc[idx] == ':'))
        ++idx;
    if (idx >= lc.size() || !std::isdigit(static_cast<unsigned char>(lc[idx])))
        return false;
    outVal = static_cast<float>(std::atof(lc.c_str() + idx));
    return true;
}

template <typename Fn>
void visitAllNodesMut(PatchDocument& doc, const nodes::NodeRegistry& reg, Fn&& fn)
{
    std::vector<uint64_t> ids;
    ids.reserve(doc.nodes().size());
    for (const auto& n : doc.nodes())
        ids.push_back(n.id);
    for (uint64_t id : ids) {
        if (auto* nm = doc.findNode(id)) {
            fn(doc, *nm, reg);
            if (nm->subgraph)
                visitAllNodesMut(*nm->subgraph, reg, fn);
        }
    }
}

void scaleParamAll(
    PatchDocument& doc,
    const nodes::NodeRegistry& reg,
    std::string_view typePrefix,
    std::string_view paramName,
    float mulFactor,
    float addDelta,
    std::vector<std::string>& log,
    std::string_view desc)
{
    bool touched = false;
    visitAllNodesMut(doc, reg, [&](PatchDocument& d, NodeModel& n, const nodes::NodeRegistry&) {
        if (n.typeId.rfind(typePrefix, 0) != 0)
            return;
        if (n.isParamLocked(std::string(paramName)))
            return;
        const auto it = n.params.find(std::string(paramName));
        if (it == n.params.end())
            return;
        const float nextVal = it->second * mulFactor + addDelta;
        if (d.setNodeParam(n.id, std::string(paramName), nextVal, false))
            touched = true;
    });
    if (touched)
        log.push_back(std::string(desc));
}

} // namespace

bool AssistEngine::applySurgicalDelta(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& /*options*/,
    const nodes::NodeRegistry& registry,
    std::vector<std::string>& outActions)
{
    const std::string lc = toLowerSurg(intent.rawPrompt);
    const size_t beforeLog = outActions.size();

    // 1. Parameter Nudges (cutoff, release, attack, drive, mix, tempo, voices, mono/poly)
    if (hasAny(lc, {"brighter", "open filter", "more cutoff", "raise cutoff"}))
        scaleParamAll(doc, registry, "flt.", "cutoffHz", 1.45f, 450.0f, outActions, "Brightened filter cutoff (+45%)");
    if (hasAny(lc, {"darker", "warmer", "less cutoff", "close filter", "mellow"}))
        scaleParamAll(doc, registry, "flt.", "cutoffHz", 0.65f, -150.0f, outActions, "Warmed/darkened filter cutoff (-35%)");
    if (hasAny(lc, {"longer release", "more release", "sustain tail"}))
        scaleParamAll(doc, registry, "mod.adsr", "release", 1.65f, 0.2f, outActions, "Extended ADSR release tail");
    if (hasAny(lc, {"faster attack", "snappier", "punchier"}))
        scaleParamAll(doc, registry, "mod.adsr", "attack", 0.35f, 0.0f, outActions, "Tightened ADSR attack transient");
    if (hasAny(lc, {"more drive", "heavier drive", "saturate more"}))
        scaleParamAll(doc, registry, "fx.", "drive", 1.35f, 0.5f, outActions, "Boosted saturation drive");
    if (hasAny(lc, {"more reverb", "wetter", "more delay", "more echo"}))
        scaleParamAll(doc, registry, "fx.", "mix", 1.25f, 0.12f, outActions, "Increased wet FX mix");
    if (hasAny(lc, {"drier", "less reverb", "less delay"}))
        scaleParamAll(doc, registry, "fx.", "mix", 0.65f, -0.08f, outActions, "Reduced wet FX mix");

    float num = 0.0f;
    if (parseTrailingNumber(lc, "bpm", num)) {
        const float bpm = std::clamp(num, 20.0f, 300.0f);
        visitAllNodesMut(doc, registry, [&](PatchDocument& d, NodeModel& n, const nodes::NodeRegistry&) {
            if (n.typeId == "seq.master_clock")
                d.setNodeParam(n.id, "bpmOrRatio", bpm, false);
            else if (n.typeId == "data.metro")
                d.setNodeParam(n.id, "rateHz", std::clamp(bpm / 60.0f, 0.25f, 32.0f), false);
            else if (n.typeId == "seq.step_seq16" || n.typeId == "seq.step_seq32")
                d.setNodeParam(n.id, "rateDiv", std::clamp(bpm / 30.0f, 1.0f, 16.0f), false);
        });
        outActions.push_back("Updated clock / sequencer BPM");
    }
    if (parseTrailingNumber(lc, "voices", num) || hasAny(lc, {"make it mono", "monophonic"})) {
        const bool toMono = hasAny(lc, {"make it mono", "monophonic"}) || (num > 0.5f && num < 1.5f);
        const float targetV = toMono ? 1.0f : std::clamp(num, 2.0f, 32.0f);
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "mod.poly_module" && !n.isParamLocked("voices")) {
                doc.setNodeParam(n.id, "voices", targetV, false);
                outActions.push_back(toMono ? "Switched Poly Module to Mono (1 voice)" : ("Set polyphony to " + std::to_string(static_cast<int>(targetV)) + " voices"));
            }
        }
    }

    // 2. Filter or Oscillator Swap-in-Place (preserving exact X/Y & cables!)
    std::string targetFilter;
    if (hasAny(lc, {"swap filter", "change filter", "replace filter"})) {
        if (hasAny(lc, {"korg", "ms20", "ms-20"}))       targetFilter = "flt.korg35_ms20";
        else if (hasAny(lc, {"diode", "303", "acid"})) targetFilter = "flt.diode_ladder";
        else if (hasAny(lc, {"moog", "ladder"}))       targetFilter = "flt.moog_ladder_nl";
        else if (hasAny(lc, {"sem", "oberheim"}))      targetFilter = "flt.oberheim_sem";
        else                                            targetFilter = "flt.svf";
    }
    if (!targetFilter.empty() && registry.find(targetFilter)) {
        visitAllNodesMut(doc, registry, [&](PatchDocument& d, NodeModel& n, const nodes::NodeRegistry& r) {
            if (n.typeId.rfind("flt.", 0) == 0 && n.typeId != targetFilter) {
                d.swapNodePreserveCables(n.id, r, targetFilter, false);
                outActions.push_back("Swapped filter in-place to " + targetFilter);
            }
        });
    }

    std::string targetOsc;
    if (hasAny(lc, {"swap osc", "change osc", "replace osc"})) {
        if (hasAny(lc, {"fm"}))            targetOsc = "osc.fm2";
        else if (hasAny(lc, {"supersaw"})) targetOsc = "osc.supersaw";
        else if (hasAny(lc, {"wavetable"}))targetOsc = "osc.wavetable";
        else if (hasAny(lc, {"sub"}))      targetOsc = "osc.basic";
    }
    if (!targetOsc.empty() && registry.find(targetOsc)) {
        visitAllNodesMut(doc, registry, [&](PatchDocument& d, NodeModel& n, const nodes::NodeRegistry& r) {
            if (n.typeId.rfind("osc.", 0) == 0 && n.typeId != targetOsc && n.typeId != "osc.sub") {
                d.swapNodePreserveCables(n.id, r, targetOsc, false);
                outActions.push_back("Swapped oscillator in-place to " + targetOsc);
            }
        });
    }

    // 3. Remove or Bypass existing FX nodes by keyword ("remove chorus", "bypass delay")
    const bool asksRemove = hasAny(lc, {"remove ", "delete "});
    const bool asksBypass = hasAny(lc, {"bypass ", "mute "});
    if (asksRemove || asksBypass) {
        std::vector<uint64_t> matchedIds;
        for (const auto& n : doc.nodes()) {
            const std::string tLow = toLowerSurg(n.typeId);
            const std::string lLow = toLowerSurg(n.label);
            if ((hasAny(lc, {"chorus"}) && (tLow.find("chorus") != std::string::npos || lLow.find("chorus") != std::string::npos))
                || (hasAny(lc, {"delay", "echo"}) && (tLow.find("delay") != std::string::npos || lLow.find("delay") != std::string::npos))
                || (hasAny(lc, {"reverb", "shimmer"}) && (tLow.find("reverb") != std::string::npos || tLow.find("fdn") != std::string::npos))
                || (hasAny(lc, {"drive", "tape", "sat"}) && (tLow.find("sat") != std::string::npos || tLow.find("waveshaper") != std::string::npos))) {
                matchedIds.push_back(n.id);
            }
        }
        for (uint64_t rid : matchedIds) {
            if (asksBypass) {
                if (auto* nm = doc.findNode(rid)) {
                    nm->bypassed = true;
                    outActions.push_back("Bypassed node " + nm->typeId);
                }
            } else {
                // Reconnect upstream -> downstream audio before removing node cleanly!
                uint64_t upL = 0, upR = 0, dnL = 0, dnR = 0;
                for (const auto& c : doc.cables()) {
                    if (c.dstNodeId == rid && c.signalType == core::SignalType::Audio) {
                        if (upL == 0) upL = c.srcNodeId;
                        else upR = c.srcNodeId;
                    }
                    if (c.srcNodeId == rid && c.signalType == core::SignalType::Audio) {
                        if (dnL == 0) dnL = c.dstNodeId;
                        else dnR = c.dstNodeId;
                    }
                }
                if (upL != 0 && dnL != 0)
                    detail::connectAudioPair(doc, registry, upL, dnL);
                if (upR != 0 && dnR != 0 && upR != upL && dnR != dnL)
                    detail::connectNodes(doc, registry, upR, "", core::SignalType::Audio, dnR, "", 0, 1);
                doc.removeNode(rid, false);
                outActions.push_back("Removed node preserving stereo downstream audio flow");
            }
        }
    }

    // 4. Add requested FX stages inline before core.audio_out without moving existing nodes!
    if (hasAny(lc, {"add ", "insert ", "with ", "put "}) && !intent.requestedFxStages.empty()) {
        float maxX = 120.0f, maxY = 120.0f;
        detail::computeMaxNodeExtents(doc, maxX, maxY);
        uint64_t outId = 0;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "core.audio_out") { outId = n.id; break; }
        }
        uint64_t feedSrc = 0;
        if (outId != 0) {
            for (const auto& c : doc.cables()) {
                if (c.dstNodeId == outId && c.signalType == core::SignalType::Audio) {
                    feedSrc = c.srcNodeId;
                    break;
                }
            }
        }
        for (const auto& stName : intent.requestedFxStages) {
            std::string tId = mapFxStageRealType(stName);
            if (tId == "fx.fdn_reverb" && lc.find("shimmer") != std::string::npos)
                tId = "fx.shimmer_fdn";
            const uint64_t fxId = doc.addNode(registry, tId, maxX, 140.0f, false);
            if (fxId != 0 && feedSrc != 0 && outId != 0) {
                std::vector<uint64_t> oldCables;
                for (const auto& c : doc.cables()) {
                    if (c.dstNodeId == outId && c.srcNodeId == feedSrc && c.signalType == core::SignalType::Audio)
                        oldCables.push_back(c.id);
                }
                for (uint64_t cid : oldCables)
                    doc.removeCable(cid, false);
                detail::connectAudioPair(doc, registry, feedSrc, fxId);
                detail::connectAudioPair(doc, registry, fxId, outId);
                feedSrc = fxId;
                maxX += 190.0f;
                outActions.push_back("Inserted " + tId + " before Master Audio Out");
            }
        }
    }

    // 5. Add LFO -> filter modulation / AutoPlay clock / ShaderOrb / States / Subgraph wrap
    if (hasAny(lc, {"add lfo", "connect lfo", "wire lfo"})) {
        visitAllNodesMut(doc, registry, [&](PatchDocument& d, NodeModel& n, const nodes::NodeRegistry& r) {
            if (n.typeId.rfind("flt.", 0) == 0) {
                const uint64_t lfoId = d.addNode(r, "mod.lfo", n.x, n.y + 180.0f, false);
                d.setNodeParam(lfoId, "rateHz", 1.4f, false);
                d.setNodeParam(lfoId, "depth", 0.32f, false);
                if (detail::connectNodes(d, r, lfoId, "out", core::SignalType::CV, n.id, "cutoffCv"))
                    outActions.push_back("Wired mod.lfo -> filter cutoffCv");
            }
        });
    }

    if (hasAny(lc, {"autoplay", "add seq", "add sequencer"})) {
        uint64_t polyDst = 0;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "mod.poly_module") { polyDst = n.id; break; }
        }
        if (polyDst != 0 && registry.find("seq.master_clock") != nullptr) {
            const uint64_t clkId = doc.addNode(registry, "seq.master_clock", 30.0f, 300.0f, false);
            doc.setNodeParam(clkId, "bpmOrRatio", 118.0f, false);
            const uint64_t seqId = doc.addNode(registry, "seq.step_seq16", 190.0f, 300.0f, false);
            detail::connectNodes(doc, registry, clkId, "trigOut", core::SignalType::CV, seqId, "clockIn");
            detail::connectNodes(doc, registry, seqId, "midiOut", core::SignalType::Midi, polyDst, "midiIn");
            outActions.push_back("Added clocked 16-step AutoPlay sequencer");
        }
    }

    // 6. Expose matching parameters to DAW Automation ("expose cutoff", "expose mix", etc.)
    if (!intent.exposeDawTargets.empty() || hasAny(lc, {"expose "})) {
        std::unordered_set<int32_t> usedSlots;
        for (const auto& w : doc.scene().widgets)
            if (w.binding.dawSlotIndex >= 0) usedSlots.insert(w.binding.dawSlotIndex);
        auto nextSlot = [&]() -> int32_t {
            for (int32_t s = 0; s < 128; ++s)
                if (!usedSlots.contains(s)) { usedSlots.insert(s); return s; }
            return -1;
        };
        std::vector<std::string> targets = intent.exposeDawTargets;
        if (targets.empty()) targets.push_back("cutoff");
        for (const auto& kw : targets) {
            const std::string kwL = toLowerSurg(kw);
            bool foundBound = false;
            for (auto& w : doc.scene().widgets) {
                if (w.kind == SceneWidgetKind::RotaryKnob || w.kind == SceneWidgetKind::VerticalSlider) {
                    if (toLowerSurg(w.label).find(kwL) != std::string::npos
                        || toLowerSurg(w.binding.targetParamName).find(kwL) != std::string::npos) {
                        if (w.binding.dawSlotIndex < 0) w.binding.dawSlotIndex = nextSlot();
                        outActions.push_back("Exposed '" + w.label + "' on DAW slot " + std::to_string(w.binding.dawSlotIndex));
                        foundBound = true;
                        break;
                    }
                }
            }
            if (!foundBound) {
                visitAllNodesMut(doc, registry, [&](PatchDocument& d, NodeModel& n, const nodes::NodeRegistry& r) {
                    if (foundBound) return;
                    const auto* meta = r.find(n.typeId);
                    if (!meta) return;
                    for (const auto& pd : meta->parameters) {
                        if (toLowerSurg(pd.id).find(kwL) != std::string::npos || toLowerSurg(pd.displayName).find(kwL) != std::string::npos) {
                            const int32_t sl = nextSlot();
                            const float cur = n.params.contains(pd.id) ? n.params.at(pd.id) : pd.defaultValue;
                            doc.addSceneWidget(detail::makePanelKnob(
                                doc.allocateId(), pd.displayName,
                                24.0f + static_cast<float>(doc.scene().widgets.size() % 6) * 86.0f,
                                std::max(58.0f, doc.scene().height - 230.0f),
                                doc.scene().accentColor, doc.scene().backgroundColor, 0xffe6edf3u,
                                n.id, r, n.typeId, pd.id, cur, sl), false);
                            outActions.push_back("Exposed " + n.typeId + "." + std::string(pd.id) + " to DAW slot " + std::to_string(sl));
                            foundBound = true;
                            return;
                        }
                    }
                });
            }
        }
    }

    if (hasAny(lc, {"shader orb", "add orb"})) {
        SceneWidgetModel orb;
        orb.id = doc.allocateId();
        orb.kind = SceneWidgetKind::ShaderOrb;
        orb.label = "Live Orb";
        orb.x = 580.0f;
        orb.y = 236.0f;
        orb.w = 132.0f;
        orb.h = 132.0f;
        orb.accentColor = doc.scene().accentColor;
        orb.bgColor = doc.scene().backgroundColor;
        orb.binding.dawSlotIndex = -1;
        doc.addSceneWidget(std::move(orb), false);
        outActions.push_back("Added ShaderOrb visualizer widget");
    }

    if (hasAny(lc, {"add states", "capture states"})) {
        doc.captureStatesSnapshot("State A", false);
        doc.captureStatesSnapshot("State B", false);
        outActions.push_back("Captured Front Panel States");
    }

    return outActions.size() > beforeLog;
}

} // namespace plugit::model
