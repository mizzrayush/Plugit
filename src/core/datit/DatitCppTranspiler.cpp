#include "DatitCppTranspilerInternal.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::datit {

namespace transpile_detail {

TranspileEmitter::TranspileEmitter(const ProgramNode& prog, const TranspileOptions& opts)
    : prog_(prog)
    , opts_(opts)
{
    for (const auto& p : prog_.ports) {
        if (p.isOutput) outPorts_.push_back(&p);
        else            inPorts_.push_back(&p);
    }
    if (inPorts_.size() > 16) inPorts_.resize(16);
    if (outPorts_.size() > 16) outPorts_.resize(16);
    dynamicIoMode_ = prog_.usesDynamicIo || inPorts_.size() > 2 || outPorts_.size() > 2;

    for (const auto& b : prog_.buffers) {
        if (b.isShared) sharedBufferNames_.insert(b.name);
        if (b.isDelay)  delayBufferNames_.insert(b.name);
    }

    for (const auto& st : prog_.sampleStmts) {
        if (!st) continue;
        if (const auto* vd = std::get_if<VarDeclStmt>(&st->node); vd && vd->isBlockRateHoistable) {
            const DatitType t = vd->declaredType.value_or(vd->initializer ? vd->initializer->type : DatitType::floatT());
            hoistedLocals_.emplace(vd->resolvedSlot, t);
        }
    }
}

std::string TranspileEmitter::emitClass()
{
    std::ostringstream os;
    if (opts_.emitHeaderIncludes) {
        os << "#include \"plugit/core/NodeProcessor.h\"\n"
           << "#include \"plugit/core/datit/DatitSharedData.h\"\n"
           << "#include \"plugit/core/datit/DatitVmDsp.h\"\n"
           << "#include \"plugit/core/dsp/SpectralStftRunner.h\"\n"
           << "#include <algorithm>\n#include <array>\n#include <atomic>\n#include <cmath>\n#include <cstdint>\n#include <memory>\n#include <span>\n#include <tuple>\n\n";
    }

    if (!opts_.namespaceName.empty())
        os << "namespace " << opts_.namespaceName << " {\n\n";

    std::ostringstream fnAndStageBuf;
    emitFunctions(fnAndStageBuf);
    emitStages(fnAndStageBuf);

    os << "class " << opts_.className << " final : public plugit::core::NodeProcessor {\npublic:\n";
    emitStructs(os);
    emitDescriptors(os);
    emitLifecycle(os);
    os << fnAndStageBuf.str();
    emitMembers(os);
    os << "};\n";

    if (!opts_.namespaceName.empty())
        os << "\n} // namespace " << opts_.namespaceName << "\n";
    return os.str();
}

void TranspileEmitter::emitStructs(std::ostringstream& os)
{
    for (const auto& sd : prog_.structs) {
        os << "    struct Struct_" << sd.name << " {\n";
        for (const auto& f : sd.fields) {
            os << "        " << cppTypeStr(f.type) << " f_" << f.name << " = ";
            if (f.defaultValue) os << emitExpr(*f.defaultValue);
            else os << "0";
            os << ";\n";
        }
        os << "    };\n";
    }
}

void TranspileEmitter::emitDescriptors(std::ostringstream& os)
{
    os << "    const char* getTypeId() const noexcept override { return \"" << opts_.typeId << "\"; }\n";
    if (dynamicIoMode_) {
        const size_t nPorts = std::max<size_t>(1, inPorts_.size() + outPorts_.size());
        os << "    std::span<const plugit::core::PortDescriptor> getPorts() const noexcept override {\n"
           << "        static constexpr std::array<plugit::core::PortDescriptor, " << nPorts << "> kPorts = {{\n";
        for (const auto* p : inPorts_) {
            const char* sig = (p->domain == SignalDomain::CV) ? "CV"
                            : (p->domain == SignalDomain::Midi) ? "Midi"
                            : (p->domain == SignalDomain::Data) ? "Data" : "Audio";
            os << "            {\"" << p->name << "\", plugit::core::SignalType::" << sig << ", false},\n";
        }
        for (const auto* p : outPorts_) {
            const char* sig = (p->domain == SignalDomain::CV) ? "CV"
                            : (p->domain == SignalDomain::Midi) ? "Midi"
                            : (p->domain == SignalDomain::Data) ? "Data" : "Audio";
            os << "            {\"" << p->name << "\", plugit::core::SignalType::" << sig << ", true},\n";
        }
        if (inPorts_.empty() && outPorts_.empty()) {
            os << "            {\"out1\", plugit::core::SignalType::Audio, true},\n";
        }
        os << "        }};\n        return kPorts;\n    }\n";
    } else {
        os << "    std::span<const plugit::core::PortDescriptor> getPorts() const noexcept override {\n"
           << "        static constexpr std::array<plugit::core::PortDescriptor, 6> kPorts = {{\n"
           << "            {\"inL\", plugit::core::SignalType::Audio, false},\n"
           << "            {\"inR\", plugit::core::SignalType::Audio, false},\n"
           << "            {\"cv1\", plugit::core::SignalType::CV, false},\n"
           << "            {\"cv2\", plugit::core::SignalType::CV, false},\n"
           << "            {\"outL\", plugit::core::SignalType::Audio, true},\n"
           << "            {\"outR\", plugit::core::SignalType::Audio, true},\n"
           << "        }};\n        return kPorts;\n    }\n";
    }

    const size_t nDeclared = std::min<size_t>(prog_.params.size(), 32u);
    os << "    std::span<const plugit::core::ParameterDescriptor> getParameters() const noexcept override {\n"
       << "        static constexpr std::array<plugit::core::ParameterDescriptor, " << (nDeclared + 1) << "> kParams = {{\n";
    for (size_t i = 0; i < nDeclared; ++i) {
        const auto& p = prog_.params[i];
        const double range = std::max(1.0e-6, p.maxVal - p.minVal);
        const double prop = std::clamp((p.defaultVal - p.minVal) / range, 0.0, 1.0);
        const double defNorm = std::pow(prop, std::max(0.05, p.skew));
        const double normStep = (p.step > 0.0) ? std::clamp(p.step / range, 1.0e-5, 1.0) : 0.0;
        os << "            {\"p" << i << "\", \"" << p.name << "\", "
           << "0.0f, 1.0f, " << fmtDouble(defNorm) << "f, 1.0f, \"" << p.unit << "\", \"\", "
           << fmtDouble(normStep) << "f},\n";
    }
    os << "            {\"mix\", \"Mix\", 0.0f, 1.0f, 1.0f, 1.0f, \"\", \"\", 0.0f},\n"
       << "        }};\n        return kParams;\n    }\n"
       << "    uint32_t getLatencySamples() const noexcept override { return latencySamples_; }\n\n"
       << "    void setSharedDataBankHandle(std::shared_ptr<plugit::core::datit::SharedDataBank> bank) override {\n"
       << "        sharedBank_ = bank ? std::move(bank) : std::make_shared<plugit::core::datit::SharedDataBank>();\n"
       << "        refreshSharedSlots();\n"
       << "    }\n"
       << "    std::shared_ptr<plugit::core::datit::SharedDataBank> sharedDataBankHandle() const override {\n"
       << "        return sharedBank_;\n"
       << "    }\n\n";
}

void TranspileEmitter::emitLifecycle(std::ostringstream& os)
{
    const uint32_t osFac = (prog_.meta.oversampleFactor == 2 || prog_.meta.oversampleFactor == 4)
        ? prog_.meta.oversampleFactor : 1u;
    os << "    void prepare(double sr, size_t) override {\n"
       << "        baseSr_ = std::max(8000.0, sr);\n"
       << "        sr_ = baseSr_ * " << osFac << ".0;\n"
       << "        invSr_ = 1.0 / sr_;\n"
       << "        nyquist_ = 0.5 * sr_;\n";

    uint32_t maxSpecFrame = 0;
    for (const auto& [slot, sp] : spectralSlots_) {
        os << "        spec_" << slot << ".prepare(sr_);\n";
    }
    for (const auto& [slot, sp] : audioSpectralSlots_) {
        (void)slot;
        maxSpecFrame = std::max(maxSpecFrame, sp.frameSize);
    }

    os << "        refreshSharedSlots();\n";
    for (const auto& b : prog_.buffers) {
        if (b.isShared) {
            if (!b.presetGenerator.empty()) {
                os << "        if (sharedSlot_" << b.name << ") {\n"
                   << "            for (uint32_t i = 0; i < " << b.capacity << "u; ++i) {\n"
                   << "                const double ph = static_cast<double>(i) / " << b.capacity << ".0;\n";
                if (b.presetGenerator == "sine")
                    os << "                sharedSlot_" << b.name << "->writeAtIndex(i, std::sin(plugit::core::datit::dsp_detail::kTau * ph));\n";
                else if (b.presetGenerator == "saw")
                    os << "                sharedSlot_" << b.name << "->writeAtIndex(i, 2.0 * ph - 1.0);\n";
                else if (b.presetGenerator == "square")
                    os << "                sharedSlot_" << b.name << "->writeAtIndex(i, (ph < 0.5) ? 1.0 : -1.0);\n";
                else if (b.presetGenerator == "hann")
                    os << "                sharedSlot_" << b.name << "->writeAtIndex(i, 0.5 * (1.0 - std::cos(plugit::core::datit::dsp_detail::kTau * ph)));\n";
                else if (b.presetGenerator == "blackman")
                    os << "                sharedSlot_" << b.name << "->writeAtIndex(i, 0.42 - 0.5 * std::cos(plugit::core::datit::dsp_detail::kTau * ph) + 0.08 * std::cos(2.0 * plugit::core::datit::dsp_detail::kTau * ph));\n";
                else
                    os << "                sharedSlot_" << b.name << "->writeAtIndex(i, 1.0 - 4.0 * std::abs(std::round(ph - 0.25) - (ph - 0.25)));\n";
                os << "            }\n        }\n";
            } else if (!b.initElements.empty()) {
                os << "        if (sharedSlot_" << b.name << ") {\n";
                for (size_t i = 0; i < b.initElements.size() && i < b.capacity; ++i) {
                    if (b.initElements[i])
                        os << "            sharedSlot_" << b.name << "->writeAtIndex(" << i << ", " << emitExpr(*b.initElements[i]) << ");\n";
                }
                os << "        }\n";
            } else if (b.capacityExpr) {
                os << "        if (sharedSlot_" << b.name << ") {\n"
                   << "            const uint32_t _dynCap = static_cast<uint32_t>(std::clamp<int64_t>(static_cast<int64_t>(std::llround(static_cast<double>("
                   << emitExpr(*b.capacityExpr) << "))), 1, 16777216));\n"
                   << "            sharedSlot_" << b.name << "->ensureAllocated(_dynCap);\n"
                   << "        }\n";
            }
            continue;
        }
        if (b.capacityExpr) {
            os << "        buf_" << b.name << ".prepare(static_cast<uint32_t>(std::clamp<int64_t>(static_cast<int64_t>(std::llround(static_cast<double>("
               << emitExpr(*b.capacityExpr) << "))), 1, 16777216)));\n";
        } else {
            os << "        buf_" << b.name << ".prepare(" << b.capacity << ");\n";
        }
        if (!b.presetGenerator.empty()) {
            os << "        for (uint32_t i = 0; i < " << b.capacity << "; ++i) {\n"
               << "            const double ph = static_cast<double>(i) / " << b.capacity << ".0;\n";
            if (b.presetGenerator == "sine")
                os << "            buf_" << b.name << ".samples[i] = static_cast<float>(std::sin(plugit::core::datit::dsp_detail::kTau * ph));\n";
            else if (b.presetGenerator == "saw")
                os << "            buf_" << b.name << ".samples[i] = static_cast<float>(2.0 * ph - 1.0);\n";
            else if (b.presetGenerator == "square")
                os << "            buf_" << b.name << ".samples[i] = (ph < 0.5) ? 1.0f : -1.0f;\n";
            else if (b.presetGenerator == "hann")
                os << "            buf_" << b.name << ".samples[i] = static_cast<float>(0.5 * (1.0 - std::cos(plugit::core::datit::dsp_detail::kTau * ph)));\n";
            else if (b.presetGenerator == "blackman")
                os << "            buf_" << b.name << ".samples[i] = static_cast<float>(0.42 - 0.5 * std::cos(plugit::core::datit::dsp_detail::kTau * ph) + 0.08 * std::cos(2.0 * plugit::core::datit::dsp_detail::kTau * ph));\n";
            else
                os << "            buf_" << b.name << ".samples[i] = static_cast<float>(1.0 - 4.0 * std::abs(std::round(ph - 0.25) - (ph - 0.25)));\n";
            os << "        }\n";
        } else if (!b.initElements.empty()) {
            for (size_t i = 0; i < b.initElements.size() && i < b.capacity; ++i) {
                if (b.initElements[i])
                    os << "        buf_" << b.name << ".samples[" << i << "] = static_cast<float>(" << emitExpr(*b.initElements[i]) << ");\n";
            }
        }
    }
    for (const auto& k : tapCaps_)
        os << "        dlytap_" << k.first << ".prepare(" << k.second << ");\n";

    os << "        reset();\n";
    if (prog_.latencyExpr) {
        os << "        {\n"
           << "            const int64_t lat = static_cast<int64_t>(std::llround(static_cast<double>(" << emitExpr(*prog_.latencyExpr) << ")));\n"
           << "            latencySamples_ = static_cast<uint32_t>(std::clamp<int64_t>(lat, 0, 192000));\n"
           << "        }\n";
    } else {
        os << "        latencySamples_ = " << maxSpecFrame << "u;\n";
    }
    os << "    }\n\n";

    os << "    void reset() noexcept override {\n"
       << "        sampleIndex_ = 0;\n";
    for (const auto& st : prog_.states) {
        if (st.isHistory) {
            const std::string init = st.initializer ? emitExpr(*st.initializer) : "0.0";
            os << "        hist_prev_" << st.name << " = " << init << "; hist_next_" << st.name << " = " << init << ";\n";
        } else if (st.resolvedType.kind == TypeKind::Struct) {
            os << "        st_" << st.name << " = Struct_" << st.resolvedType.structName << "{};\n";
        } else {
            const std::string init = st.initializer ? emitExpr(*st.initializer) : "0";
            os << "        st_" << st.name << " = " << init << ";\n";
        }
    }
    os << "        z1Vals_.fill(0.0); z1Init_.fill(0);\n";
    for (const auto& b : prog_.buffers) {
        if (!b.isTable && !b.isShared && b.presetGenerator.empty())
            os << "        buf_" << b.name << ".reset();\n";
    }
    for (uint32_t i = 0; i < prog_.totalStatefulIntrinsicSlots; ++i) {
        if (!usedKinds_.contains(i)) continue;
        const auto& k = usedKinds_.at(i);
        if (k == "svf")          os << "        svf_" << i << ".reset();\n";
        else if (k == "biquad")  os << "        bq_" << i << ".reset();\n";
        else if (k == "onepole") os << "        op_" << i << ".reset();\n";
        else if (k == "highpass")os << "        hp_" << i << ".reset();\n";
        else if (k == "phasor")  os << "        ph_" << i << ".reset();\n";
        else if (k == "slew")    os << "        sl_" << i << ".reset();\n";
        else if (k == "sah")     os << "        sh_" << i << ".reset();\n";
        else if (k == "dcblock") os << "        dcb_" << i << ".reset();\n";
        else if (k == "delta")   os << "        del_" << i << ".reset();\n";
        else if (k == "cycle")   os << "        cyc_" << i << ".reset();\n";
        else if (k == "delay_tap") os << "        dlytap_" << i << ".reset();\n";
    }
    for (const auto& [slot, _sp] : spectralSlots_) {
        (void)_sp;
        os << "        spec_" << slot << ".reset();\n";
    }
    os << "        for (auto& _ch : osInFilters_) for (auto& _st : _ch) _st.reset();\n"
       << "        for (auto& _ch : osOutFilters_) for (auto& _st : _ch) _st.reset();\n";
    os << "        runInit();\n"
       << "        runControl();\n";
    for (const auto& st : prog_.states) {
        if (st.isHistory)
            os << "        hist_prev_" << st.name << " = hist_next_" << st.name << ";\n";
    }
    os << "    }\n\n";

    const size_t nDeclared = std::min<size_t>(prog_.params.size(), 32u);
    os << "    void setParameter(uint32_t idx, float normVal) noexcept override {\n"
       << "        const double n = std::clamp(static_cast<double>(normVal), 0.0, 1.0);\n"
       << "        if (idx == 32 || idx == " << nDeclared << ") { mix_ = static_cast<float>(n); return; }\n";
    for (size_t i = 0; i < prog_.params.size() && i < 32; ++i) {
        const auto& p = prog_.params[i];
        const double span = p.maxVal - p.minVal;
        const double sk = std::max(0.05, p.skew);
        os << "        if (idx == " << i << ") {\n"
           << "            double v = " << fmtDouble(p.minVal) << " + " << fmtDouble(span) << " * std::pow(n, " << fmtDouble(1.0 / sk) << ");\n";
        if (p.step > 0.0) {
            os << "            v = " << fmtDouble(p.minVal) << " + std::round((v - " << fmtDouble(p.minVal)
               << ") / " << fmtDouble(p.step) << ") * " << fmtDouble(p.step) << ";\n";
        }
        os << "            p_" << p.name << " = std::clamp(v, " << fmtDouble(p.minVal) << ", " << fmtDouble(p.maxVal) << ");\n"
           << "            return;\n        }\n";
    }
    os << "    }\n\n";
}

void TranspileEmitter::emitMembers(std::ostringstream& os)
{
    os << "private:\n"
       << "    void refreshSharedSlots() {\n"
       << "        if (!sharedBank_) sharedBank_ = std::make_shared<plugit::core::datit::SharedDataBank>();\n";
    for (const auto& b : prog_.buffers) {
        if (b.isShared)
            os << "        sharedSlot_" << b.name << " = sharedBank_->getOrCreate(\"" << b.name << "\", " << b.capacity << "u);\n";
    }
    os << "    }\n"
       << "    double stepZ1(uint32_t slot, double x, double initVal) noexcept {\n"
       << "        double out = z1Vals_[slot];\n"
       << "        if (z1Init_[slot] == 0) { out = initVal; z1Init_[slot] = 1; }\n"
       << "        z1Vals_[slot] = plugit::core::datit::dsp_detail::sanitizeSample(x);\n"
       << "        return out;\n    }\n"
       << "    std::shared_ptr<plugit::core::datit::SharedDataBank> sharedBank_ = std::make_shared<plugit::core::datit::SharedDataBank>();\n"
       << "    double baseSr_ = 48000.0, sr_ = 48000.0, invSr_ = 1.0 / 48000.0, nyquist_ = 24000.0;\n"
       << "    int64_t sampleIndex_ = 0;\n"
       << "    uint32_t latencySamples_ = 0;\n"
       << "    float mix_ = 1.0f;\n";
    bool hasPortIn1 = false, hasPortIn2 = false;
    for (const auto& p : prog_.ports) {
        if (!p.isOutput && p.name == "in1") hasPortIn1 = true;
        if (!p.isOutput && p.name == "in2") hasPortIn2 = true;
    }
    if (!hasPortIn1) os << "    double in_in1 = 0.0;\n";
    if (!hasPortIn2) os << "    double in_in2 = 0.0;\n";
    for (const auto& c : prog_.consts) {
        const double val = (c.initializer && c.initializer->foldedConst) ? c.initializer->foldedConst->asFloat() : 0.0;
        os << "    static constexpr double c_" << c.name << " = " << fmtDouble(val) << ";\n";
    }
    for (const auto& p : prog_.ports)
        os << "    double " << (p.isOutput ? "out_" : "in_") << p.name << " = 0.0;\n";
    for (const auto& p : prog_.params)
        os << "    double p_" << p.name << " = " << fmtDouble(p.defaultVal) << ";\n";
    for (const auto& st : prog_.states) {
        if (st.isHistory)
            os << "    double hist_prev_" << st.name << " = 0.0, hist_next_" << st.name << " = 0.0;\n";
        else
            os << "    " << cppTypeStr(st.resolvedType) << " st_" << st.name << "{};\n";
    }
    for (const auto& [slot, t] : hoistedLocals_) {
        os << "    " << cppTypeStr(t) << " hoist_" << slot << "{};\n";
    }
    for (const auto& b : prog_.buffers) {
        if (b.isShared)
            os << "    std::shared_ptr<plugit::core::datit::SharedTableSlot> sharedSlot_" << b.name << ";\n";
        else
            os << "    plugit::core::datit::RingBufferState buf_" << b.name << ";\n";
    }
    os << "    std::array<double, " << std::max<uint32_t>(1, prog_.totalZ1Slots) << "> z1Vals_{};\n"
       << "    std::array<uint8_t, " << std::max<uint32_t>(1, prog_.totalZ1Slots) << "> z1Init_{};\n";
    for (uint32_t i = 0; i < prog_.totalStatefulIntrinsicSlots; ++i) {
        if (!usedKinds_.contains(i)) continue;
        const auto& k = usedKinds_.at(i);
        if (k == "svf")          os << "    plugit::core::datit::ZdfSvfKernel svf_" << i << ";\n";
        else if (k == "biquad")  os << "    plugit::core::datit::BiquadKernel bq_" << i << ";\n";
        else if (k == "onepole") os << "    plugit::core::datit::OnePoleKernel op_" << i << ";\n";
        else if (k == "highpass")os << "    plugit::core::datit::OnePoleHpKernel hp_" << i << ";\n";
        else if (k == "phasor")  os << "    plugit::core::datit::PhasorKernel ph_" << i << ";\n";
        else if (k == "slew")    os << "    plugit::core::datit::SlewKernel sl_" << i << ";\n";
        else if (k == "noise")   os << "    plugit::core::datit::NoiseKernel ns_" << i << ";\n";
        else if (k == "sah")     os << "    plugit::core::datit::SahKernel sh_" << i << ";\n";
        else if (k == "dcblock") os << "    plugit::core::datit::DcBlockKernel dcb_" << i << ";\n";
        else if (k == "delta")   os << "    plugit::core::datit::DeltaKernel del_" << i << ";\n";
        else if (k == "cycle")   os << "    plugit::core::datit::CycleKernel cyc_" << i << ";\n";
        else if (k == "delay_tap") os << "    plugit::core::datit::RingBufferState dlytap_" << i << ";\n";
    }
    for (const auto& [slot, sp] : spectralSlots_) {
        os << "    plugit::core::dsp::SpectralStftRunner<" << sp.frameSize << "u, " << sp.overlap << "u> spec_" << slot << ";\n";
    }
    os << "    std::array<std::array<plugit::core::datit::HalfbandStage, 2>, 16> osInFilters_{};\n"
       << "    std::array<std::array<plugit::core::datit::HalfbandStage, 2>, 16> osOutFilters_{};\n";
}

} // namespace transpile_detail

TranspileResult DatitCppTranspiler::transpileProgram(const ProgramNode& program, const TranspileOptions& options)
{
    TranspileResult out;
    transpile_detail::TranspileEmitter emitter(program, options);
    out.cppCode = emitter.emitClass();
    out.success = true;
    return out;
}

TranspileResult DatitCppTranspiler::transpileSource(std::string_view source, const TranspileOptions& options)
{
    auto front = DatitCompilerFrontend::compileSource(source);
    if (!front.success) {
        TranspileResult fail;
        fail.diagnostics = std::move(front.diagnostics);
        return fail;
    }
    return transpileProgram(front.program, options);
}

} // namespace plugit::core::datit
