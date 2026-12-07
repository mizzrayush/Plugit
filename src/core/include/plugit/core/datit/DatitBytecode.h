#pragma once
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/SourceLocation.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::core::datit {

enum class OpCode : uint8_t {
    Nop = 0,

    // Constants & Data Movement
    LoadConstF,      // reg[dst] = constF[imm]
    LoadConstI,      // regI[dst] = constI[imm]
    LoadConstB,      // regI[dst] = imm (0 or 1)
    Move,            // reg[dst] = reg[a]
    MoveI,           // regI[dst] = regI[a]
    LoadParam,       // reg[dst] = params[imm]
    LoadPortIn,      // reg[dst] = portIn[imm]
    StorePortOut,    // portOut[dst] = reg[a]
    LoadLocal,       // reg[dst] = locals[frame + imm]
    StoreLocal,      // locals[frame + dst] = reg[a]
    LoadLocalI,      // regI[dst] = localsI[frame + imm]
    StoreLocalI,     // localsI[frame + dst] = regI[a]
    LoadState,       // reg[dst] = states[imm]
    StoreState,      // states[dst] = reg[a]
    LoadStateI,      // regI[dst] = statesI[imm]
    StoreStateI,     // statesI[dst] = regI[a]
    LoadHistoryPrev, // reg[dst] = historyPrev[imm]
    StoreHistory,    // historyNext[dst] = reg[a]
    LoadSysVarF,     // reg[dst] = sysVar[imm] (0=SR, 1=INV_SR, 2=NYQUIST)
    LoadSysVarI,     // regI[dst] = sysVar[imm] (3=SAMPLE_INDEX, 7=SUBBLOCK_SIZE)
    LoadStructField, // reg[dst] = states[a + regI_or_imm] (dst=reg, a=baseStateSlot, b=fieldOffset)
    StoreStructField,// states[dst + imm] = reg[a] (dst=baseStateSlot, imm=fieldOffset, a=srcReg)

    // Floating-Point Arithmetic
    AddF, SubF, MulF, DivF, ModF, NegF,
    // Integer Arithmetic & Bitwise
    AddI, SubI, MulI, DivI, ModI, NegI,
    BitAnd, BitOr, BitXor, Shl, Shr, BitNot,

    // Conversions
    IntToFloat,      // reg[dst] = (double)regI[a]
    FloatToInt,      // regI[dst] = (int64_t)reg[a]
    ToBool,          // regI[dst] = (reg[a] != 0) or (regI[a] != 0)
    LogicalNot,      // regI[dst] = !regI[a]

    // Comparisons (dst in integer/bool register bank)
    EqF, NeqF, LtF, LeF, GtF, GeF,
    EqI, NeqI, LtI, LeI, GtI, GeI,
    SelectF,         // reg[dst] = regI[imm] ? reg[a] : reg[b]
    SelectI,         // regI[dst] = regI[imm] ? regI[a] : regI[b]

    // Control Flow (bounds-guarded)
    Jump,            // pc = imm
    JumpIfFalse,     // if (!regI[a]) pc = imm
    JumpIfTrue,      // if (regI[a]) pc = imm
    LoopGuardInit,   // push loop counter = imm
    LoopGuardStep,   // if (--counter == 0) jump imm (loop exit), else continue
    CallFn,          // invoke fn[imm] with argCount=a, argBaseReg=b -> return in reg[dst]/regI[dst]
    RetVal,          // return reg[a]
    RetValI,         // return regI[a]
    RetVoid,
    Trap,            // trigger VM safety trap code=imm

    // Pure / Math DSP Intrinsics (src args contiguous starting at reg[a] or explicit a,b,imm)
    Sin, Cos, Tan, Asin, Acos, Atan, Atan2,
    Sinh, Cosh, Tanh, Exp, Exp2, Log, Log2, Log10,
    Pow, Sqrt, Abs, Floor, Ceil, Round, Trunc, Fract, Sign,
    MinF, MaxF, ClampF, MixF, SmoothstepF, WrapF, FoldF,
    Mtof, Ftom, Dbtoa, Atodb, Hypot,
    MinI, MaxI,

    // Stateful Per-Sample DSP Intrinsics (Zero-Alloc Pre-Allocated Slots)
    Z1Step,          // reg[dst] = z1_old; z1[imm] = reg[a]  (b=hasInit, or explicit init done in Init stage)
    Z1SetInit,       // z1[dst] = reg[a] (called during init stage when z1(x, init) is provided)
    BufReadIdx,      // reg[dst] = buffers[imm][regI_or_F[a]]
    BufWriteIdx,     // buffers[dst][regI[a]] = reg[b]
    TableReadIdx,    // reg[dst] = tables[imm][regI[a]]
    BufReadWrap,     // reg[dst] = buffers[imm].readWrappedIndex(regI[a])
    BufLookup,       // reg[dst] = buffers[imm].lookupNormalized(reg[a])
    SharedBufRead,   // reg[dst] = sharedSlots[imm].readWrapped(regI[a])
    SharedBufWrite,  // sharedSlots[dst].writeAtIndex(regI[a], reg[b])
    SharedBufLookup, // reg[dst] = sharedSlots[imm].lookupNormalized(reg[a])
    DelayWrite,      // delayBuf[dst].write(reg[a])
    DelayReadLin,    // reg[dst] = delayBuf[imm].readLinear(reg[a])
    DelayReadClamped,// reg[dst] = delayBuf[imm].readLinearClamped(reg[a])
    DelayReadCubic,  // reg[dst] = delayBuf[imm].readCubic(reg[a])
    DelayTap,        // slot=imm, args packed at reg[a..a+2] (input, maxSamples, delaySamples) -> reg[dst]
    SvfStep,         // slot=imm, args packed at reg[a..a+3] (in, cutoffHz, q, modeI) -> reg[dst]
    BiquadStep,      // slot=imm, args packed at reg[a..a+4] (in, freqHz, q, gainDb, modeI) -> reg[dst]
    OnePoleStep,     // slot=imm, args reg[a] (in), reg[b] (cutoffHz) -> reg[dst]
    PhasorStep,      // slot=imm, args reg[a] (freqHz), regI[b] (resetBool, b=0xFFFF if omitted) -> reg[dst]
    SlewStep,        // slot=imm, args packed at reg[a..a+2] (in, riseSec, fallSec) -> reg[dst]
    NoiseStep,       // slot=imm -> reg[dst]
    SahStep,         // slot=imm, args reg[a] (in), regI[b] (trigBool) -> reg[dst]
    DcBlockStep,     // slot=imm, args reg[a] (in) -> reg[dst]
    DeltaStep,       // slot=imm, args reg[a] (in) -> reg[dst]
    CycleStep,       // slot=imm, args reg[a] (freqHz) -> reg[dst]
    LowpassStep,     // slot=imm, args reg[a] (in), reg[b] (cutoffHz) -> reg[dst]
    HighpassStep,    // slot=imm, args reg[a] (in), reg[b] (cutoffHz) -> reg[dst]
    SpectralStep,    // instanceSlot=imm, args reg[a] (in) -> reg[dst]
    LoadSpectralVar, // reg[dst] or regI[dst] = spectralVar[imm] (0=bin,1=bins,2=freq,3=mag,4=phase)
    StoreSpectralVar,// spectralVar[dst] = reg[a] (3=mag,4=phase)
    StoreRetSlot,    // retSlots_[dst] = reg[a]
    LoadRetSlot,     // reg[dst] = retSlots_[imm]
    SharedLoopTick   // decrements shared loop budget; if 0 records dst=line and jumps to imm
};

struct Instruction {
    OpCode op = OpCode::Nop;
    uint8_t flags = 0;
    uint16_t dst = 0;
    uint16_t a = 0;
    uint16_t b = 0;
    uint32_t imm = 0;
};

struct CodeRange {
    uint32_t beginPc = 0;
    uint32_t endPc = 0;
};

struct CompiledPortDesc {
    std::string name;
    bool isOutput = false;
    SignalDomain domain = SignalDomain::Audio;
    uint32_t slot = 0;
};

struct CompiledParamDesc {
    std::string name;
    double minVal = 0.0;
    double maxVal = 1.0;
    double defaultVal = 0.5;
    double skew = 1.0;
    std::string unit;
    uint32_t slot = 0;
    double step = 0.0;
};

struct CompiledStateDesc {
    std::string name;
    bool isHistory = false;
    DatitType type{};
    uint32_t baseSlot = 0;
    uint32_t fieldCount = 1; // 1 for scalar, N for struct
};

struct CompiledBufferDesc {
    std::string name;
    bool isTable = false;
    uint32_t capacity = 4096;
    std::string presetGenerator;
    std::vector<float> initialData;
    uint32_t slot = 0;
    bool isShared = false;
    bool isDelay = false;
    bool isData = false;
    double capacityPerHz = 0.0;
    double capacityBaseOffset = 0.0;
    bool scalesWithSampleRate = false;
};

struct CompiledFnDesc {
    std::string name;
    CodeRange code{};
    uint16_t paramCount = 0;
    uint16_t localCount = 0;
    bool returnsIntOrBool = false;
    std::vector<uint16_t> paramRegSlots;
    std::vector<bool> paramIsInt;
    uint16_t returnArity = 1;
};

enum class StatefulBuiltinKind : uint8_t {
    DelayTap = 0,
    Svf,
    Biquad,
    OnePole,
    Phasor,
    Slew,
    Noise,
    Sah,
    DelayWrite,
    DelayReadLin,
    DelayReadCubic,
    DcBlock,
    Delta,
    Cycle,
    Lowpass,
    Highpass
};

struct CompiledStatefulSlot {
    StatefulBuiltinKind kind = StatefulBuiltinKind::OnePole;
    uint32_t capacity = 4096; // Used by DelayTap
};

struct CompiledSpectralDesc {
    std::string name;
    uint32_t frameSize = 1024;
    uint32_t overlap = 4;
    CodeRange bodyRange{};
    uint32_t declIndex = 0;
};

struct CompiledSpectralInstance {
    uint32_t declIndex = 0;
    uint32_t frameSize = 1024;
    uint32_t overlap = 4;
};

struct CompiledFeedDesc {
    std::string name;
    CodeRange bodyRange{};
    uint32_t feedIndex = 0;
};

struct OptimizerStats {
    uint32_t originalOpCount = 0;
    uint32_t finalOpCount = 0;
    uint32_t constantsFolded = 0;
    uint32_t strengthReduced = 0;
    uint32_t copiesPropagated = 0;
    uint32_t cseEliminated = 0;
    uint32_t branchesFolded = 0;
    uint32_t dceEliminated = 0;
    uint32_t nopsCompacted = 0;
};

struct DatitBytecodeProgram {
    ProgramMetadata meta{};

    std::vector<Instruction> code;
    std::vector<SourceSpan> pcToSpan;
    OptimizerStats optStats{};

    std::vector<double> constFloatPool;
    std::vector<int64_t> constIntPool;

    std::vector<CompiledPortDesc> ports;
    std::vector<CompiledParamDesc> params;
    std::vector<CompiledStateDesc> states;
    std::vector<CompiledBufferDesc> buffers;
    std::vector<CompiledFnDesc> functions;
    std::vector<CompiledStatefulSlot> statefulSlots;
    std::vector<CompiledSpectralDesc> spectralDecls;
    std::vector<CompiledSpectralInstance> spectralInstances;
    std::vector<CompiledFeedDesc> feeds;

    CodeRange initRange{};
    CodeRange controlRange{};
    CodeRange sampleRange{};
    CodeRange latencyRange{};

    uint32_t numInputPorts = 0;
    uint32_t numOutputPorts = 0;
    uint32_t numScalarStateSlots = 0;
    uint32_t numHoistedStateSlots = 0;
    uint32_t numHistorySlots = 0;
    uint32_t numZ1Slots = 0;
    uint32_t maxFloatRegisters = 64;
    uint32_t maxIntRegisters = 64;
    uint32_t maxLocals = 32;
    uint32_t evaluatedConstantLatency = 0;
    uint32_t spectralMaxLatencySamples = 0;
    bool hasExplicitLatency = false;
    bool usesDynamicIo = false;

    [[nodiscard]] std::string disassemble() const;
};

[[nodiscard]] std::string_view opcodeName(OpCode op) noexcept;

} // namespace plugit::core::datit
