#include "plugit/core/datit/DatitVm.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace plugit::core::datit {

void DatitVmInstance::setSharedDataBank(std::shared_ptr<SharedDataBank> bank)
{
    sharedBank_ = std::move(bank);
}

void DatitVmInstance::prepare(
    std::shared_ptr<const DatitBytecodeProgram> program,
    double sampleRate,
    size_t /*maxSubBlockSize*/)
{
    program_ = std::move(program);
    baseSampleRate_ = std::max(8000.0, sampleRate);
    globalSampleIndex_ = 0;
    telemetry_ = VmTelemetrySnapshot{};

    if (!program_)
        return;

    oversampleFactor_ = (program_->meta.oversampleFactor == 2 || program_->meta.oversampleFactor == 4)
        ? program_->meta.oversampleFactor : 1u;
    activeSampleRate_ = baseSampleRate_ * static_cast<double>(oversampleFactor_);

    regStrideF_ = std::max<uint32_t>(32u, program_->maxFloatRegisters);
    regStrideI_ = std::max<uint32_t>(32u, program_->maxIntRegisters);
    localStride_ = std::max<uint32_t>(16u, program_->maxLocals);

    regF_.assign(static_cast<size_t>(kMaxCallDepth) * regStrideF_, 0.0);
    regI_.assign(static_cast<size_t>(kMaxCallDepth) * regStrideI_, 0);
    localsF_.assign(static_cast<size_t>(kMaxCallDepth) * localStride_, 0.0);
    localsI_.assign(static_cast<size_t>(kMaxCallDepth) * localStride_, 0);

    params_.resize(std::max<size_t>(1, program_->params.size()), 0.0);
    for (size_t i = 0; i < program_->params.size(); ++i)
        params_[i] = program_->params[i].defaultVal;

    portIn_.assign(std::max<size_t>(2, program_->numInputPorts), 0.0);
    portOut_.assign(std::max<size_t>(2, program_->numOutputPorts), 0.0);
    statesF_.assign(std::max<size_t>(1, program_->numScalarStateSlots), 0.0);
    statesI_.assign(std::max<size_t>(1, program_->numScalarStateSlots), 0);
    historyPrev_.assign(std::max<size_t>(1, program_->numHistorySlots), 0.0);
    historyNext_.assign(std::max<size_t>(1, program_->numHistorySlots), 0.0);
    z1Values_.assign(std::max<size_t>(1, program_->numZ1Slots), 0.0);
    z1Initialized_.assign(std::max<size_t>(1, program_->numZ1Slots), 0);
    retSlots_.fill(0.0);

    buffers_.resize(program_->buffers.size());
    sharedTableSlots_.resize(program_->buffers.size());
    auto resolveCap = [&](const CompiledBufferDesc& desc) noexcept -> uint32_t {
        if (!desc.scalesWithSampleRate)
            return desc.capacity;
        const int64_t scaled = static_cast<int64_t>(std::llround(desc.capacityPerHz * activeSampleRate_ + desc.capacityBaseOffset));
        return static_cast<uint32_t>(std::clamp<int64_t>(scaled, 1, 16777216));
    };
    for (size_t i = 0; i < program_->buffers.size(); ++i) {
        const auto& desc = program_->buffers[i];
        const uint32_t cap = resolveCap(desc);
        if (desc.isShared) {
            if (sharedBank_) {
                sharedTableSlots_[i] = sharedBank_->getOrCreate(desc.name, cap);
            } else {
                sharedTableSlots_[i] = std::make_shared<SharedTableSlot>();
                sharedTableSlots_[i]->ensureAllocated(cap);
            }
            buffers_[i].prepare(4); // Tiny dummy slot so index alignment holds
        } else {
            sharedTableSlots_[i].reset();
            buffers_[i].prepare(cap);
            if (!desc.initialData.empty()) {
                const size_t n = std::min(desc.initialData.size(), buffers_[i].samples.size());
                std::copy_n(desc.initialData.begin(), n, buffers_[i].samples.begin());
            }
        }
    }

    const size_t nStateful = program_->statefulSlots.size();
    tapDelays_.resize(nStateful);
    svfKernels_.resize(nStateful);
    biquadKernels_.resize(nStateful);
    onePoleKernels_.resize(nStateful);
    onePoleHpKernels_.resize(nStateful);
    phasorKernels_.resize(nStateful);
    slewKernels_.resize(nStateful);
    noiseKernels_.resize(nStateful);
    sahKernels_.resize(nStateful);
    dcBlockKernels_.resize(nStateful);
    deltaKernels_.resize(nStateful);
    cycleKernels_.resize(nStateful);

    for (size_t i = 0; i < nStateful; ++i) {
        if (program_->statefulSlots[i].kind == StatefulBuiltinKind::DelayTap)
            tapDelays_[i].prepare(program_->statefulSlots[i].capacity);
        noiseKernels_[i].reset(0x9E3779B9u + static_cast<uint32_t>(i) * 2654435761u);
    }

    spectralRunners_.resize(program_->spectralInstances.size());
    for (size_t i = 0; i < program_->spectralInstances.size(); ++i) {
        const auto& si = program_->spectralInstances[i];
        spectralRunners_[i].prepare(activeSampleRate_, si.frameSize, si.overlap);
    }

    maxProfiledLine_ = 1;
    for (const auto& sp : program_->pcToSpan)
        maxProfiledLine_ = std::max(maxProfiledLine_, sp.begin.line);
    lineAccumSize_ = static_cast<size_t>(maxProfiledLine_) + 1u;
    lineAccumNs_ = std::make_unique<std::atomic<uint64_t>[]>(lineAccumSize_);
    for (size_t i = 0; i < lineAccumSize_; ++i)
        lineAccumNs_[i].store(0, std::memory_order_relaxed);
    profiledSampleCount_.store(0, std::memory_order_relaxed);

    reset();
    evaluateLatencyInternal();
}

void DatitVmInstance::copyCompatibleStateFrom(const DatitVmInstance& prev) noexcept
{
    if (!program_ || !prev.program_)
        return;

    for (const auto& ns : program_->states) {
        for (const auto& ps : prev.program_->states) {
            if (ps.name != ns.name || ps.isHistory != ns.isHistory
                || ps.type != ns.type || ps.fieldCount != ns.fieldCount)
                continue;
            if (ns.isHistory) {
                if (ns.baseSlot < historyPrev_.size() && ps.baseSlot < prev.historyPrev_.size()) {
                    historyPrev_[ns.baseSlot] = dsp_detail::sanitizeSample(prev.historyPrev_[ps.baseSlot]);
                    historyNext_[ns.baseSlot] = dsp_detail::sanitizeSample(prev.historyNext_[ps.baseSlot]);
                }
            } else {
                const bool isI = (ns.type.kind == TypeKind::Int || ns.type.kind == TypeKind::Bool);
                for (uint32_t f = 0; f < ns.fieldCount; ++f) {
                    const uint32_t nSlot = ns.baseSlot + f;
                    const uint32_t pSlot = ps.baseSlot + f;
                    if (isI) {
                        if (nSlot < statesI_.size() && pSlot < prev.statesI_.size())
                            statesI_[nSlot] = prev.statesI_[pSlot];
                    } else {
                        if (nSlot < statesF_.size() && pSlot < prev.statesF_.size())
                            statesF_[nSlot] = dsp_detail::sanitizeSample(prev.statesF_[pSlot]);
                    }
                }
            }
            break;
        }
    }

    for (size_t i = 0; i < program_->buffers.size() && i < buffers_.size(); ++i) {
        const auto& nb = program_->buffers[i];
        if (nb.isTable || nb.isShared)
            continue;
        for (size_t j = 0; j < prev.program_->buffers.size() && j < prev.buffers_.size(); ++j) {
            const auto& pb = prev.program_->buffers[j];
            if (pb.name == nb.name && pb.isDelay == nb.isDelay && pb.isData == nb.isData
                && !pb.isTable && !pb.isShared
                && prev.buffers_[j].samples.size() == buffers_[i].samples.size()
                && !buffers_[i].samples.empty())
            {
                std::copy_n(prev.buffers_[j].samples.begin(), buffers_[i].samples.size(), buffers_[i].samples.begin());
                buffers_[i].writePos = prev.buffers_[j].writePos % static_cast<uint32_t>(buffers_[i].samples.size());
                break;
            }
        }
    }
}

void DatitVmInstance::resetRealtimeStateOnly() noexcept
{
    globalSampleIndex_ = 0;
    std::fill(statesF_.begin(), statesF_.end(), 0.0);
    std::fill(statesI_.begin(), statesI_.end(), 0);
    std::fill(historyPrev_.begin(), historyPrev_.end(), 0.0);
    std::fill(historyNext_.begin(), historyNext_.end(), 0.0);
    std::fill(z1Values_.begin(), z1Values_.end(), 0.0);
    std::fill(z1Initialized_.begin(), z1Initialized_.end(), 0);
    for (size_t i = 0; i < buffers_.size(); ++i) {
        if (program_ && i < program_->buffers.size() && program_->buffers[i].isTable)
            continue; // Preserve immutable LUT tables across reset()
        buffers_[i].reset();
    }
    for (auto& d : tapDelays_) d.reset();
    for (auto& k : svfKernels_) k.reset();
    for (auto& k : biquadKernels_) k.reset();
    for (auto& k : onePoleKernels_) k.reset();
    for (auto& k : onePoleHpKernels_) k.reset();
    for (auto& k : phasorKernels_) k.reset();
    for (auto& k : slewKernels_) k.reset();
    for (auto& k : sahKernels_) k.reset();
    for (auto& k : dcBlockKernels_) k.reset();
    for (auto& k : deltaKernels_) k.reset();
    for (auto& k : cycleKernels_) k.reset();
    for (auto& sp : spectralRunners_) sp.reset();
    for (auto& ch : osInputFilters_)
        for (auto& st : ch) st.reset();
    for (auto& ch : osOutputFilters_)
        for (auto& st : ch) st.reset();
}

void DatitVmInstance::reset() noexcept
{
    resetRealtimeStateOnly();
    runInitInternal();
}

void DatitVmInstance::setSampleRate(double sampleRate) noexcept
{
    try {
        baseSampleRate_ = std::max(8000.0, sampleRate);
        activeSampleRate_ = baseSampleRate_ * static_cast<double>(oversampleFactor_);
        if (program_) {
            for (size_t i = 0; i < buffers_.size() && i < program_->buffers.size(); ++i) {
                const auto& desc = program_->buffers[i];
                if (!desc.scalesWithSampleRate)
                    continue;
                const int64_t scaled = static_cast<int64_t>(std::llround(desc.capacityPerHz * activeSampleRate_ + desc.capacityBaseOffset));
                const uint32_t newCap = static_cast<uint32_t>(std::clamp<int64_t>(scaled, 1, 16777216));
                if (desc.isShared && sharedTableSlots_[i]) {
                    sharedTableSlots_[i]->ensureAllocated(newCap);
                } else if (!desc.isShared && buffers_[i].samples.size() != newCap) {
                    buffers_[i].prepare(newCap);
                    if (!desc.initialData.empty()) {
                        const size_t n = std::min(desc.initialData.size(), buffers_[i].samples.size());
                        std::copy_n(desc.initialData.begin(), n, buffers_[i].samples.begin());
                    }
                }
            }
        }
        for (size_t i = 0; i < spectralRunners_.size() && program_ && i < program_->spectralInstances.size(); ++i) {
            const auto& si = program_->spectralInstances[i];
            spectralRunners_[i].prepare(activeSampleRate_, si.frameSize, si.overlap);
        }
        runInitInternal();
        evaluateLatencyInternal();
    } catch (...) {}
}

void DatitVmInstance::setParam(uint32_t slot, float plainValue) noexcept
{
    if (slot < params_.size() && program_ && slot < program_->params.size()) {
        const auto& p = program_->params[slot];
        double v = std::clamp(static_cast<double>(plainValue), p.minVal, p.maxVal);
        if (p.step > 0.0) {
            v = p.minVal + std::round((v - p.minVal) / p.step) * p.step;
            v = std::clamp(v, p.minVal, p.maxVal);
        }
        params_[slot] = v;
    }
}

float DatitVmInstance::getParam(uint32_t slot) const noexcept
{
    return (slot < params_.size()) ? static_cast<float>(params_[slot]) : 0.0f;
}

void DatitVmInstance::evaluateLatencyInternal() noexcept
{
    if (!program_) {
        telemetry_.reportedLatencySamples = 0;
        return;
    }
    if (program_->hasExplicitLatency) {
        if (program_->latencyRange.endPc > program_->latencyRange.beginPc) {
            uint32_t budget = kMaxInstructionsPerStage;
            loopDepth_ = 0;
            const auto res = executeRange(program_->latencyRange.beginPc, program_->latencyRange.endPc, 0, budget);
            telemetry_.reportedLatencySamples = static_cast<uint32_t>(std::max<int64_t>(0, static_cast<int64_t>(std::llround(res.retF))));
        } else {
            telemetry_.reportedLatencySamples = program_->evaluatedConstantLatency;
        }
        return;
    }
    telemetry_.reportedLatencySamples = program_->spectralMaxLatencySamples;
}

void DatitVmInstance::setProfilingEnabled(bool enabled) noexcept
{
    if (enabled && !profilingEnabled_.load(std::memory_order_relaxed)) {
        if (lineAccumNs_) {
            for (size_t i = 0; i < lineAccumSize_; ++i)
                lineAccumNs_[i].store(0, std::memory_order_relaxed);
        }
        profiledSampleCount_.store(0, std::memory_order_relaxed);
    }
    profilingEnabled_.store(enabled, std::memory_order_relaxed);
}

void DatitVmInstance::readLineProfile(std::vector<std::pair<uint32_t, double>>& outNsPerSample) const
{
    outNsPerSample.clear();
    if (!lineAccumNs_) return;
    const uint64_t n = std::max<uint64_t>(1, profiledSampleCount_.load(std::memory_order_relaxed));
    for (uint32_t line = 1; line < static_cast<uint32_t>(lineAccumSize_); ++line) {
        const uint64_t v = lineAccumNs_[line].load(std::memory_order_relaxed);
        if (v > 0)
            outNsPerSample.emplace_back(line, static_cast<double>(v) / static_cast<double>(n));
    }
}

void DatitVmInstance::runInitInternal() noexcept
{
    if (!program_ || program_->initRange.endPc <= program_->initRange.beginPc)
        return;
    sharedLoopBudgetLeft_ = kMaxInstructionsPerStage;
    uint32_t budget = kMaxInstructionsPerStage;
    loopDepth_ = 0;
    executeRange(program_->initRange.beginPc, program_->initRange.endPc, 0, budget);
    // Latch any initial history assignments into historyPrev_ so sample 0 prev(h) matches initializer
    std::copy(historyNext_.begin(), historyNext_.end(), historyPrev_.begin());
}

void DatitVmInstance::executeStatefulOp(const Instruction& ins, uint32_t regBaseF, uint32_t regBaseI, uint32_t frameIdx, uint32_t& budget) noexcept
{
    auto rF = [&](uint32_t idx) noexcept -> double& { return regF_[regBaseF + idx]; };
    auto rI = [&](uint32_t idx) noexcept -> int64_t& { return regI_[regBaseI + idx]; };
    const uint32_t slot = ins.imm;

    switch (ins.op) {
    case OpCode::Z1Step:
        if (slot < z1Values_.size()) {
            double out = z1Values_[slot];
            if (z1Initialized_[slot] == 0) {
                out = (ins.b != 0xFFFFu) ? rF(ins.b) : 0.0;
                z1Initialized_[slot] = 1;
            }
            z1Values_[slot] = dsp_detail::sanitizeSample(rF(ins.a));
            rF(ins.dst) = out;
        } else {
            rF(ins.dst) = 0.0;
        }
        break;
    case OpCode::DelayWrite:
        if (ins.dst < buffers_.size())
            buffers_[ins.dst].writeNext(rF(ins.a));
        break;
    case OpCode::DelayReadLin:
        rF(ins.dst) = (slot < buffers_.size()) ? buffers_[slot].readLinear(rF(ins.a)) : 0.0;
        break;
    case OpCode::DelayReadClamped:
        rF(ins.dst) = (slot < buffers_.size()) ? buffers_[slot].readLinearClamped(rF(ins.a)) : 0.0;
        break;
    case OpCode::DelayReadCubic:
        rF(ins.dst) = (slot < buffers_.size()) ? buffers_[slot].readCubic(rF(ins.a)) : 0.0;
        break;
    case OpCode::DelayTap:
        if (slot < tapDelays_.size()) {
            const double inVal = rF(ins.a);
            const double maxD = std::max(1.0, rF(ins.a + 1));
            const double delSamples = std::clamp(rF(ins.a + 2), 0.0, maxD);
            tapDelays_[slot].writeNext(inVal);
            rF(ins.dst) = tapDelays_[slot].readLinear(delSamples);
        } else {
            rF(ins.dst) = 0.0;
        }
        break;
    case OpCode::SvfStep:
        rF(ins.dst) = (slot < svfKernels_.size())
            ? svfKernels_[slot].process(rF(ins.a), rF(ins.a + 1), rF(ins.a + 2), rI(ins.b), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::BiquadStep:
        rF(ins.dst) = (slot < biquadKernels_.size())
            ? biquadKernels_[slot].process(rF(ins.a), rF(ins.a + 1), rF(ins.a + 2), rF(ins.a + 3), rI(ins.b), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::OnePoleStep:
    case OpCode::LowpassStep:
        rF(ins.dst) = (slot < onePoleKernels_.size())
            ? onePoleKernels_[slot].process(rF(ins.a), rF(ins.b), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::HighpassStep:
        rF(ins.dst) = (slot < onePoleHpKernels_.size())
            ? onePoleHpKernels_[slot].process(rF(ins.a), rF(ins.b), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::DcBlockStep:
        rF(ins.dst) = (slot < dcBlockKernels_.size())
            ? dcBlockKernels_[slot].process(rF(ins.a), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::DeltaStep:
        rF(ins.dst) = (slot < deltaKernels_.size())
            ? deltaKernels_[slot].process(rF(ins.a))
            : 0.0;
        break;
    case OpCode::CycleStep:
        rF(ins.dst) = (slot < cycleKernels_.size())
            ? cycleKernels_[slot].process(rF(ins.a), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::PhasorStep: {
        const bool rst = (ins.b != 0xFFFFu) && (rI(ins.b) != 0);
        rF(ins.dst) = (slot < phasorKernels_.size())
            ? phasorKernels_[slot].process(rF(ins.a), rst, activeSampleRate_)
            : 0.0;
        break;
    }
    case OpCode::SlewStep:
        rF(ins.dst) = (slot < slewKernels_.size())
            ? slewKernels_[slot].process(rF(ins.a), rF(ins.a + 1), rF(ins.a + 2), activeSampleRate_)
            : 0.0;
        break;
    case OpCode::NoiseStep:
        rF(ins.dst) = (slot < noiseKernels_.size()) ? noiseKernels_[slot].nextWhite() : 0.0;
        break;
    case OpCode::SahStep:
        rF(ins.dst) = (slot < sahKernels_.size())
            ? sahKernels_[slot].process(rF(ins.a), rI(ins.b) != 0)
            : 0.0;
        break;
    case OpCode::SpectralStep: {
        if (slot < spectralRunners_.size() && program_ && slot < program_->spectralInstances.size()) {
            const uint32_t declIdx = program_->spectralInstances[slot].declIndex;
            if (declIdx < program_->spectralDecls.size() && frameIdx + 1 < kMaxCallDepth) {
                const auto& decl = program_->spectralDecls[declIdx];
                rF(ins.dst) = spectralRunners_[slot].processSample(rF(ins.a),
                    [&](uint32_t bin, uint32_t bins, double freqHz, double& mag, double& ph) noexcept {
                        curSpectralBin_ = bin;
                        curSpectralBins_ = bins;
                        curSpectralFreq_ = freqHz;
                        curSpectralMag_ = mag;
                        curSpectralPhase_ = ph;
                        uint32_t subBudget = kMaxInstructionsPerStage;
                        executeRange(decl.bodyRange.beginPc, decl.bodyRange.endPc, frameIdx + 1, subBudget);
                        (void)budget;
                        mag = curSpectralMag_;
                        ph = curSpectralPhase_;
                    });
                break;
            }
        }
        rF(ins.dst) = rF(ins.a);
        break;
    }
    default:
        break;
    }
}

DatitVmInstance::ExecResult DatitVmInstance::executeRange(
    uint32_t startPc, uint32_t endPc, uint32_t frameIdx, uint32_t& budget) noexcept
{
    ExecResult res{};
    if (!program_ || frameIdx >= kMaxCallDepth) {
        telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::CallStackOverflow);
        return res;
    }

    const uint32_t regBaseF = frameIdx * regStrideF_;
    const uint32_t regBaseI = frameIdx * regStrideI_;
    const uint32_t locBase = frameIdx * localStride_;

    double* const rf = regF_.data() + regBaseF;
    int64_t* const ri = regI_.data() + regBaseI;
    auto rF = [&](uint32_t idx) noexcept -> double& { return rf[idx]; };
    auto rI = [&](uint32_t idx) noexcept -> int64_t& { return ri[idx]; };
    const auto& code = program_->code;
    const auto& cF = program_->constFloatPool;
    const auto& cI = program_->constIntPool;

    const bool profileOn = (frameIdx == 0) && profilingEnabled_.load(std::memory_order_relaxed);
    uint32_t lastProfLine = 0;
    std::chrono::steady_clock::time_point lineStart{};
    if (profileOn)
        lineStart = std::chrono::steady_clock::now();

    uint64_t executedHere = 0;
    uint32_t pc = startPc;
    while (pc < endPc && pc < code.size()) {
        if (budget == 0) {
            telemetry_.totalInstructionsExecuted += executedHere;
            telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::InstructionBudgetExceeded);
            return res;
        }
        --budget;
        ++executedHere;

        const uint32_t curPc = pc++;
        if (profileOn && curPc < program_->pcToSpan.size()) {
            const uint32_t ln = program_->pcToSpan[curPc].begin.line;
            if (ln != 0 && ln != lastProfLine) {
                const auto now = std::chrono::steady_clock::now();
                if (lineAccumNs_ && lastProfLine > 0 && lastProfLine < lineAccumSize_) {
                    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now - lineStart).count();
                    if (ns > 0) lineAccumNs_[lastProfLine].fetch_add(static_cast<uint64_t>(ns), std::memory_order_relaxed);
                }
                lastProfLine = ln;
                lineStart = now;
            }
        }
        const Instruction& ins = code[curPc];
        switch (ins.op) {
        case OpCode::Nop: break;
        case OpCode::LoadConstF:   rF(ins.dst) = (ins.imm < cF.size()) ? cF[ins.imm] : 0.0; break;
        case OpCode::LoadConstI:   rI(ins.dst) = (ins.imm < cI.size()) ? cI[ins.imm] : 0; break;
        case OpCode::LoadConstB:   rI(ins.dst) = (ins.imm != 0) ? 1 : 0; break;
        case OpCode::Move:         rF(ins.dst) = rF(ins.a); break;
        case OpCode::MoveI:        rI(ins.dst) = rI(ins.a); break;
        case OpCode::LoadParam:    rF(ins.dst) = (ins.imm < params_.size()) ? params_[ins.imm] : 0.0; break;
        case OpCode::LoadPortIn:   rF(ins.dst) = (ins.imm < portIn_.size()) ? portIn_[ins.imm] : 0.0; break;
        case OpCode::StorePortOut: if (ins.dst < portOut_.size()) portOut_[ins.dst] = rF(ins.a); break;
        case OpCode::LoadLocal:    rF(ins.dst) = localsF_[locBase + ins.imm]; break;
        case OpCode::StoreLocal:   localsF_[locBase + ins.dst] = rF(ins.a); break;
        case OpCode::LoadLocalI:   rI(ins.dst) = localsI_[locBase + ins.imm]; break;
        case OpCode::StoreLocalI:  localsI_[locBase + ins.dst] = rI(ins.a); break;
        case OpCode::LoadState:    rF(ins.dst) = (ins.imm < statesF_.size()) ? statesF_[ins.imm] : 0.0; break;
        case OpCode::StoreState:   if (ins.dst < statesF_.size()) statesF_[ins.dst] = rF(ins.a); break;
        case OpCode::LoadStateI:   rI(ins.dst) = (ins.imm < statesI_.size()) ? statesI_[ins.imm] : 0; break;
        case OpCode::StoreStateI:  if (ins.dst < statesI_.size()) statesI_[ins.dst] = rI(ins.a); break;
        case OpCode::LoadHistoryPrev: rF(ins.dst) = (ins.imm < historyPrev_.size()) ? historyPrev_[ins.imm] : 0.0; break;
        case OpCode::StoreHistory: if (ins.dst < historyNext_.size()) historyNext_[ins.dst] = rF(ins.a); break;
        case OpCode::LoadSysVarF:
            if (ins.imm == 0)      rF(ins.dst) = activeSampleRate_;
            else if (ins.imm == 1) rF(ins.dst) = 1.0 / activeSampleRate_;
            else if (ins.imm == 2) rF(ins.dst) = 0.5 * activeSampleRate_;
            else if (ins.imm == 4) rF(ins.dst) = dsp_detail::kPi;
            else if (ins.imm == 5) rF(ins.dst) = dsp_detail::kTau;
            else if (ins.imm == 8) rF(ins.dst) = dsp_detail::kPi * 0.5;
            else                   rF(ins.dst) = 2.71828182845904523536;
            break;
        case OpCode::LoadSysVarI:
            rI(ins.dst) = (ins.imm == 3) ? static_cast<int64_t>(globalSampleIndex_) : 64;
            break;

        case OpCode::AddF: rF(ins.dst) = rF(ins.a) + rF(ins.b); break;
        case OpCode::SubF: rF(ins.dst) = rF(ins.a) - rF(ins.b); break;
        case OpCode::MulF: rF(ins.dst) = rF(ins.a) * rF(ins.b); break;
        case OpCode::DivF: rF(ins.dst) = (rF(ins.b) != 0.0) ? (rF(ins.a) / rF(ins.b)) : 0.0; break;
        case OpCode::ModF: rF(ins.dst) = (rF(ins.b) != 0.0) ? std::fmod(rF(ins.a), rF(ins.b)) : 0.0; break;
        case OpCode::NegF: rF(ins.dst) = -rF(ins.a); break;

        case OpCode::AddI:   rI(ins.dst) = rI(ins.a) + rI(ins.b); break;
        case OpCode::SubI:   rI(ins.dst) = rI(ins.a) - rI(ins.b); break;
        case OpCode::MulI:   rI(ins.dst) = rI(ins.a) * rI(ins.b); break;
        case OpCode::DivI: {
            const int64_t a = rI(ins.a), b = rI(ins.b);
            rI(ins.dst) = (b == 0) ? 0 : ((a == std::numeric_limits<int64_t>::min() && b == -1) ? a : (a / b));
            break;
        }
        case OpCode::ModI: {
            const int64_t a = rI(ins.a), b = rI(ins.b);
            rI(ins.dst) = (b == 0 || (a == std::numeric_limits<int64_t>::min() && b == -1)) ? 0 : (a % b);
            break;
        }
        case OpCode::NegI:   rI(ins.dst) = -rI(ins.a); break;
        case OpCode::BitAnd: rI(ins.dst) = rI(ins.a) & rI(ins.b); break;
        case OpCode::BitOr:  rI(ins.dst) = rI(ins.a) | rI(ins.b); break;
        case OpCode::BitXor: rI(ins.dst) = rI(ins.a) ^ rI(ins.b); break;
        case OpCode::Shl:    rI(ins.dst) = rI(ins.a) << (rI(ins.b) & 31); break;
        case OpCode::Shr:    rI(ins.dst) = rI(ins.a) >> (rI(ins.b) & 31); break;
        case OpCode::BitNot: rI(ins.dst) = ~rI(ins.a); break;

        case OpCode::IntToFloat: rF(ins.dst) = static_cast<double>(rI(ins.a)); break;
        case OpCode::FloatToInt: rI(ins.dst) = static_cast<int64_t>(rF(ins.a)); break;
        case OpCode::ToBool:     rI(ins.dst) = (ins.flags != 0) ? (rI(ins.a) != 0 ? 1 : 0) : (rF(ins.a) != 0.0 ? 1 : 0); break;
        case OpCode::LogicalNot: rI(ins.dst) = (rI(ins.a) == 0) ? 1 : 0; break;

        case OpCode::EqF:  rI(ins.dst) = (rF(ins.a) == rF(ins.b)) ? 1 : 0; break;
        case OpCode::NeqF: rI(ins.dst) = (rF(ins.a) != rF(ins.b)) ? 1 : 0; break;
        case OpCode::LtF:  rI(ins.dst) = (rF(ins.a) <  rF(ins.b)) ? 1 : 0; break;
        case OpCode::LeF:  rI(ins.dst) = (rF(ins.a) <= rF(ins.b)) ? 1 : 0; break;
        case OpCode::GtF:  rI(ins.dst) = (rF(ins.a) >  rF(ins.b)) ? 1 : 0; break;
        case OpCode::GeF:  rI(ins.dst) = (rF(ins.a) >= rF(ins.b)) ? 1 : 0; break;
        case OpCode::EqI:  rI(ins.dst) = (rI(ins.a) == rI(ins.b)) ? 1 : 0; break;
        case OpCode::NeqI: rI(ins.dst) = (rI(ins.a) != rI(ins.b)) ? 1 : 0; break;
        case OpCode::LtI:  rI(ins.dst) = (rI(ins.a) <  rI(ins.b)) ? 1 : 0; break;
        case OpCode::LeI:  rI(ins.dst) = (rI(ins.a) <= rI(ins.b)) ? 1 : 0; break;
        case OpCode::GtI:  rI(ins.dst) = (rI(ins.a) >  rI(ins.b)) ? 1 : 0; break;
        case OpCode::GeI:  rI(ins.dst) = (rI(ins.a) >= rI(ins.b)) ? 1 : 0; break;
        case OpCode::SelectF: rF(ins.dst) = (rI(ins.imm) != 0) ? rF(ins.a) : rF(ins.b); break;
        case OpCode::SelectI: rI(ins.dst) = (rI(ins.imm) != 0) ? rI(ins.a) : rI(ins.b); break;

        case OpCode::Jump:        pc = ins.imm; break;
        case OpCode::JumpIfFalse: if (rI(ins.a) == 0) pc = ins.imm; break;
        case OpCode::JumpIfTrue:  if (rI(ins.a) != 0) pc = ins.imm; break;
        case OpCode::LoopGuardInit:
            if (loopDepth_ < kMaxLoopNesting)
                loopCounters_[loopDepth_++] = std::max(1u, ins.imm);
            break;
        case OpCode::LoopGuardStep:
            if (loopDepth_ > 0) {
                uint32_t& c = loopCounters_[loopDepth_ - 1];
                if (c == 0) {
                    --loopDepth_;
                    telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::LoopGuardTriggered);
                    pc = ins.imm;
                } else {
                    --c;
                }
            }
            break;
        case OpCode::StoreRetSlot:
            if (ins.dst < retSlots_.size()) retSlots_[ins.dst] = rF(ins.a);
            break;
        case OpCode::LoadRetSlot:
            rF(ins.dst) = (ins.imm < retSlots_.size()) ? retSlots_[ins.imm] : 0.0;
            break;
        case OpCode::SharedLoopTick:
            if (sharedLoopBudgetLeft_ == 0) {
                telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::LoopGuardTriggered);
                if (telemetry_.offendingLoopLine == 0)
                    telemetry_.offendingLoopLine = ins.dst;
                pc = ins.imm;
            } else {
                --sharedLoopBudgetLeft_;
            }
            break;
        case OpCode::LoadSpectralVar:
            if (ins.imm == 0)      rI(ins.dst) = static_cast<int64_t>(curSpectralBin_);
            else if (ins.imm == 1) rI(ins.dst) = static_cast<int64_t>(curSpectralBins_);
            else if (ins.imm == 2) rF(ins.dst) = curSpectralFreq_;
            else if (ins.imm == 3) rF(ins.dst) = curSpectralMag_;
            else                   rF(ins.dst) = curSpectralPhase_;
            break;
        case OpCode::StoreSpectralVar:
            if (ins.dst == 3)      curSpectralMag_ = rF(ins.a);
            else if (ins.dst == 4) curSpectralPhase_ = rF(ins.a);
            break;
        case OpCode::CallFn: {
            if (ins.imm >= program_->functions.size() || frameIdx + 1 >= kMaxCallDepth) {
                telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::CallStackOverflow);
                break;
            }
            const auto& fn = program_->functions[ins.imm];
            const uint32_t nextBaseF = (frameIdx + 1) * regStrideF_;
            const uint32_t nextBaseI = (frameIdx + 1) * regStrideI_;
            uint16_t fOff = 0, iOff = 0;
            for (size_t k = 0; k < fn.paramIsInt.size(); ++k) {
                if (fn.paramIsInt[k]) {
                    regI_[nextBaseI + iOff] = regI_[regBaseI + ins.b + iOff];
                    ++iOff;
                } else {
                    regF_[nextBaseF + fOff] = regF_[regBaseF + ins.a + fOff];
                    ++fOff;
                }
            }
            const auto calleeRes = executeRange(fn.code.beginPc, fn.code.endPc, frameIdx + 1, budget);
            if (ins.flags != 0) rI(ins.dst) = calleeRes.retI;
            else                rF(ins.dst) = calleeRes.retF;
            break;
        }
        case OpCode::RetVal:  telemetry_.totalInstructionsExecuted += executedHere; res.retF = rF(ins.a); return res;
        case OpCode::RetValI: telemetry_.totalInstructionsExecuted += executedHere; res.retI = rI(ins.a); return res;
        case OpCode::RetVoid: telemetry_.totalInstructionsExecuted += executedHere; return res;

        case OpCode::Sin:   rF(ins.dst) = std::sin(rF(ins.a)); break;
        case OpCode::Cos:   rF(ins.dst) = std::cos(rF(ins.a)); break;
        case OpCode::Tan:   rF(ins.dst) = std::tan(rF(ins.a)); break;
        case OpCode::Asin:  rF(ins.dst) = std::asin(std::clamp(rF(ins.a), -1.0, 1.0)); break;
        case OpCode::Acos:  rF(ins.dst) = std::acos(std::clamp(rF(ins.a), -1.0, 1.0)); break;
        case OpCode::Atan:  rF(ins.dst) = std::atan(rF(ins.a)); break;
        case OpCode::Atan2: rF(ins.dst) = std::atan2(rF(ins.a), rF(ins.b)); break;
        case OpCode::Sinh:  rF(ins.dst) = std::sinh(std::clamp(rF(ins.a), -20.0, 20.0)); break;
        case OpCode::Cosh:  rF(ins.dst) = std::cosh(std::clamp(rF(ins.a), -20.0, 20.0)); break;
        case OpCode::Tanh:  rF(ins.dst) = std::tanh(rF(ins.a)); break;
        case OpCode::Exp:   rF(ins.dst) = std::exp(std::clamp(rF(ins.a), -40.0, 40.0)); break;
        case OpCode::Exp2:  rF(ins.dst) = std::exp2(std::clamp(rF(ins.a), -40.0, 40.0)); break;
        case OpCode::Log:   rF(ins.dst) = std::log(std::max(1.0e-12, rF(ins.a))); break;
        case OpCode::Log2:  rF(ins.dst) = std::log2(std::max(1.0e-12, rF(ins.a))); break;
        case OpCode::Log10: rF(ins.dst) = std::log10(std::max(1.0e-12, rF(ins.a))); break;
        case OpCode::Pow: {
            const double b = rF(ins.a);
            rF(ins.dst) = (b == 2.0) ? std::exp2(std::clamp(rF(ins.b), -40.0, 40.0))
                                     : std::pow(std::max(0.0, b), rF(ins.b));
            break;
        }
        case OpCode::Hypot: rF(ins.dst) = std::hypot(rF(ins.a), rF(ins.b)); break;
        case OpCode::Sqrt:  rF(ins.dst) = std::sqrt(std::max(0.0, rF(ins.a))); break;
        case OpCode::Abs:   rF(ins.dst) = std::abs(rF(ins.a)); break;
        case OpCode::Floor: rF(ins.dst) = std::floor(rF(ins.a)); break;
        case OpCode::Ceil:  rF(ins.dst) = std::ceil(rF(ins.a)); break;
        case OpCode::Round: rF(ins.dst) = std::round(rF(ins.a)); break;
        case OpCode::Trunc: rF(ins.dst) = std::trunc(rF(ins.a)); break;
        case OpCode::Fract: rF(ins.dst) = rF(ins.a) - std::floor(rF(ins.a)); break;
        case OpCode::Sign:  rF(ins.dst) = (rF(ins.a) > 0.0) ? 1.0 : ((rF(ins.a) < 0.0) ? -1.0 : 0.0); break;
        case OpCode::MinF:  rF(ins.dst) = std::min(rF(ins.a), rF(ins.b)); break;
        case OpCode::MaxF:  rF(ins.dst) = std::max(rF(ins.a), rF(ins.b)); break;
        case OpCode::MinI:  rI(ins.dst) = std::min(rI(ins.a), rI(ins.b)); break;
        case OpCode::MaxI:  rI(ins.dst) = std::max(rI(ins.a), rI(ins.b)); break;
        case OpCode::ClampF: {
            const double lo = std::min(rF(ins.a + 1), rF(ins.a + 2));
            const double hi = std::max(rF(ins.a + 1), rF(ins.a + 2));
            rF(ins.dst) = std::clamp(rF(ins.a), lo, hi);
            break;
        }
        case OpCode::MixF:
            rF(ins.dst) = rF(ins.a) + (rF(ins.a + 1) - rF(ins.a)) * rF(ins.a + 2);
            break;
        case OpCode::SmoothstepF: {
            const double e0 = rF(ins.a), e1 = rF(ins.a + 1);
            const double t = std::clamp((rF(ins.a + 2) - e0) / std::max(1.0e-12, e1 - e0), 0.0, 1.0);
            rF(ins.dst) = t * t * (3.0 - 2.0 * t);
            break;
        }
        case OpCode::WrapF: rF(ins.dst) = dsp_detail::wrapRange(rF(ins.a), rF(ins.a + 1), rF(ins.a + 2)); break;
        case OpCode::FoldF: rF(ins.dst) = dsp_detail::foldRange(rF(ins.a), rF(ins.a + 1), rF(ins.a + 2)); break;
        case OpCode::Mtof:  rF(ins.dst) = 440.0 * std::pow(2.0, (rF(ins.a) - 69.0) / 12.0); break;
        case OpCode::Ftom:  rF(ins.dst) = 69.0 + 12.0 * std::log2(std::max(1.0e-6, rF(ins.a)) / 440.0); break;
        case OpCode::Dbtoa: rF(ins.dst) = std::pow(10.0, rF(ins.a) / 20.0); break;
        case OpCode::Atodb: rF(ins.dst) = 20.0 * std::log10(std::max(1.0e-7, rF(ins.a))); break;

        case OpCode::BufReadIdx:
        case OpCode::TableReadIdx: {
            bool oob = false;
            rF(ins.dst) = (ins.imm < buffers_.size()) ? buffers_[ins.imm].readAtIndex(rI(ins.a), oob) : 0.0;
            if (oob) telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::IndexOutOfBounds);
            break;
        }
        case OpCode::BufWriteIdx: {
            bool oob = false;
            if (ins.dst < buffers_.size()) buffers_[ins.dst].writeAtIndex(rI(ins.a), rF(ins.b), oob);
            if (oob) telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::IndexOutOfBounds);
            break;
        }
        case OpCode::BufReadWrap:
            rF(ins.dst) = (ins.imm < buffers_.size()) ? buffers_[ins.imm].readWrappedIndex(rI(ins.a)) : 0.0;
            break;
        case OpCode::BufLookup:
            rF(ins.dst) = (ins.imm < buffers_.size()) ? buffers_[ins.imm].lookupNormalized(rF(ins.a)) : 0.0;
            break;
        case OpCode::SharedBufRead:
            rF(ins.dst) = (ins.imm < sharedTableSlots_.size() && sharedTableSlots_[ins.imm])
                ? sharedTableSlots_[ins.imm]->readWrapped(rI(ins.a)) : 0.0;
            break;
        case OpCode::SharedBufWrite:
            if (ins.dst < sharedTableSlots_.size() && sharedTableSlots_[ins.dst])
                sharedTableSlots_[ins.dst]->writeAtIndex(rI(ins.a), rF(ins.b));
            break;
        case OpCode::SharedBufLookup:
            rF(ins.dst) = (ins.imm < sharedTableSlots_.size() && sharedTableSlots_[ins.imm])
                ? sharedTableSlots_[ins.imm]->lookupNormalized(rF(ins.a)) : 0.0;
            break;

        case OpCode::Z1Step:
        case OpCode::DelayWrite:
        case OpCode::DelayReadLin:
        case OpCode::DelayReadClamped:
        case OpCode::DelayReadCubic:
        case OpCode::DelayTap:
        case OpCode::SvfStep:
        case OpCode::BiquadStep:
        case OpCode::OnePoleStep:
        case OpCode::LowpassStep:
        case OpCode::HighpassStep:
        case OpCode::DcBlockStep:
        case OpCode::DeltaStep:
        case OpCode::CycleStep:
        case OpCode::PhasorStep:
        case OpCode::SlewStep:
        case OpCode::NoiseStep:
        case OpCode::SahStep:
        case OpCode::SpectralStep:
            executeStatefulOp(ins, regBaseF, regBaseI, frameIdx, budget);
            break;

        default:
            break;
        }
    }
    telemetry_.totalInstructionsExecuted += executedHere;
    return res;
}

void DatitVmInstance::runSingleSample(size_t /*sampleIdx*/, uint32_t /*oversampleSubIdx*/) noexcept
{
    uint32_t budget = kMaxInstructionsPerStage;
    loopDepth_ = 0;
    executeRange(program_->sampleRange.beginPc, program_->sampleRange.endPc, 0, budget);
    std::copy(historyNext_.begin(), historyNext_.end(), historyPrev_.begin());
    ++globalSampleIndex_;
    ++telemetry_.totalSamplesProcessed;
    if (profilingEnabled_.load(std::memory_order_relaxed))
        profiledSampleCount_.fetch_add(1, std::memory_order_relaxed);
}

void DatitVmInstance::executeSubBlock(
    std::span<const std::span<const float>> audioInputs,
    std::span<std::span<float>> audioOutputs,
    size_t numSamples) noexcept
{
    if (!program_ || numSamples == 0) {
        for (auto& out : audioOutputs)
            std::fill(out.begin(), out.end(), 0.0f);
        return;
    }

    sharedLoopBudgetLeft_ = static_cast<uint32_t>(std::max<size_t>(1, numSamples) * kAvgLoopIterationsPerSample);

    // Control stage executes once per sub-block
    if (program_->controlRange.endPc > program_->controlRange.beginPc) {
        uint32_t budget = kMaxInstructionsPerStage;
        loopDepth_ = 0;
        executeRange(program_->controlRange.beginPc, program_->controlRange.endPc, 0, budget);
    }

    const size_t nIn = std::min(portIn_.size(), std::min(audioInputs.size(), kMaxIoChannels));
    const size_t nOut = std::min(portOut_.size(), std::min(audioOutputs.size(), kMaxIoChannels));

    if (oversampleFactor_ == 1) {
        for (size_t i = 0; i < numSamples; ++i) {
            for (size_t c = 0; c < nIn; ++c)
                portIn_[c] = (i < audioInputs[c].size()) ? static_cast<double>(audioInputs[c][i]) : 0.0;
            for (size_t c = nIn; c < portIn_.size(); ++c)
                portIn_[c] = 0.0;

            runSingleSample(i, 0);

            bool blowup = false;
            for (size_t c = 0; c < nOut; ++c) {
                const double raw = portOut_[c];
                const double s = dsp_detail::sanitizeSample(raw);
                if (s != raw) {
                    telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::NaNSanitized);
                    blowup = true;
                }
                if (i < audioOutputs[c].size())
                    audioOutputs[c][i] = static_cast<float>(s);
            }
            if (blowup)
                resetRealtimeStateOnly();
        }
        return;
    }

    // 2x / 4x polyphase halfband oversampling path (zero heap allocation)
    std::array<std::array<double, 4>, kMaxIoChannels> osInBuf{};
    std::array<std::array<double, 4>, kMaxIoChannels> osOutBuf{};

    for (size_t i = 0; i < numSamples; ++i) {
        for (size_t c = 0; c < nIn; ++c) {
            const double x = (i < audioInputs[c].size()) ? static_cast<double>(audioInputs[c][i]) : 0.0;
            if (oversampleFactor_ == 2) {
                osInputFilters_[c][0].upsample2(x, osInBuf[c][0], osInBuf[c][1]);
            } else {
                double m0 = 0.0, m1 = 0.0;
                osInputFilters_[c][0].upsample2(x, m0, m1);
                osInputFilters_[c][1].upsample2(m0, osInBuf[c][0], osInBuf[c][1]);
                osInputFilters_[c][1].upsample2(m1, osInBuf[c][2], osInBuf[c][3]);
            }
        }

        bool blowup = false;
        for (uint32_t sub = 0; sub < oversampleFactor_; ++sub) {
            for (size_t c = 0; c < nIn; ++c)
                portIn_[c] = osInBuf[c][sub];
            runSingleSample(i, sub);
            for (size_t c = 0; c < nOut; ++c) {
                const double raw = portOut_[c];
                const double s = dsp_detail::sanitizeSample(raw);
                if (s != raw) {
                    telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::NaNSanitized);
                    blowup = true;
                }
                osOutBuf[c][sub] = s;
            }
        }

        for (size_t c = 0; c < nOut; ++c) {
            double outVal = 0.0;
            if (oversampleFactor_ == 2) {
                outVal = osOutputFilters_[c][0].downsample2(osOutBuf[c][0], osOutBuf[c][1]);
            } else {
                const double m0 = osOutputFilters_[c][1].downsample2(osOutBuf[c][0], osOutBuf[c][1]);
                const double m1 = osOutputFilters_[c][1].downsample2(osOutBuf[c][2], osOutBuf[c][3]);
                outVal = osOutputFilters_[c][0].downsample2(m0, m1);
            }
            const double s = dsp_detail::sanitizeSample(outVal);
            if (s != outVal) {
                telemetry_.trapFlags |= static_cast<uint32_t>(VmTrapFlags::NaNSanitized);
                blowup = true;
            }
            if (i < audioOutputs[c].size())
                audioOutputs[c][i] = static_cast<float>(s);
        }
        if (blowup)
            resetRealtimeStateOnly();
    }
}

void DatitVmInstance::executeFeedBlock(
    uint32_t feedIndex,
    std::span<const float> ch0,
    std::span<const float> ch1,
    uint32_t maxLoopIterations) noexcept
{
    if (!program_ || feedIndex >= program_->feeds.size())
        return;
    const auto& range = program_->feeds[feedIndex].bodyRange;
    if (range.endPc <= range.beginPc)
        return;

    const size_t n = std::max<size_t>(1, std::max(ch0.size(), ch1.size()));
    const uint64_t savedSampleIdx = globalSampleIndex_;
    sharedLoopBudgetLeft_ = maxLoopIterations;
    for (size_t i = 0; i < n; ++i) {
        globalSampleIndex_ = static_cast<uint64_t>(i);
        portIn_[0] = (i < ch0.size()) ? static_cast<double>(ch0[i]) : 0.0;
        if (portIn_.size() > 1)
            portIn_[1] = (i < ch1.size()) ? static_cast<double>(ch1[i]) : portIn_[0];
        uint32_t budget = maxLoopIterations;
        loopDepth_ = 0;
        executeRange(range.beginPc, range.endPc, 0, budget);
        std::copy(historyNext_.begin(), historyNext_.end(), historyPrev_.begin());
        if ((telemetry_.trapFlags & static_cast<uint32_t>(VmTrapFlags::LoopGuardTriggered)) != 0)
            break;
    }
    globalSampleIndex_ = savedSampleIdx;
}

} // namespace plugit::core::datit
