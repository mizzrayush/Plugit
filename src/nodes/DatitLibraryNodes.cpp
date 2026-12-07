#include "plugit/nodes/DatitLibraryNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <unordered_map>

namespace plugit::nodes {

namespace {

constexpr std::array<core::PortDescriptor, 6> kLibPorts = {{
    {"inL",  core::SignalType::Audio, false},
    {"inR",  core::SignalType::Audio, false},
    {"cv1",  core::SignalType::CV,    false},
    {"cv2",  core::SignalType::CV,    false},
    {"outL", core::SignalType::Audio, true},
    {"outR", core::SignalType::Audio, true},
}};

struct SemanticMeta { const char* name; const char* unit; };

SemanticMeta lookupSemanticParam(std::string_view typeId, size_t idx, const core::datit::CompiledParamDesc& p) noexcept
{
    struct Entry { const char* id; size_t idx; const char* name; const char* unit; };
    static constexpr Entry kTable[] = {
        {"datit.diode_ladder", 0, "Cutoff", "Hz"}, {"datit.diode_ladder", 1, "Resonance", ""}, {"datit.diode_ladder", 2, "Drive", ""},
        {"datit.sallen_key_lpf", 0, "Cutoff", "Hz"}, {"datit.sallen_key_lpf", 1, "Resonance", ""},
        {"datit.korg35_hpf", 0, "Cutoff", "Hz"}, {"datit.korg35_hpf", 1, "Resonance", ""},
        {"datit.allpass_disp", 0, "Center Freq", "Hz"}, {"datit.allpass_disp", 1, "Q Factor", ""}, {"datit.allpass_disp", 2, "Feedback", ""},
        {"datit.dc_blocker", 0, "Rumble Cut", "Hz"},
        {"datit.tilt_eq", 0, "Tilt", "dB"}, {"datit.tilt_eq", 1, "Pivot Freq", "Hz"},
        {"datit.resonant_notch", 0, "Notch Freq", "Hz"}, {"datit.resonant_notch", 1, "Q Factor", ""}, {"datit.resonant_notch", 2, "Sweep Rate", "Hz"},
        {"datit.vowel_formant", 0, "Vowel Morph", ""}, {"datit.vowel_formant", 1, "Q Factor", ""},
        {"datit.comb_fb", 0, "Delay", "smp"}, {"datit.comb_fb", 1, "Feedback", ""}, {"datit.comb_fb", 2, "Damping", "Hz"},
        {"datit.comb_ff", 0, "Delay", "smp"}, {"datit.comb_ff", 1, "Depth", ""},
        {"datit.sub_bass_shelf", 0, "Frequency", "Hz"}, {"datit.sub_bass_shelf", 1, "Gain", "dB"},
        {"datit.air_exciter", 0, "Frequency", "Hz"}, {"datit.air_exciter", 1, "Air Boost", "dB"},
        {"datit.karplus_pluck", 0, "Pitch", "Hz"}, {"datit.karplus_pluck", 1, "Damping", ""}, {"datit.karplus_pluck", 2, "Tone LPF", "Hz"},
        {"datit.pm_bell", 0, "Pitch", "Hz"}, {"datit.pm_bell", 1, "Mod Index", ""}, {"datit.pm_bell", 2, "Overtone", ""},
        {"datit.phase_mod_bass", 0, "Pitch", "Hz"}, {"datit.phase_mod_bass", 1, "FM Depth", ""},
        {"datit.wavefolder_osc", 0, "Pitch", "Hz"}, {"datit.wavefolder_osc", 1, "Fold Drive", ""}, {"datit.wavefolder_osc", 2, "Symmetry", ""},
        {"datit.supersaw_core", 0, "Pitch", "Hz"}, {"datit.supersaw_core", 1, "Detune", ""},
        {"datit.hard_sync_lead", 0, "Pitch", "Hz"}, {"datit.hard_sync_lead", 1, "Sync Ratio", ""},
        {"datit.ring_drone", 0, "Carrier Hz", "Hz"}, {"datit.ring_drone", 1, "Ratio", ""},
        {"datit.sub_harmonics", 0, "Pitch", "Hz"}, {"datit.sub_harmonics", 1, "Sub2 Blend", ""},
        {"datit.chaotic_attractor", 0, "Step Rate", ""}, {"datit.chaotic_attractor", 1, "ChaosWarp", ""},
        {"datit.logistic_noise", 0, "R Parameter", ""},
        {"datit.crackle_gen", 0, "Density", ""},
        {"datit.kick_resonator", 0, "Tune", "Hz"}, {"datit.kick_resonator", 1, "Ring Q", ""},
        {"datit.snare_fizz", 0, "Tone Cutoff", "Hz"}, {"datit.snare_fizz", 1, "Fizz Mix", ""},
        {"datit.metallic_fm", 0, "Base Freq", "Hz"},
        {"datit.tube_triode", 0, "Drive", ""}, {"datit.tube_triode", 1, "Tube Bias", ""},
        {"datit.tape_saturation", 0, "Drive", ""},
        {"datit.asym_diode", 0, "Drive", ""},
        {"datit.west_coast_fold", 0, "Fold Drive", ""}, {"datit.west_coast_fold", 1, "Amount", ""},
        {"datit.chebyshev_3", 0, "3rd Harm", ""}, {"datit.chebyshev_5", 0, "5th Harm", ""},
        {"datit.sine_shaper", 0, "Drive", ""}, {"datit.bit_quantize", 0, "Bit Depth", "bit"},
        {"datit.slew_limiter_fx", 0, "Slew Time", "s"},
        {"datit.rectifier_full", 0, "Amount", ""}, {"datit.rectifier_half", 0, "Amount", ""},
        {"datit.fuzz_octave", 0, "Fuzz Gain", ""},
        {"datit.hard_clip_aa", 0, "Drive", ""}, {"datit.hard_clip_aa", 1, "Ceiling", ""},
        {"datit.crossover_clip", 0, "Deadzone", ""},
        {"datit.ping_pong_echo", 0, "Delay Time", "s"}, {"datit.ping_pong_echo", 1, "Feedback", ""}, {"datit.ping_pong_echo", 2, "Echo Wet", ""},
        {"datit.tape_wobble_dly", 0, "Delay Time", "s"}, {"datit.tape_wobble_dly", 1, "Echo Wet", ""}, {"datit.tape_wobble_dly", 2, "Feedback", ""},
        {"datit.diffusion_tank", 0, "Diffusion", ""}, {"datit.diffusion_tank", 1, "Wet", ""},
        {"datit.binaural_haas", 0, "Haas Delay", "ms"},
        {"datit.micro_chorus", 0, "Rate", "Hz"}, {"datit.micro_chorus", 1, "Depth", ""},
        {"datit.barberpole_phaser", 0, "Rate", "Hz"}, {"datit.barberpole_phaser", 1, "Feedback", ""},
        {"datit.auto_pan", 0, "Rate", "Hz"}, {"datit.auto_pan", 1, "Width", ""},
        {"datit.tremolo_bias", 0, "Rate", "Hz"}, {"datit.tremolo_bias", 1, "Depth", ""},
        {"datit.vibrato_wow", 0, "Rate", "Hz"}, {"datit.vibrato_wow", 1, "Depth", "smp"},
        {"datit.comb_flanger", 0, "Rate", "Hz"}, {"datit.comb_flanger", 1, "Feedback", ""},
        {"datit.slapback_dly", 0, "Delay Time", "s"}, {"datit.slapback_dly", 1, "Slap Wet", ""},
        {"datit.stereo_widener", 0, "Stereo Width", ""},
        {"datit.soft_compressor", 0, "Threshold", ""}, {"datit.soft_compressor", 1, "Ratio", ""}, {"datit.soft_compressor", 2, "Makeup", ""},
        {"datit.upward_expander", 0, "Gate Thresh", ""},
        {"datit.brickwall_clip", 0, "Ceiling", ""}, {"datit.brickwall_clip", 1, "Input Gain", ""},
        {"datit.transient_boost", 0, "Attack Punch", ""},
        {"datit.de_esser_hp", 0, "Sibilance Hz", "Hz"}, {"datit.de_esser_hp", 1, "Reduction", ""},
        {"datit.env_follow_fast", 0, "Release", "s"},
        {"datit.auto_gain", 0, "Target RMS", ""},
        {"datit.sub_mono_maker", 0, "Mono Cutoff", "Hz"},
        {"datit.lofi_vinyl", 0, "Tone Cutoff", "Hz"}, {"datit.lofi_vinyl", 1, "Vinyl Noise", ""},
        {"datit.lfo_sine_skew", 0, "Rate", "Hz"}, {"datit.lfo_sine_skew", 1, "Skew", ""},
        {"datit.lfo_drift", 0, "Rate", "Hz"},
        {"datit.decay_trig_env", 0, "Decay Time", "s"}, {"datit.decay_trig_env", 1, "Attack Time", "s"},
        {"datit.quad_curve", 0, "Exponent", ""},
        {"datit.step_quantizer", 0, "Steps", ""},
        {"datit.cv_inertia", 0, "Glide Time", "s"},
        {"datit.db_attenuator", 0, "Trim", "dB"},
        {"datit.z1_integrator", 0, "Leak Pole", ""},
        {"datit.sr_divider", 0, "Sample Clock", "Hz"},
        {"datit.ring_mod_fx", 0, "Mod Freq", "Hz"}, {"datit.ring_mod_fx", 1, "Amount", ""},
        {"datit.random_walk_lfo", 0, "Rate", "Hz"}, {"datit.random_walk_lfo", 1, "Smoothness", ""},
    };
    for (const auto& e : kTable) {
        if (e.id == typeId && e.idx == idx)
            return {e.name, e.unit};
    }
    if (!p.name.empty() && !(p.name.size() == 2 && p.name[0] == 'p' && p.name[1] >= '0' && p.name[1] <= '9'))
        return {nullptr, ""};
    if (p.maxVal >= 2000.0) return {"Frequency", "Hz"};
    return {"Amount", ""};
}

} // namespace

struct DatitLibraryNode::CachedEntry {
    std::shared_ptr<const core::datit::DatitBytecodeProgram> program;
    std::vector<std::string> paramIds;
    std::vector<std::string> paramNames;
    std::vector<core::ParameterDescriptor> paramDescriptors;
};

std::shared_ptr<const DatitLibraryNode::CachedEntry> DatitLibraryNode::getOrCompileEntry(const DatitModuleSpec& spec)
{
    static std::mutex cacheMutex;
    static std::unordered_map<std::string, std::shared_ptr<const CachedEntry>> cache;

    std::lock_guard<std::mutex> lock(cacheMutex);
    const std::string key(spec.typeId);
    if (const auto it = cache.find(key); it != cache.end())
        return it->second;

    const auto compiled = core::datit::DatitCompiler::compile(spec.source);
    auto entry = std::make_shared<CachedEntry>();
    entry->program = compiled.bytecode;

    const size_t nDeclared = compiled.bytecode
        ? std::min(compiled.bytecode->params.size(), kMaxLibParams - 1u)
        : 0u;
    entry->paramIds.reserve(nDeclared + 1u);
    entry->paramNames.reserve(nDeclared + 1u);
    for (size_t i = 0; i < nDeclared; ++i) {
        const auto& cp = compiled.bytecode->params[i];
        entry->paramIds.push_back(cp.name);
        const auto sem = lookupSemanticParam(spec.typeId, i, cp);
        entry->paramNames.push_back(sem.name ? std::string(sem.name) : cp.name);
    }
    entry->paramIds.push_back("mix");
    entry->paramNames.push_back("Mix");

    entry->paramDescriptors.reserve(nDeclared + 1u);
    for (size_t i = 0; i < nDeclared; ++i) {
        const auto& cp = compiled.bytecode->params[i];
        const auto sem = lookupSemanticParam(spec.typeId, i, cp);
        const float minV = static_cast<float>(cp.minVal);
        const float maxV = static_cast<float>(std::max(cp.maxVal, cp.minVal + 1.0e-4));
        const float defV = std::clamp(static_cast<float>(cp.defaultVal), minV, maxV);
        entry->paramDescriptors.push_back(core::ParameterDescriptor{
            entry->paramIds[i].c_str(),
            entry->paramNames[i].c_str(),
            minV, maxV, defV,
            static_cast<float>(std::max(0.05, cp.skew)),
            sem.unit, "", static_cast<float>(std::max(0.0, cp.step))
        });
    }
    entry->paramDescriptors.push_back(core::ParameterDescriptor{
        entry->paramIds.back().c_str(),
        entry->paramNames.back().c_str(),
        0.0f, 1.0f, 1.0f, 1.0f, "", "", 0.0f
    });

    cache[key] = entry;
    return entry;
}

DatitLibraryNode::DatitLibraryNode(DatitModuleSpec spec)
    : spec_(spec)
    , entry_(getOrCompileEntry(spec))
    , program_(entry_ ? entry_->program : nullptr)
{
    const size_t nDeclared = program_ ? std::min(program_->params.size(), kMaxLibParams - 1u) : 0u;
    for (size_t i = 0; i < nDeclared; ++i) {
        const float defV = static_cast<float>(program_->params[i].defaultVal);
        macroParams_[i].store(defV, std::memory_order_relaxed);
        appliedParams_[i] = std::numeric_limits<float>::quiet_NaN();
    }
    macroParams_[nDeclared].store(1.0f, std::memory_order_relaxed);
}

std::span<const core::PortDescriptor> DatitLibraryNode::getPorts() const noexcept { return kLibPorts; }
std::span<const core::ParameterDescriptor> DatitLibraryNode::getParameters() const noexcept
{
    return entry_ ? std::span<const core::ParameterDescriptor>(entry_->paramDescriptors) : std::span<const core::ParameterDescriptor>{};
}

void DatitLibraryNode::prepare(double sampleRate, size_t maxSubBlockSize)
{
    if (program_) {
        vm_.prepare(program_, sampleRate, maxSubBlockSize);
        const size_t nDeclared = std::min(program_->params.size(), kMaxLibParams - 1u);
        for (size_t i = 0; i < nDeclared; ++i) {
            const float val = macroParams_[i].load(std::memory_order_relaxed);
            vm_.setParam(static_cast<uint32_t>(i), val);
            appliedParams_[i] = val;
        }
    }
}

void DatitLibraryNode::reset() noexcept { vm_.reset(); }

void DatitLibraryNode::setParameter(uint32_t idx, float val) noexcept
{
    if (!entry_ || idx >= entry_->paramDescriptors.size() || idx >= kMaxLibParams)
        return;
    const auto& pd = entry_->paramDescriptors[idx];
    float clamped = std::clamp(val, pd.minValue, pd.maxValue);
    if (pd.step > 0.0f)
        clamped = pd.minValue + std::round((clamped - pd.minValue) / pd.step) * pd.step;
    macroParams_[idx].store(clamped, std::memory_order_relaxed);
}

void DatitLibraryNode::processSubBlock(
    const core::ProcessContext& ctx,
    std::span<const core::PortView> inputs,
    std::span<core::PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
    if (n == 0 || !program_) return;

    auto copyIn = [&](size_t idx, std::array<float, core::kSubBlockSize>& dst) {
        if (idx < inputs.size() && inputs[idx].audioOrCv.size() >= n)
            std::copy_n(inputs[idx].audioOrCv.data(), n, dst.begin());
        else
            std::fill_n(dst.begin(), n, 0.0f);
    };
    copyIn(0, in0_); copyIn(1, in1_); copyIn(2, in2_); copyIn(3, in3_);

    const size_t nParams = std::min(program_->params.size(), kMaxLibParams - 1u);
    for (size_t i = 0; i < nParams; ++i) {
        const float val = macroParams_[i].load(std::memory_order_relaxed);
        if (val != appliedParams_[i]) {
            appliedParams_[i] = val;
            vm_.setParam(static_cast<uint32_t>(i), val);
        }
    }

    const std::array<std::span<const float>, 4> inSpans = {{
        std::span<const float>(in0_.data(), n), std::span<const float>(in1_.data(), n),
        std::span<const float>(in2_.data(), n), std::span<const float>(in3_.data(), n),
    }};
    std::array<std::span<float>, 2> outSpans = {{
        std::span<float>(out0_.data(), n), std::span<float>(out1_.data(), n),
    }};
    std::fill_n(out0_.begin(), n, 0.0f);
    std::fill_n(out1_.begin(), n, 0.0f);

    const size_t usedIn = std::clamp<size_t>(program_->numInputPorts, 1, 4);
    const size_t usedOut = std::clamp<size_t>(program_->numOutputPorts, 1, 2);
    vm_.executeSubBlock(
        std::span<const std::span<const float>>(inSpans.data(), usedIn),
        std::span<std::span<float>>(outSpans.data(), usedOut),
        n);

    if (usedOut == 1)
        std::copy_n(out0_.begin(), n, out1_.begin());

    const float mix = macroParams_[nParams].load(std::memory_order_relaxed);
    const float dry = 1.0f - mix;
    for (size_t i = 0; i < n; ++i) {
        if (outputs.size() > 0 && outputs[0].audioOrCv.size() >= n) outputs[0].audioOrCv[i] = in0_[i] * dry + out0_[i] * mix;
        if (outputs.size() > 1 && outputs[1].audioOrCv.size() >= n) outputs[1].audioOrCv[i] = in1_[i] * dry + out1_[i] * mix;
    }
}

namespace {

void regSpec(NodeRegistry& r, const DatitModuleSpec& spec)
{
    auto entry = std::make_unique<DatitLibraryNode>(spec);
    const auto params = entry->getParameters();
    r.registerNode(NodeMetadata{
        spec.typeId, spec.displayName, spec.category,
        std::vector<core::PortDescriptor>(kLibPorts.begin(), kLibPorts.end()),
        std::vector<core::ParameterDescriptor>(params.begin(), params.end())
    }, [spec]() { return std::make_unique<DatitLibraryNode>(spec); });
}

} // namespace

void registerDatitModuleById(NodeRegistry& registry, std::string_view typeId)
{
    for (const auto& bank : {getDatitLibraryBank1(), getDatitLibraryBank2(), getDatitLibraryBank3(), getDatitLibraryBank4()}) {
        for (const auto& s : bank) {
            if (s.typeId == typeId) { regSpec(registry, s); return; }
        }
    }
}

void registerDatitLibraryNodes(NodeRegistry& registry)
{
    for (const auto& bank : {getDatitLibraryBank1(), getDatitLibraryBank2(), getDatitLibraryBank3(), getDatitLibraryBank4()}) {
        for (const auto& s : bank) regSpec(registry, s);
    }
}

// Per-node selective registration symbols for Direct Export (SelectiveNodes.h)
#define PLUGIT_DEF_DATIT_REG(slug, tid) void register_##slug(NodeRegistry& r) { registerDatitModuleById(r, tid); }
PLUGIT_DEF_DATIT_REG(datit_diode_ladder, "datit.diode_ladder")
PLUGIT_DEF_DATIT_REG(datit_sallen_key_lpf, "datit.sallen_key_lpf")
PLUGIT_DEF_DATIT_REG(datit_korg35_hpf, "datit.korg35_hpf")
PLUGIT_DEF_DATIT_REG(datit_allpass_disp, "datit.allpass_disp")
PLUGIT_DEF_DATIT_REG(datit_dc_blocker, "datit.dc_blocker")
PLUGIT_DEF_DATIT_REG(datit_tilt_eq, "datit.tilt_eq")
PLUGIT_DEF_DATIT_REG(datit_resonant_notch, "datit.resonant_notch")
PLUGIT_DEF_DATIT_REG(datit_vowel_formant, "datit.vowel_formant")
PLUGIT_DEF_DATIT_REG(datit_comb_fb, "datit.comb_fb")
PLUGIT_DEF_DATIT_REG(datit_comb_ff, "datit.comb_ff")
PLUGIT_DEF_DATIT_REG(datit_sub_bass_shelf, "datit.sub_bass_shelf")
PLUGIT_DEF_DATIT_REG(datit_air_exciter, "datit.air_exciter")
PLUGIT_DEF_DATIT_REG(datit_karplus_pluck, "datit.karplus_pluck")
PLUGIT_DEF_DATIT_REG(datit_pm_bell, "datit.pm_bell")
PLUGIT_DEF_DATIT_REG(datit_phase_mod_bass, "datit.phase_mod_bass")
PLUGIT_DEF_DATIT_REG(datit_wavefolder_osc, "datit.wavefolder_osc")
PLUGIT_DEF_DATIT_REG(datit_supersaw_core, "datit.supersaw_core")
PLUGIT_DEF_DATIT_REG(datit_hard_sync_lead, "datit.hard_sync_lead")
PLUGIT_DEF_DATIT_REG(datit_ring_drone, "datit.ring_drone")
PLUGIT_DEF_DATIT_REG(datit_sub_harmonics, "datit.sub_harmonics")
PLUGIT_DEF_DATIT_REG(datit_chaotic_attractor, "datit.chaotic_attractor")
PLUGIT_DEF_DATIT_REG(datit_logistic_noise, "datit.logistic_noise")
PLUGIT_DEF_DATIT_REG(datit_crackle_gen, "datit.crackle_gen")
PLUGIT_DEF_DATIT_REG(datit_kick_resonator, "datit.kick_resonator")
PLUGIT_DEF_DATIT_REG(datit_snare_fizz, "datit.snare_fizz")
PLUGIT_DEF_DATIT_REG(datit_metallic_fm, "datit.metallic_fm")
PLUGIT_DEF_DATIT_REG(datit_tube_triode, "datit.tube_triode")
PLUGIT_DEF_DATIT_REG(datit_tape_saturation, "datit.tape_saturation")
PLUGIT_DEF_DATIT_REG(datit_asym_diode, "datit.asym_diode")
PLUGIT_DEF_DATIT_REG(datit_west_coast_fold, "datit.west_coast_fold")
PLUGIT_DEF_DATIT_REG(datit_chebyshev_3, "datit.chebyshev_3")
PLUGIT_DEF_DATIT_REG(datit_chebyshev_5, "datit.chebyshev_5")
PLUGIT_DEF_DATIT_REG(datit_sine_shaper, "datit.sine_shaper")
PLUGIT_DEF_DATIT_REG(datit_bit_quantize, "datit.bit_quantize")
PLUGIT_DEF_DATIT_REG(datit_slew_limiter_fx, "datit.slew_limiter_fx")
PLUGIT_DEF_DATIT_REG(datit_rectifier_full, "datit.rectifier_full")
PLUGIT_DEF_DATIT_REG(datit_rectifier_half, "datit.rectifier_half")
PLUGIT_DEF_DATIT_REG(datit_fuzz_octave, "datit.fuzz_octave")
PLUGIT_DEF_DATIT_REG(datit_hard_clip_aa, "datit.hard_clip_aa")
PLUGIT_DEF_DATIT_REG(datit_crossover_clip, "datit.crossover_clip")
PLUGIT_DEF_DATIT_REG(datit_ping_pong_echo, "datit.ping_pong_echo")
PLUGIT_DEF_DATIT_REG(datit_tape_wobble_dly, "datit.tape_wobble_dly")
PLUGIT_DEF_DATIT_REG(datit_diffusion_tank, "datit.diffusion_tank")
PLUGIT_DEF_DATIT_REG(datit_binaural_haas, "datit.binaural_haas")
PLUGIT_DEF_DATIT_REG(datit_micro_chorus, "datit.micro_chorus")
PLUGIT_DEF_DATIT_REG(datit_barberpole_phaser, "datit.barberpole_phaser")
PLUGIT_DEF_DATIT_REG(datit_auto_pan, "datit.auto_pan")
PLUGIT_DEF_DATIT_REG(datit_tremolo_bias, "datit.tremolo_bias")
PLUGIT_DEF_DATIT_REG(datit_vibrato_wow, "datit.vibrato_wow")
PLUGIT_DEF_DATIT_REG(datit_comb_flanger, "datit.comb_flanger")
PLUGIT_DEF_DATIT_REG(datit_slapback_dly, "datit.slapback_dly")
PLUGIT_DEF_DATIT_REG(datit_stereo_widener, "datit.stereo_widener")
PLUGIT_DEF_DATIT_REG(datit_mid_side_encode, "datit.mid_side_encode")
PLUGIT_DEF_DATIT_REG(datit_mid_side_decode, "datit.mid_side_decode")
PLUGIT_DEF_DATIT_REG(datit_soft_compressor, "datit.soft_compressor")
PLUGIT_DEF_DATIT_REG(datit_upward_expander, "datit.upward_expander")
PLUGIT_DEF_DATIT_REG(datit_brickwall_clip, "datit.brickwall_clip")
PLUGIT_DEF_DATIT_REG(datit_transient_boost, "datit.transient_boost")
PLUGIT_DEF_DATIT_REG(datit_de_esser_hp, "datit.de_esser_hp")
PLUGIT_DEF_DATIT_REG(datit_env_follow_fast, "datit.env_follow_fast")
PLUGIT_DEF_DATIT_REG(datit_rms_detector, "datit.rms_detector")
PLUGIT_DEF_DATIT_REG(datit_peak_hold, "datit.peak_hold")
PLUGIT_DEF_DATIT_REG(datit_auto_gain, "datit.auto_gain")
PLUGIT_DEF_DATIT_REG(datit_sub_mono_maker, "datit.sub_mono_maker")
PLUGIT_DEF_DATIT_REG(datit_lofi_vinyl, "datit.lofi_vinyl")
PLUGIT_DEF_DATIT_REG(datit_amp_cab_sim, "datit.amp_cab_sim")
PLUGIT_DEF_DATIT_REG(datit_lfo_sine_skew, "datit.lfo_sine_skew")
PLUGIT_DEF_DATIT_REG(datit_lfo_drift, "datit.lfo_drift")
PLUGIT_DEF_DATIT_REG(datit_decay_trig_env, "datit.decay_trig_env")
PLUGIT_DEF_DATIT_REG(datit_quad_curve, "datit.quad_curve")
PLUGIT_DEF_DATIT_REG(datit_step_quantizer, "datit.step_quantizer")
PLUGIT_DEF_DATIT_REG(datit_cv_inertia, "datit.cv_inertia")
PLUGIT_DEF_DATIT_REG(datit_polar_invert, "datit.polar_invert")
PLUGIT_DEF_DATIT_REG(datit_soft_rectify, "datit.soft_rectify")
PLUGIT_DEF_DATIT_REG(datit_db_attenuator, "datit.db_attenuator")
PLUGIT_DEF_DATIT_REG(datit_z1_diff, "datit.z1_diff")
PLUGIT_DEF_DATIT_REG(datit_z1_integrator, "datit.z1_integrator")
PLUGIT_DEF_DATIT_REG(datit_sr_divider, "datit.sr_divider")
PLUGIT_DEF_DATIT_REG(datit_ring_mod_fx, "datit.ring_mod_fx")
PLUGIT_DEF_DATIT_REG(datit_random_walk_lfo, "datit.random_walk_lfo")
#undef PLUGIT_DEF_DATIT_REG

} // namespace plugit::nodes
