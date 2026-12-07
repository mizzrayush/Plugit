#include "plugit/model/AssistEngine.h"
#include "plugit/model/StyleProfile.h"
#include <algorithm>
#include <cctype>
#include <sstream>

namespace plugit::model {

namespace {

std::string toLowerAscii(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (char c : sv)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

bool containsAny(const std::string& hay, std::initializer_list<const char*> needles)
{
    for (const char* n : needles) {
        if (hay.find(n) != std::string::npos)
            return true;
    }
    return false;
}

void pushUnique(std::vector<std::string>& v, const std::string& s)
{
    if (std::find(v.begin(), v.end(), s) == v.end())
        v.push_back(s);
}

} // namespace

AssistParsedIntent AssistEngine::parsePrompt(std::string_view prompt, const PatchDocument* existingDoc)
{
    AssistParsedIntent intent;
    intent.rawPrompt = std::string(prompt);
    const std::string lc = toLowerAscii(prompt);
    const bool docHasNodes = (existingDoc != nullptr && !existingDoc->nodes().empty());

    // 1. Color keyword extraction directly from natural language ("deep emerald hardware panel", etc.)
    struct ColorHint { const char* word; uint32_t bg; uint32_t acc; };
    static constexpr ColorHint kHints[] = {
        {"emerald",  0xff061510u, 0xff10b981u},
        {"amber",    0xff17110bu, 0xfff59e0bu},
        {"gold",     0xff16130cu, 0xffd8b65au},
        {"navy",     0xff0a1222u, 0xff38bdf8u},
        {"cobalt",   0xff0c1528u, 0xff2563ebu},
        {"rose",     0xff190c14u, 0xfff43f5eu},
        {"crimson",  0xff1a0a0cu, 0xffef4444u},
        {"violet",   0xff130d20u, 0xffa78bfau},
        {"cream",    0xffeef2f6u, 0xffd97706u},
        {"light",    0xffe8eef5u, 0xff0284c7u},
        {"white",    0xfff1f5f9u, 0xff0284c7u},
        {"obsidian", 0xff080c12u, 0xff22d3eeu}
    };
    for (const auto& h : kHints) {
        if (lc.find(h.word) != std::string::npos) {
            intent.requestedPanelBgArgb = h.bg;
            intent.requestedAccentArgb = h.acc;
            intent.hasRequestedColors = true;
            break;
        }
    }

    // Also inspect literal #RRGGBB tokens in prompt
    for (size_t i = 0; i + 6 < lc.size(); ++i) {
        if (lc[i] == '#') {
            uint32_t col = 0;
            if (StyleProfileParser::tryParseColorHexOrName(std::string_view(lc).substr(i, 7), col)) {
                intent.requestedAccentArgb = col;
                if (!intent.hasRequestedColors)
                    intent.requestedPanelBgArgb = 0xff0e141cu;
                intent.hasRequestedColors = true;
                break;
            }
        }
    }

    // 2. Action intent classification
    const bool asksRestyle = containsAny(lc, {"restyle", "re-style", "theme ", "skin ", "recolor", "colour palette"});
    const bool asksValidate = containsAny(lc, {"validate", "fix broken", "doctor", "repair", "check patch"});
    const bool asksDatitDsp = containsAny(lc, {"datit", "bytecode dsp", "custom dsp", "onepole", "wavefolder code", "karplus waveguide", "barberpole"});
    const bool asksExplicitStageOrGame = containsAny(lc, {"3d world", "3d scene", "orbits", "pendulum", "pong", "arcade", "2d game", "shader stage", "quickjs"});
    const bool asksScene = asksExplicitStageOrGame || containsAny(lc, {"game", "particle", "shader orb", "glsl"});
    const bool asksFxOnly = !containsAny(lc, {"synth", "keys", "pad", "bass", "lead", "pluck", "bell", "fm", "supersaw", "wavetable", "additive", "organ"})
                         && containsAny(lc, {"fx", "effect", "reverb", "delay", "echo", "tape", "chorus", "flanger", "phaser", "crunch", "compressor", "ott", "wash", "mastering"});
    const bool asksSurgicalEdit = docHasNodes && containsAny(lc, {
        "add ", "replace ", "remove ", "delete ", "bypass ", "insert ", "swap ", "change osc", "change filter",
        "wire ", "connect ", "expose ", "brighter", "darker", "warmer", "more ", "less ", "longer ", "shorter ",
        "faster ", "slower ", "wrap fx", "autoplay", "set bpm", "set voices", "make it mono", "this project", "current patch", "existing"});

    if (asksValidate)
        intent.action = AssistActionIntent::ValidateAndRepair;
    else if (asksRestyle && (docHasNodes || containsAny(lc, {"open project", "panel", "this project", "knob", "component"}))) {
        intent.action = AssistActionIntent::RestylePanel;
        intent.restyleWholeProject = containsAny(lc, {"open project", "whole project", "restyle this"});
        if (containsAny(lc, {"knob", "dial"}))           intent.restyleTargetComponent = "knob";
        else if (containsAny(lc, {"slider", "fader"}))   intent.restyleTargetComponent = "slider";
        else if (containsAny(lc, {"meter", "vu"}))       intent.restyleTargetComponent = "meter";
        else if (containsAny(lc, {"display", "scope", "orb", "envelope"})) intent.restyleTargetComponent = "display";
        else if (containsAny(lc, {"plate", "shape"}))    intent.restyleTargetComponent = "plate";
        else if (containsAny(lc, {"keyboard", "keys"}))  intent.restyleTargetComponent = "keyboard";
    } else if (asksSurgicalEdit)
        intent.action = AssistActionIntent::SurgicalEdit;
    else if (asksDatitDsp) {
        intent.action = AssistActionIntent::CreateDatitDsp;
        intent.datitCustomVm = containsAny(lc, {"datit.vm", "custom datit", "custom dsp", "code", "onepole", "script"});
        intent.datitIsFx = asksFxOnly;
    } else if (asksExplicitStageOrGame || (asksScene && !containsAny(lc, {"synth", "keys", "pad", "bass"})))
        intent.action = AssistActionIntent::SceneOrGame;
    else if (asksFxOnly)
        intent.action = AssistActionIntent::CreateFxChain;
    else
        intent.action = AssistActionIntent::CreateInstrument;

    // 3. Parse 7 Synthesis Topologies & 6 Voice Shapes
    if (containsAny(lc, {"fm", "dx", "metallic", "tine"}))         intent.synthTopology = "FM";
    else if (containsAny(lc, {"supersaw", "trance", "unison"}))   intent.synthTopology = "Supersaw";
    else if (containsAny(lc, {"wavetable", "morph", "etable"}))   intent.synthTopology = "Wavetable";
    else if (containsAny(lc, {"additive", "partials", "choir"}))  intent.synthTopology = "Additive";
    else if (containsAny(lc, {"west coast", "buchla", "fold", "lpg", "pluck"})) intent.synthTopology = "West Coast";
    else if (containsAny(lc, {"formant", "vocal", "vowel"}))      intent.synthTopology = "Formant";
    else                                                           intent.synthTopology = "Subtractive";

    if (containsAny(lc, {"bell", "chime", "glock"}))              intent.voiceShape = "Bell";
    else if (containsAny(lc, {"pluck", "harp", "kalimba"}))       intent.voiceShape = "Pluck";
    else if (containsAny(lc, {"pad", "wash", "ambient", "drone"})) intent.voiceShape = "Pad";
    else if (containsAny(lc, {"bass", "sub", "acid", "303"}))     intent.voiceShape = "Bass";
    else if (containsAny(lc, {"lead", "solo", "brass"}))          intent.voiceShape = "Lead";
    else                                                           intent.voiceShape = "Keys";

    // 4. Parse 8 FX Archetypes + 20 Combinable FX Stages
    if (containsAny(lc, {"dub echo", "dub delay"}))               intent.fxArchetype = "Dub Echo";
    else if (containsAny(lc, {"lo-fi", "lofi", "tape"}))          intent.fxArchetype = "Lo-Fi Tape";
    else if (containsAny(lc, {"dream wash", "shimmer"}))          intent.fxArchetype = "Dream Wash";
    else if (containsAny(lc, {"wide chorus", "ensemble"}))        intent.fxArchetype = "Wide Chorus";
    else if (containsAny(lc, {"jet flanger", "flanger"}))         intent.fxArchetype = "Jet Flanger";
    else if (containsAny(lc, {"crunch", "bitcrush", "fuzz"}))     intent.fxArchetype = "Crunch";
    else if (containsAny(lc, {"glue", "mastering"}))              intent.fxArchetype = "Glue";
    else if (containsAny(lc, {"tremolo"}))                        intent.fxArchetype = "Tremolo Pan";

    struct FxMap { const char* kw; const char* stage; };
    static constexpr FxMap kStageMap[] = {
        {"filter", "Filter"}, {"ladder", "Filter"}, {"diode", "Filter"},
        {"drive", "Drive"}, {"sat", "Drive"}, {"warm", "Drive"},
        {"crush", "Bitcrush"}, {"lo-fi", "Bitcrush"}, {"lofi", "Bitcrush"},
        {"fold", "Fold"}, {"transient", "Transient Shaper"},
        {"comp", "Compressor"}, {"ott", "OTT"}, {"chorus", "Chorus"},
        {"unison", "Unison"}, {"flanger", "Flanger"}, {"phaser", "Phaser"},
        {"tremolo", "Tremolo"}, {"vibrato", "Vibrato"}, {"wow", "Wow & Flutter"},
        {"flutter", "Wow & Flutter"}, {"tape", "Tape Damage"}, {"pitch", "Pitch Shift"},
        {"echo", "Echo"}, {"delay", "Echo"}, {"reverb", "Two Reverbs"},
        {"hall", "Two Reverbs"}, {"plate", "Two Reverbs"}, {"shimmer", "Two Reverbs"},
        {"wide", "Stereo Width"}, {"width", "Stereo Width"}, {"limiter", "Limiter"}
    };
    for (const auto& sm : kStageMap) {
        if (lc.find(sm.kw) != std::string::npos)
            pushUnique(intent.requestedFxStages, sm.stage);
    }

    // 5. Polyphony, Clock/AutoPlay, Scene Shaders, States, DAW Expose Targets & Title
    intent.mono = containsAny(lc, {"mono ", "monophonic", "acid bass", "303 bass"});
    uint32_t parsedVoices = 8u;
    if (intent.mono) {
        parsedVoices = 1u;
    } else {
        for (std::string_view marker : {" voices", " voice", "-voice", "v "}) {
            const size_t mp = lc.find(marker);
            if (mp != std::string::npos && mp > 0) {
                size_t s = mp;
                while (s > 0 && std::isdigit(static_cast<unsigned char>(lc[s - 1]))) --s;
                if (s < mp) {
                    const int n = std::atoi(lc.substr(s, mp - s).c_str());
                    if (n >= 2 && n <= 32) {
                        parsedVoices = static_cast<uint32_t>(n);
                        break;
                    }
                }
            }
        }
    }
    intent.voices = parsedVoices;
    for (std::string_view tgt : {"cutoff", "resonance", "drive", "mix", "feedback", "decay", "attack", "release", "rate", "depth"}) {
        const std::string phrase = "expose " + std::string(tgt);
        if (lc.find(phrase) != std::string::npos || (lc.find("expose ") != std::string::npos && lc.find(tgt) != std::string::npos))
            pushUnique(intent.exposeDawTargets, std::string(tgt));
    }
    intent.autoPlayClock = containsAny(lc, {"autoplay", "auto-play", "self-playing", "arpeggiator", "seq", "generative"});
    intent.wantSceneShaderOr3D = asksScene || containsAny(lc, {"shader", "orb", "visualizer", "3d"});
    intent.wantStates = containsAny(lc, {"states", "morph", "scenes"});
    intent.targetFxSubgraph = containsAny(lc, {"wrap fx", "subgraph"});

    if (intent.action == AssistActionIntent::CreateFxChain)
        intent.normalizedTitle = intent.fxArchetype.empty() ? "Studio Custom FX" : intent.fxArchetype;
    else if (intent.action == AssistActionIntent::CreateDatitDsp)
        intent.normalizedTitle = intent.datitCustomVm ? "Datit VM Custom DSP" : "Datit Library DSP";
    else if (intent.action == AssistActionIntent::SceneOrGame)
        intent.normalizedTitle = containsAny(lc, {"2d", "pong", "arcade", "game"}) ? "QuickJS Arcade Synth" : "Orbits 3D Shader Stage";
    else
        intent.normalizedTitle = intent.voiceShape + " · " + intent.synthTopology;

    return intent;
}

const std::vector<std::pair<std::string, std::string>>& AssistEngine::examplePrompts()
{
    static const std::vector<std::pair<std::string, std::string>> kPrompts = {
        {"Warm Tape Keys", "Build a warm tape lo-fi keys synth with deep emerald hardware panel"},
        {"DX Shimmer Bell", "Create an 8-voice FM glassy bell synth with shimmer reverb and states"},
        {"Acid 303 Bass", "Build a monophonic subtractive 303 bass with overdrive and diode ladder filter"},
        {"Dub Echo Rack", "Create a dub echo stereo fx chain with tape delay and wrap fx in subgraph"},
        {"Datit Wavefolder", "Create a custom datit.vm wavefolder drive stereo fx rack with oscilloscope"},
        {"Datit Diode Synth", "Build an 8-voice datit diode ladder synth with warm amber panel"},
        {"Orbits 3D Stage", "Create a 3D physics orbits shader stage synth with interactive visual orb"},
        {"2D Arcade Game", "Create a 2D arcade pong quickjs script game synth"},
        {"Surgical Brighten", "Make cutoff brighter, longer release, and add chorus to current patch"},
        {"Restyle Amber", "Restyle this open project in #F59E0B amber"}
    };
    return kPrompts;
}

} // namespace plugit::model
