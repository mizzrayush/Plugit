#include "DatitCppTranspilerInternal.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::datit::transpile_detail {

void TranspileEmitter::indent(std::ostringstream& os, int depth)
{
    for (int i = 0; i < depth; ++i) os << "    ";
}

void TranspileEmitter::emitFunctions(std::ostringstream& os)
{
    for (const auto& fn : prog_.functions) {
        if (fn.hasFunctionState)
            continue; // Stateful templates were specialized into per-callsite clones by AnalyzerV2

        currentFn_ = &fn;
        os << "    " << returnCppTypeStr(fn) << " fn_" << fn.name << "(";
        for (size_t i = 0; i < fn.params.size(); ++i) {
            if (i > 0) os << ", ";
            os << cppTypeStr(fn.params[i].type) << " l_" << fn.params[i].name;
        }
        os << ") noexcept {\n";
        if (fn.body) emitStmt(os, *fn.body, 2);
        if (fn.returnType.kind != TypeKind::Void || fn.returnArity > 1)
            os << "        return {};\n";
        os << "    }\n\n";
    }
    currentFn_ = nullptr;
}

void TranspileEmitter::emitStages(std::ostringstream& os)
{
    os << "    void runInit() noexcept {\n";
    for (const auto& st : prog_.initStmts)
        if (st) emitStmt(os, *st, 2);
    os << "    }\n\n";

    os << "    void runControl() noexcept {\n";
    for (const auto& st : prog_.controlStmts)
        if (st) emitStmt(os, *st, 2);
    for (const auto& st : prog_.sampleStmts) {
        if (!st) continue;
        if (const auto* vd = std::get_if<VarDeclStmt>(&st->node); vd && vd->isBlockRateHoistable) {
            if (vd->initializer)
                os << "        hoist_" << vd->resolvedSlot << " = " << emitExpr(*vd->initializer) << ";\n";
        }
    }
    os << "    }\n\n";

    os << "    void runSample() noexcept {\n";
    for (const auto& st : prog_.sampleStmts)
        if (st) emitStmt(os, *st, 2, true);
    for (const auto& st : prog_.states) {
        if (st.isHistory)
            os << "        hist_prev_" << st.name << " = hist_next_" << st.name << ";\n";
    }
    os << "        ++sampleIndex_;\n    }\n\n";

    emittingFeed_ = true;
    os << "    void runFeed(uint32_t feedIdx, std::span<const float> ch0, std::span<const float> ch1) noexcept {\n";
    if (prog_.feeds.empty()) {
        os << "        (void)feedIdx; (void)ch0; (void)ch1;\n    }\n\n";
    } else {
        os << "        const size_t _n = std::max<size_t>(1, std::max(ch0.size(), ch1.size()));\n"
           << "        const int64_t _savedIdx = sampleIndex_;\n"
           << "        switch (feedIdx) {\n";
        for (size_t fIdx = 0; fIdx < prog_.feeds.size(); ++fIdx) {
            const auto& fd = prog_.feeds[fIdx];
            os << "        case " << fIdx << "u:\n"
               << "            for (size_t _i = 0; _i < _n; ++_i) {\n"
               << "                sampleIndex_ = static_cast<int64_t>(_i);\n"
               << "                const double _s0 = (_i < ch0.size()) ? static_cast<double>(ch0[_i]) : 0.0;\n"
               << "                const double _s1 = (_i < ch1.size()) ? static_cast<double>(ch1[_i]) : _s0;\n"
               << "                in_in1 = _s0;\n"
               << "                in_in2 = _s1;\n";
            if (!inPorts_.empty() && inPorts_[0]->name != "in1" && inPorts_[0]->name != "in2")
                os << "                in_" << inPorts_[0]->name << " = _s0;\n";
            if (inPorts_.size() > 1 && inPorts_[1]->name != "in1" && inPorts_[1]->name != "in2")
                os << "                in_" << inPorts_[1]->name << " = _s1;\n";
            for (const auto& st : fd.body) {
                if (st) emitStmt(os, *st, 4);
            }
            for (const auto& st : prog_.states) {
                if (st.isHistory)
                    os << "                hist_prev_" << st.name << " = hist_next_" << st.name << ";\n";
            }
            os << "            }\n            break;\n";
        }
        os << "        default: break;\n"
           << "        }\n"
           << "        sampleIndex_ = _savedIdx;\n    }\n\n";
    }
    emittingFeed_ = false;

    const uint32_t osFac = (prog_.meta.oversampleFactor == 2 || prog_.meta.oversampleFactor == 4)
        ? prog_.meta.oversampleFactor : 1u;
    os << "    void processSubBlock(const plugit::core::ProcessContext& ctx, "
       << "std::span<const plugit::core::PortView> inputs, "
       << "std::span<plugit::core::PortView> outputs) noexcept override {\n"
       << "        const size_t n = std::min<size_t>(ctx.numSamples, plugit::core::kSubBlockSize);\n"
       << "        if (n == 0) return;\n"
       << "        runControl();\n"
       << "        for (size_t i = 0; i < n; ++i) {\n";

    if (dynamicIoMode_) {
        const size_t nRaw = std::max<size_t>(inPorts_.size(), outPorts_.size());
        os << "            std::array<float, 16> rawIn{};\n";
        for (size_t ch = 0; ch < inPorts_.size(); ++ch) {
            os << "            rawIn[" << ch << "] = (inputs.size() > " << ch << " && inputs[" << ch << "].audioOrCv.size() > i) "
               << "? inputs[" << ch << "].audioOrCv[i] : 0.0f;\n";
        }
        (void)nRaw;
        if (osFac == 1) {
            emitAssignPortInDynamic(os, "rawIn");
            os << "            runSample();\n";
            emitWritePortOutDynamic(os);
        } else {
            os << "            std::array<std::array<double, 4>, 16> _osIn{};\n"
               << "            std::array<std::array<double, 4>, 16> _osOut{};\n";
            for (size_t ch = 0; ch < inPorts_.size(); ++ch) {
                if (osFac == 2) {
                    os << "            osInFilters_[" << ch << "][0].upsample2(static_cast<double>(rawIn[" << ch << "]), _osIn[" << ch << "][0], _osIn[" << ch << "][1]);\n";
                } else {
                    os << "            { double _m0 = 0.0, _m1 = 0.0; osInFilters_[" << ch << "][0].upsample2(static_cast<double>(rawIn[" << ch << "]), _m0, _m1);"
                       << " osInFilters_[" << ch << "][1].upsample2(_m0, _osIn[" << ch << "][0], _osIn[" << ch << "][1]);"
                       << " osInFilters_[" << ch << "][1].upsample2(_m1, _osIn[" << ch << "][2], _osIn[" << ch << "][3]); }\n";
                }
            }
            os << "            for (uint32_t sub = 0; sub < " << osFac << "u; ++sub) {\n";
            for (size_t ch = 0; ch < inPorts_.size(); ++ch)
                os << "                in_" << inPorts_[ch]->name << " = _osIn[" << ch << "][sub];\n";
            os << "                runSample();\n";
            for (size_t ch = 0; ch < outPorts_.size(); ++ch)
                os << "                _osOut[" << ch << "][sub] = plugit::core::datit::dsp_detail::sanitizeSample(out_" << outPorts_[ch]->name << ");\n";
            os << "            }\n";
            for (size_t ch = 0; ch < outPorts_.size(); ++ch) {
                const std::string dry = (ch < inPorts_.size()) ? ("rawIn[" + std::to_string(ch) + "]") : "0.0f";
                if (osFac == 2) {
                    os << "            out_" << outPorts_[ch]->name << " = osOutFilters_[" << ch << "][0].downsample2(_osOut[" << ch << "][0], _osOut[" << ch << "][1]);\n";
                } else {
                    os << "            { const double _d0 = osOutFilters_[" << ch << "][1].downsample2(_osOut[" << ch << "][0], _osOut[" << ch << "][1]);"
                       << " const double _d1 = osOutFilters_[" << ch << "][1].downsample2(_osOut[" << ch << "][2], _osOut[" << ch << "][3]);"
                       << " out_" << outPorts_[ch]->name << " = osOutFilters_[" << ch << "][0].downsample2(_d0, _d1); }\n";
                }
                (void)dry;
            }
            emitWritePortOutDynamic(os);
        }
    } else {
        os << "            const float raw0 = (inputs.size() > 0 && inputs[0].audioOrCv.size() > i) ? inputs[0].audioOrCv[i] : 0.0f;\n"
           << "            const float raw1 = (inputs.size() > 1 && inputs[1].audioOrCv.size() > i) ? inputs[1].audioOrCv[i] : 0.0f;\n"
           << "            const float raw2 = (inputs.size() > 2 && inputs[2].audioOrCv.size() > i) ? inputs[2].audioOrCv[i] : 0.0f;\n"
           << "            const float raw3 = (inputs.size() > 3 && inputs[3].audioOrCv.size() > i) ? inputs[3].audioOrCv[i] : 0.0f;\n";
        if (osFac == 1) {
            emitAssignPortInClassic(os, 0, "raw0");
            emitAssignPortInClassic(os, 1, "raw1");
            emitAssignPortInClassic(os, 2, "raw2");
            emitAssignPortInClassic(os, 3, "raw3");
            os << "            runSample();\n";
            emitWritePortOutClassic(os);
        } else {
            os << "            const std::array<float, 4> _rawArr{raw0, raw1, raw2, raw3};\n"
               << "            std::array<std::array<double, 4>, 4> _osIn{};\n"
               << "            std::array<std::array<double, 4>, 2> _osOut{};\n";
            for (size_t ch = 0; ch < 4; ++ch) {
                if (osFac == 2) {
                    os << "            osInFilters_[" << ch << "][0].upsample2(static_cast<double>(_rawArr[" << ch << "]), _osIn[" << ch << "][0], _osIn[" << ch << "][1]);\n";
                } else {
                    os << "            { double _m0 = 0.0, _m1 = 0.0; osInFilters_[" << ch << "][0].upsample2(static_cast<double>(_rawArr[" << ch << "]), _m0, _m1);"
                       << " osInFilters_[" << ch << "][1].upsample2(_m0, _osIn[" << ch << "][0], _osIn[" << ch << "][1]);"
                       << " osInFilters_[" << ch << "][1].upsample2(_m1, _osIn[" << ch << "][2], _osIn[" << ch << "][3]); }\n";
                }
            }
            os << "            for (uint32_t sub = 0; sub < " << osFac << "u; ++sub) {\n";
            for (size_t idx = 0; idx < 4 && idx < inPorts_.size(); ++idx)
                os << "                in_" << inPorts_[idx]->name << " = _osIn[" << idx << "][sub];\n";
            os << "                runSample();\n";
            if (!outPorts_.empty())
                os << "                _osOut[0][sub] = plugit::core::datit::dsp_detail::sanitizeSample(out_" << outPorts_[0]->name << ");\n";
            if (outPorts_.size() > 1)
                os << "                _osOut[1][sub] = plugit::core::datit::dsp_detail::sanitizeSample(out_" << outPorts_[1]->name << ");\n";
            os << "            }\n";
            for (size_t ch = 0; ch < std::min<size_t>(2, outPorts_.size()); ++ch) {
                if (osFac == 2) {
                    os << "            out_" << outPorts_[ch]->name << " = osOutFilters_[" << ch << "][0].downsample2(_osOut[" << ch << "][0], _osOut[" << ch << "][1]);\n";
                } else {
                    os << "            { const double _d0 = osOutFilters_[" << ch << "][1].downsample2(_osOut[" << ch << "][0], _osOut[" << ch << "][1]);"
                       << " const double _d1 = osOutFilters_[" << ch << "][1].downsample2(_osOut[" << ch << "][2], _osOut[" << ch << "][3]);"
                       << " out_" << outPorts_[ch]->name << " = osOutFilters_[" << ch << "][0].downsample2(_d0, _d1); }\n";
                }
            }
            emitWritePortOutClassic(os);
        }
    }
    os << "        }\n    }\n\n";
}

void TranspileEmitter::emitAssignPortInDynamic(std::ostringstream& os, const char* rawPrefix)
{
    for (size_t idx = 0; idx < inPorts_.size(); ++idx)
        os << "            in_" << inPorts_[idx]->name << " = static_cast<double>(" << rawPrefix << "[" << idx << "]);\n";
}

void TranspileEmitter::emitAssignPortInClassic(std::ostringstream& os, size_t idx, const char* raw)
{
    if (idx < inPorts_.size())
        os << "            in_" << inPorts_[idx]->name << " = static_cast<double>(" << raw << ");\n";
    else
        os << "            (void)" << raw << ";\n";
}

void TranspileEmitter::emitWritePortOutDynamic(std::ostringstream& os)
{
    for (size_t ch = 0; ch < outPorts_.size(); ++ch) {
        const std::string o = "out_" + outPorts_[ch]->name;
        const std::string dry = (ch < inPorts_.size()) ? ("rawIn[" + std::to_string(ch) + "]") : "0.0f";
        os << "            if (outputs.size() > " << ch << " && outputs[" << ch << "].audioOrCv.size() > i) {\n"
           << "                const float w = static_cast<float>(plugit::core::datit::dsp_detail::sanitizeSample(" << o << "));\n"
           << "                outputs[" << ch << "].audioOrCv[i] = " << dry << " * (1.0f - mix_) + w * mix_;\n"
           << "            }\n";
    }
}

void TranspileEmitter::emitWritePortOutClassic(std::ostringstream& os)
{
    const std::string o0 = !outPorts_.empty() ? ("out_" + outPorts_[0]->name) : "0.0";
    const std::string o1 = (outPorts_.size() > 1) ? ("out_" + outPorts_[1]->name) : o0;
    os << "            const float w0 = static_cast<float>(plugit::core::datit::dsp_detail::sanitizeSample(" << o0 << "));\n"
       << "            const float w1 = static_cast<float>(plugit::core::datit::dsp_detail::sanitizeSample(" << o1 << "));\n"
       << "            if (outputs.size() > 0 && outputs[0].audioOrCv.size() > i) outputs[0].audioOrCv[i] = raw0 * (1.0f - mix_) + w0 * mix_;\n"
       << "            if (outputs.size() > 1 && outputs[1].audioOrCv.size() > i) outputs[1].audioOrCv[i] = raw1 * (1.0f - mix_) + w1 * mix_;\n";
}

std::string TranspileEmitter::emitStmtInlineExprStep(const Stmt& stmt)
{
    if (const auto* e = std::get_if<ExprStmt>(&stmt.node); e && e->expr)
        return emitExpr(*e->expr);
    if (const auto* a = std::get_if<AssignStmt>(&stmt.node); a && a->target && a->value) {
        const char* op = "=";
        if (a->op == AssignOp::AddAssign) op = "+=";
        else if (a->op == AssignOp::SubAssign) op = "-=";
        else if (a->op == AssignOp::MulAssign) op = "*=";
        else if (a->op == AssignOp::DivAssign) op = "/=";
        return "(" + emitLValue(*a->target) + " " + op + " " + emitExpr(*a->value) + ")";
    }
    return "0";
}

void TranspileEmitter::emitStmt(std::ostringstream& os, const Stmt& stmt, int depth, bool allowHoistSkip)
{
    std::visit([&](const auto& s) {
        using T = std::decay_t<decltype(s)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            for (const auto& sub : s.statements)
                if (sub) emitStmt(os, *sub, depth);
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            if (allowHoistSkip && s.isBlockRateHoistable)
                return;
            indent(os, depth);
            const DatitType t = s.declaredType.value_or(s.initializer ? s.initializer->type : DatitType::floatT());
            os << (s.isConst ? "const " : "") << cppTypeStr(t) << " l_" << s.name;
            if (s.initializer) os << " = " << emitExpr(*s.initializer);
            else os << "{}";
            os << ";\n";
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            if (s.names.empty()) return;
            const auto* callInit = s.initializer ? std::get_if<CallExpr>(&s.initializer->node) : nullptr;
            if (callInit && callInit->returnTypes.size() == s.names.size() && s.names.size() > 1) {
                indent(os, depth);
                os << (s.isConst ? "const " : "") << "auto [";
                for (size_t i = 0; i < s.names.size(); ++i) {
                    if (i > 0) os << ", ";
                    os << "l_" << s.names[i];
                }
                os << "] = " << emitExpr(*s.initializer) << ";\n";
            } else {
                for (size_t i = 0; i + 1 < s.names.size(); ++i) {
                    indent(os, depth);
                    os << "double l_" << s.names[i] << " = 0.0;\n";
                }
                indent(os, depth);
                os << (s.isConst ? "const " : "") << "double l_" << s.names.back() << " = "
                   << (s.initializer ? emitExpr(*s.initializer) : "0.0") << ";\n";
            }
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            if (!s.target || !s.value) return;
            indent(os, depth);
            const char* op = "=";
            if (s.op == AssignOp::AddAssign) op = "+=";
            else if (s.op == AssignOp::SubAssign) op = "-=";
            else if (s.op == AssignOp::MulAssign) op = "*=";
            else if (s.op == AssignOp::DivAssign) op = "/=";
            if (const auto* idx = std::get_if<IndexExpr>(&s.target->node)) {
                const auto* bid = idx->target ? std::get_if<IdentExpr>(&idx->target->node) : nullptr;
                if (bid) {
                    os << "{ bool _oob = false; buf_" << bid->name << ".writeAtIndex("
                       << emitExpr(*idx->index) << ", " << emitExpr(*s.value) << ", _oob); }\n";
                }
                return;
            }
            os << emitLValue(*s.target) << " " << op << " " << emitExpr(*s.value) << ";\n";
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (s.expr) { indent(os, depth); os << emitExpr(*s.expr) << ";\n"; }
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            indent(os, depth);
            os << "if (static_cast<bool>(" << (s.cond ? emitExpr(*s.cond) : "false") << ")) {\n";
            if (s.thenBranch) emitStmt(os, *s.thenBranch, depth + 1);
            indent(os, depth);
            os << "}";
            if (s.elseBranch) {
                os << " else {\n";
                emitStmt(os, *s.elseBranch, depth + 1);
                indent(os, depth);
                os << "}";
            }
            os << "\n";
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            indent(os, depth);
            os << "for (int64_t l_" << s.varName << " = " << emitExpr(*s.startExpr)
               << "; l_" << s.varName << (s.inclusive ? " <= " : " < ") << emitExpr(*s.endExpr)
               << "; ++l_" << s.varName << ") {\n";
            if (s.body) emitStmt(os, *s.body, depth + 1);
            indent(os, depth);
            os << "}\n";
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            indent(os, depth);
            os << "{\n";
            indent(os, depth + 1);
            os << "uint32_t _lg = " << std::max(1u, s.maxIterations) << "u;\n";
            if (s.init) emitStmt(os, *s.init, depth + 1);
            indent(os, depth + 1);
            const std::string cond = s.cond ? ("static_cast<bool>(" + emitExpr(*s.cond) + ")") : "true";
            const std::string step = s.step ? emitStmtInlineExprStep(*s.step) : "";
            os << "for (; " << cond << "; " << step << ") {\n";
            indent(os, depth + 2);
            os << "if (_lg == 0u) break; --_lg;\n";
            if (s.body) emitStmt(os, *s.body, depth + 2);
            indent(os, depth + 1);
            os << "}\n";
            indent(os, depth);
            os << "}\n";
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            indent(os, depth);
            os << "{ uint32_t _lg = " << std::max(1u, s.maxIterations) << "u;\n";
            indent(os, depth);
            os << "while (static_cast<bool>(" << (s.cond ? emitExpr(*s.cond) : "false") << ")) {\n";
            indent(os, depth + 1);
            os << "if (_lg == 0u) break; --_lg;\n";
            if (s.body) emitStmt(os, *s.body, depth + 1);
            indent(os, depth);
            os << "} }\n";
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            if (!s.discriminant) return;
            indent(os, depth);
            os << "{\n";
            indent(os, depth + 1);
            os << "const double _swDisc = static_cast<double>(" << emitExpr(*s.discriminant) << ");\n";
            int defaultIdx = -1;
            for (size_t ci = 0; ci < s.cases.size(); ++ci) {
                if (s.cases[ci].isDefault) defaultIdx = static_cast<int>(ci);
            }
            indent(os, depth + 1);
            os << "int _swIdx = " << defaultIdx << ";\n";
            bool emittedFirst = false;
            for (size_t ci = 0; ci < s.cases.size(); ++ci) {
                if (s.cases[ci].matchValues.empty()) continue;
                indent(os, depth + 1);
                os << (emittedFirst ? "else if (" : "if (");
                emittedFirst = true;
                for (size_t vi = 0; vi < s.cases[ci].matchValues.size(); ++vi) {
                    if (vi > 0) os << " || ";
                    os << "(_swDisc == static_cast<double>(" << emitExpr(*s.cases[ci].matchValues[vi]) << "))";
                }
                os << ") _swIdx = " << ci << ";\n";
            }
            indent(os, depth + 1);
            os << "switch (_swIdx) {\n";
            for (size_t ci = 0; ci < s.cases.size(); ++ci) {
                indent(os, depth + 1);
                os << "case " << ci << ": {\n";
                for (const auto& bs : s.cases[ci].body)
                    if (bs) emitStmt(os, *bs, depth + 2);
                indent(os, depth + 1);
                os << "}\n";
            }
            indent(os, depth + 1);
            os << "default: break;\n";
            indent(os, depth + 1);
            os << "}\n";
            indent(os, depth);
            os << "}\n";
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            indent(os, depth);
            if (currentFn_ && currentFn_->returnArity > 1 && s.value && !s.extraValues.empty()) {
                os << "return std::make_tuple(static_cast<" << cppTypeStr(currentFn_->returnType) << ">(" << emitExpr(*s.value) << ")";
                for (size_t i = 0; i < s.extraValues.size(); ++i) {
                    const DatitType dt = (i < currentFn_->extraReturnTypes.size())
                        ? currentFn_->extraReturnTypes[i] : DatitType::floatT();
                    os << ", static_cast<" << cppTypeStr(dt) << ">("
                       << (s.extraValues[i] ? emitExpr(*s.extraValues[i]) : "0.0") << ")";
                }
                os << ");\n";
            } else {
                os << "return" << (s.value ? (" " + emitExpr(*s.value)) : "") << ";\n";
            }
        } else if constexpr (std::is_same_v<T, BreakStmt>) {
            indent(os, depth); os << "break;\n";
        } else if constexpr (std::is_same_v<T, ContinueStmt>) {
            indent(os, depth); os << "continue;\n";
        }
    }, stmt.node);
}

std::string TranspileEmitter::emitLValue(const Expr& e)
{
    if (const auto* id = std::get_if<IdentExpr>(&e.node)) {
        if (id->resolvedKind == SymbolKind::PortOut) return "out_" + id->name;
        if (id->resolvedKind == SymbolKind::History) return "hist_next_" + id->name;
        if (id->resolvedKind == SymbolKind::State)   return "st_" + id->name;
        if (id->resolvedKind == SymbolKind::SpectralVar) {
            if (id->name == "mag")   return "l_mag";
            if (id->name == "phase") return "l_phase";
        }
        if (id->resolvedKind == SymbolKind::Local && hoistedLocals_.contains(id->resolvedSlot))
            return "hoist_" + std::to_string(id->resolvedSlot);
        return "l_" + id->name;
    }
    if (const auto* mem = std::get_if<MemberExpr>(&e.node))
        return (mem->object ? emitLValue(*mem->object) : "") + ".f_" + mem->fieldName;
    return emitExpr(e);
}

std::string TranspileEmitter::emitExpr(const Expr& e)
{
    return std::visit([&](const auto& n) -> std::string {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            if (n.value.kind == ConstValue::Kind::Bool) return n.value.boolVal ? "true" : "false";
            if (n.value.kind == ConstValue::Kind::Int)  return std::to_string(n.value.intVal) + "LL";
            return fmtDouble(n.value.floatVal);
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            switch (n.resolvedKind) {
            case SymbolKind::Param:   return "p_" + n.name;
            case SymbolKind::PortIn:  return "in_" + n.name;
            case SymbolKind::PortOut: return "out_" + n.name;
            case SymbolKind::State:   return "st_" + n.name;
            case SymbolKind::History: return "hist_prev_" + n.name;
            case SymbolKind::Local:
                if (hoistedLocals_.contains(n.resolvedSlot))
                    return "hoist_" + std::to_string(n.resolvedSlot);
                return "l_" + n.name;
            case SymbolKind::SpectralVar:
                if (n.name == "bin")   return "static_cast<double>(l_bin)";
                if (n.name == "bins")  return "static_cast<double>(l_bins)";
                if (n.name == "freq")  return "l_freq";
                if (n.name == "mag")   return "l_mag";
                if (n.name == "phase") return "l_phase";
                return "l_" + n.name;
            case SymbolKind::Const:
                return (e.foldedConst ? fmtDouble(e.foldedConst->asFloat()) : ("c_" + n.name));
            case SymbolKind::BuiltinConst:
                if (n.name == "SR" || n.name == "samplerate") return "sr_";
                if (n.name == "INV_SR")       return "invSr_";
                if (n.name == "NYQUIST")      return "nyquist_";
                if (n.name == "SAMPLE_INDEX") return "sampleIndex_";
                if (n.name == "SUBBLOCK_SIZE")return "64LL";
                if (n.name == "PI" || n.name == "pi")       return "plugit::core::datit::dsp_detail::kPi";
                if (n.name == "TAU" || n.name == "twopi")   return "plugit::core::datit::dsp_detail::kTau";
                if (n.name == "halfpi")                     return "(0.5 * plugit::core::datit::dsp_detail::kPi)";
                return "2.71828182845904523536";
            default: return "l_" + n.name;
            }
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            const char* op = (n.op == UnaryOp::LogicalNot) ? "!" : ((n.op == UnaryOp::BitNot) ? "~" : "-");
            if (n.op == UnaryOp::LogicalNot)
                return "!static_cast<bool>(" + (n.operand ? emitExpr(*n.operand) : "false") + ")";
            return std::string(op) + "(" + (n.operand ? emitExpr(*n.operand) : "0") + ")";
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (!n.target) return "0.0";
            const std::string lv = emitLValue(*n.target);
            const char* op = n.isIncrement ? "++" : "--";
            return n.isPrefix ? ("(" + std::string(op) + lv + ")") : ("(" + lv + op + ")");
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            if (n.op == BinaryOp::Pow)
                return "std::pow(std::max(0.0, static_cast<double>(" + emitExpr(*n.lhs) + ")), static_cast<double>(" + emitExpr(*n.rhs) + "))";
            if (n.op == BinaryOp::Mod && e.type.kind == TypeKind::Float)
                return "std::fmod(static_cast<double>(" + emitExpr(*n.lhs) + "), static_cast<double>(" + emitExpr(*n.rhs) + "))";
            const char* op = "+";
            switch (n.op) {
            case BinaryOp::Add: op = "+"; break;   case BinaryOp::Sub: op = "-"; break;
            case BinaryOp::Mul: op = "*"; break;   case BinaryOp::Div: op = "/"; break;
            case BinaryOp::Mod: op = "%"; break;   case BinaryOp::Eq: op = "=="; break;
            case BinaryOp::Neq: op = "!="; break;  case BinaryOp::Lt: op = "<"; break;
            case BinaryOp::Le: op = "<="; break;   case BinaryOp::Gt: op = ">"; break;
            case BinaryOp::Ge: op = ">="; break;   case BinaryOp::And: op = "&&"; break;
            case BinaryOp::Or: op = "||"; break;   case BinaryOp::BitAnd: op = "&"; break;
            case BinaryOp::BitOr: op = "|"; break; case BinaryOp::BitXor: op = "^"; break;
            case BinaryOp::Shl: op = "<<"; break;  case BinaryOp::Shr: op = ">>"; break;
            default: break;
            }
            if (n.op == BinaryOp::And || n.op == BinaryOp::Or)
                return "(static_cast<bool>(" + emitExpr(*n.lhs) + ") " + op + " static_cast<bool>(" + emitExpr(*n.rhs) + "))";
            return "(" + emitExpr(*n.lhs) + " " + op + " " + emitExpr(*n.rhs) + ")";
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            if (n.isEager) {
                return "([&]() noexcept { const bool _c = static_cast<bool>(" + emitExpr(*n.cond)
                    + "); const auto _t = " + emitExpr(*n.thenExpr)
                    + "; const auto _e = " + emitExpr(*n.elseExpr) + "; return _c ? _t : _e; }())";
            }
            return "(static_cast<bool>(" + emitExpr(*n.cond) + ") ? " + emitExpr(*n.thenExpr) + " : " + emitExpr(*n.elseExpr) + ")";
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            return "static_cast<" + cppTypeStr(n.targetType) + ">(" + emitExpr(*n.expr) + ")";
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            return emitCall(n);
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            return "stepZ1(" + std::to_string(n.resolvedZ1Slot) + "u, "
                + emitExpr(*n.input) + ", "
                + (n.initialValue ? emitExpr(*n.initialValue) : "0.0") + ")";
        } else if constexpr (std::is_same_v<T, PrevExpr>) {
            return (n.resolvedKind == SymbolKind::History ? "hist_prev_" : "st_") + n.targetName;
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            const auto* bid = n.target ? std::get_if<IdentExpr>(&n.target->node) : nullptr;
            if (bid && sharedBufferNames_.contains(bid->name)) {
                return "(sharedSlot_" + bid->name + " ? sharedSlot_" + bid->name
                    + "->readWrapped(static_cast<int64_t>(" + emitExpr(*n.index) + ")) : 0.0)";
            }
            const std::string bName = bid ? ("buf_" + bid->name) : "buf_missing";
            return "[&]() noexcept { bool _o = false; return " + bName + ".readAtIndex(static_cast<int64_t>(" + emitExpr(*n.index) + "), _o); }()";
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (e.foldedConst) {
                return (e.type.kind == TypeKind::Int)
                    ? (std::to_string(e.foldedConst->asInt()) + "LL")
                    : fmtDouble(e.foldedConst->asFloat());
            }
            return (n.object ? emitExpr(*n.object) : "") + ".f_" + n.fieldName;
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            std::string s = "Struct_" + n.typeName + "{";
            for (size_t i = 0; i < n.fields.size(); ++i) {
                if (i > 0) s += ", ";
                s += ".f_" + n.fields[i].fieldName + " = " + emitExpr(*n.fields[i].value);
            }
            return s + "}";
        }
        return "0.0";
    }, e.node);
}

std::string TranspileEmitter::emitSpectralCall(const CallExpr& c)
{
    const uint32_t declIdx = c.resolvedReceiverSlot;
    const SpectralDecl* sd = (declIdx < prog_.spectrals.size()) ? &prog_.spectrals[declIdx] : nullptr;
    const uint32_t fs = sd ? sd->frameSize : 1024u;
    const uint32_t ov = sd ? sd->overlap : 4u;
    spectralSlots_[c.resolvedSlot] = SpectralInstanceSpec{fs, ov};
    if (!emittingFeed_)
        audioSpectralSlots_[c.resolvedSlot] = SpectralInstanceSpec{fs, ov};

    std::ostringstream bodyOs;
    if (sd) {
        for (const auto& stmt : sd->body) {
            if (stmt) emitStmt(bodyOs, *stmt, 4);
        }
    }

    const std::string inArg = (!c.args.empty() && c.args[0]) ? emitExpr(*c.args[0]) : "0.0";
    std::ostringstream callOs;
    callOs << "spec_" << c.resolvedSlot << ".processSample(static_cast<double>(" << inArg
           << "), [&](uint32_t l_bin, uint32_t l_bins, double l_freq, double& l_mag, double& l_phase) noexcept {\n"
           << "                (void)l_bin; (void)l_bins; (void)l_freq; (void)l_mag; (void)l_phase;\n"
           << bodyOs.str()
           << "            })";
    return callOs.str();
}

std::string TranspileEmitter::emitMethodCall(const CallExpr& c)
{
    const auto* recId = c.receiver ? std::get_if<IdentExpr>(&c.receiver->node) : nullptr;
    const std::string bName = recId ? ("buf_" + recId->name) : "buf_missing";
    auto a = [&](size_t idx) { return (idx < c.args.size() && c.args[idx]) ? emitExpr(*c.args[idx]) : "0.0"; };

    if (c.resolvedReceiverKind == SymbolKind::Delay) {
        if (c.callee == "write")
            return "(" + bName + ".writeNext(static_cast<double>(" + a(0) + ")), 0.0)";
        if (c.callee == "cubic")
            return bName + ".readCubic(static_cast<double>(" + a(0) + "))";
        return bName + ".readLinearClamped(static_cast<double>(" + a(0) + "))";
    }

    if (recId && sharedBufferNames_.contains(recId->name)) {
        const std::string shPtr = "sharedSlot_" + recId->name;
        if (c.callee == "write")
            return "(" + shPtr + " ? (" + shPtr + "->writeAtIndex(static_cast<int64_t>(" + a(0) + "), static_cast<double>(" + a(1) + ")), 0.0) : 0.0)";
        if (c.callee == "lookup")
            return "(" + shPtr + " ? " + shPtr + "->lookupNormalized(static_cast<double>(" + a(0) + ")) : 0.0)";
        return "(" + shPtr + " ? " + shPtr + "->readWrapped(static_cast<int64_t>(" + a(0) + ")) : 0.0)";
    }

    if (c.callee == "write")
        return "([&]() noexcept { bool _o = false; " + bName + ".writeAtIndex(static_cast<int64_t>(" + a(0) + "), static_cast<double>(" + a(1) + "), _o); return 0.0; }())";
    if (c.callee == "lookup")
        return bName + ".lookupNormalized(static_cast<double>(" + a(0) + "))";
    return bName + ".readWrappedIndex(static_cast<int64_t>(" + a(0) + "))";
}

std::string TranspileEmitter::emitCall(const CallExpr& c)
{
    if (c.isMethodCall)   return emitMethodCall(c);
    if (c.isSpectralCall) return emitSpectralCall(c);

    auto a = [&](size_t idx) { return (idx < c.args.size() && c.args[idx]) ? emitExpr(*c.args[idx]) : "0.0"; };
    if (!c.isBuiltin) {
        std::string s = "fn_" + c.callee + "(";
        for (size_t i = 0; i < c.args.size(); ++i) { if (i > 0) s += ", "; s += a(i); }
        return s + ")";
    }

    if (c.callee == "clamp")  return "std::clamp(static_cast<double>(" + a(0) + "), std::min(static_cast<double>(" + a(1) + "), static_cast<double>(" + a(2) + ")), std::max(static_cast<double>(" + a(1) + "), static_cast<double>(" + a(2) + ")))";
    if (c.callee == "mix" || c.callee == "lerp") return "(static_cast<double>(" + a(0) + ") + (static_cast<double>(" + a(1) + ") - static_cast<double>(" + a(0) + ")) * static_cast<double>(" + a(2) + "))";
    if (c.callee == "smoothstep") return "([&]() noexcept { const double e0 = static_cast<double>(" + a(0) + "), e1 = static_cast<double>(" + a(1) + "), x = static_cast<double>(" + a(2) + "); const double t = std::clamp((x - e0) / std::max(1.0e-9, e1 - e0), 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }())";
    if (c.callee == "select") return "(static_cast<bool>(" + a(0) + ") ? static_cast<double>(" + a(1) + ") : static_cast<double>(" + a(2) + "))";
    if (c.callee == "min")    return "std::min(static_cast<double>(" + a(0) + "), static_cast<double>(" + a(1) + "))";
    if (c.callee == "max")    return "std::max(static_cast<double>(" + a(0) + "), static_cast<double>(" + a(1) + "))";
    if (c.callee == "imin")   return "std::min<int64_t>(static_cast<int64_t>(" + a(0) + "), static_cast<int64_t>(" + a(1) + "))";
    if (c.callee == "imax")   return "std::max<int64_t>(static_cast<int64_t>(" + a(0) + "), static_cast<int64_t>(" + a(1) + "))";
    if (c.callee == "hypot")  return "std::hypot(static_cast<double>(" + a(0) + "), static_cast<double>(" + a(1) + "))";
    if (c.callee == "mtof")   return "(440.0 * std::pow(2.0, (static_cast<double>(" + a(0) + ") - 69.0) / 12.0))";
    if (c.callee == "ftom")   return "(69.0 + 12.0 * std::log2(std::max(1.0e-6, static_cast<double>(" + a(0) + ")) / 440.0))";
    if (c.callee == "dbtoa")  return "std::pow(10.0, static_cast<double>(" + a(0) + ") / 20.0)";
    if (c.callee == "atodb")  return "(20.0 * std::log10(std::max(1.0e-7, static_cast<double>(" + a(0) + "))))";
    if (c.callee == "fract")  return "(static_cast<double>(" + a(0) + ") - std::floor(static_cast<double>(" + a(0) + ")))";
    if (c.callee == "sign")   return "((static_cast<double>(" + a(0) + ") > 0.0) ? 1.0 : ((static_cast<double>(" + a(0) + ") < 0.0) ? -1.0 : 0.0))";
    if (c.callee == "wrap")   return "plugit::core::datit::dsp_detail::wrapRange(static_cast<double>(" + a(0) + "), " + (c.args.size() >= 3 ? a(1) : "0.0") + ", " + (c.args.size() >= 3 ? a(2) : (c.args.size() == 2 ? a(1) : "1.0")) + ")";
    if (c.callee == "fold")   return "plugit::core::datit::dsp_detail::foldRange(static_cast<double>(" + a(0) + "), " + (c.args.size() >= 3 ? a(1) : "0.0") + ", " + (c.args.size() >= 3 ? a(2) : (c.args.size() == 2 ? a(1) : "1.0")) + ")";
    if (c.callee == "delay_write") {
        const auto* bid = (!c.args.empty() && c.args[0]) ? std::get_if<IdentExpr>(&c.args[0]->node) : nullptr;
        return "(buf_" + (bid ? bid->name : std::string("m")) + ".writeNext(" + a(1) + "), 0.0)";
    }
    if (c.callee == "delay_read" || c.callee == "delay_read_cubic") {
        const auto* bid = (!c.args.empty() && c.args[0]) ? std::get_if<IdentExpr>(&c.args[0]->node) : nullptr;
        const char* fn = (c.callee == "delay_read_cubic") ? "readCubic" : "readLinear";
        return "buf_" + (bid ? bid->name : std::string("m")) + "." + fn + "(" + a(1) + ")";
    }
    if (c.callee == "svf")      { usedKinds_[c.resolvedSlot] = "svf";      return "svf_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", " + a(1) + ", " + a(2) + ", " + a(3) + ", sr_)"; }
    if (c.callee == "biquad")   { usedKinds_[c.resolvedSlot] = "biquad";   return "bq_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", " + a(1) + ", " + a(2) + ", " + a(3) + ", " + a(4) + ", sr_)"; }
    if (c.callee == "onepole" || c.callee == "lowpass") {
        usedKinds_[c.resolvedSlot] = "onepole";
        return "op_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", " + a(1) + ", sr_)";
    }
    if (c.callee == "highpass") { usedKinds_[c.resolvedSlot] = "highpass"; return "hp_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", " + a(1) + ", sr_)"; }
    if (c.callee == "phasor")   {
        usedKinds_[c.resolvedSlot] = "phasor";
        const std::string rst = (c.args.size() > 1) ? ("(static_cast<double>(" + a(1) + ") > 0.0)") : "false";
        return "ph_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", " + rst + ", sr_)";
    }
    if (c.callee == "slew")     { usedKinds_[c.resolvedSlot] = "slew";     return "sl_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", " + a(1) + ", " + a(2) + ", sr_)"; }
    if (c.callee == "noise")    { usedKinds_[c.resolvedSlot] = "noise";    return "ns_" + std::to_string(c.resolvedSlot) + ".nextWhite()"; }
    if (c.callee == "sah")      { usedKinds_[c.resolvedSlot] = "sah";      return "sh_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", (static_cast<double>(" + a(1) + ") > 0.0))"; }
    if (c.callee == "dcblock")  { usedKinds_[c.resolvedSlot] = "dcblock";  return "dcb_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", sr_)"; }
    if (c.callee == "delta")    { usedKinds_[c.resolvedSlot] = "delta";    return "del_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ")"; }
    if (c.callee == "cycle")    { usedKinds_[c.resolvedSlot] = "cycle";    return "cyc_" + std::to_string(c.resolvedSlot) + ".process(" + a(0) + ", sr_)"; }
    if (c.callee == "delay_tap") {
        usedKinds_[c.resolvedSlot] = "delay_tap";
        uint32_t cap = 4096;
        if (c.args.size() > 1 && c.args[1] && c.args[1]->foldedConst)
            cap = static_cast<uint32_t>(std::clamp<int64_t>(c.args[1]->foldedConst->asInt(), 4, 1 << 18));
        tapCaps_[c.resolvedSlot] = cap;
        return "(dlytap_" + std::to_string(c.resolvedSlot) + ".writeNext(" + a(0) + "), dlytap_" + std::to_string(c.resolvedSlot) + ".readLinear(" + a(2) + "))";
    }
    if (c.callee == "pow")    return "std::pow(std::max(0.0, static_cast<double>(" + a(0) + ")), static_cast<double>(" + a(1) + "))";
    return "std::" + c.callee + "(static_cast<double>(" + a(0) + ")" + (c.args.size() > 1 ? (", static_cast<double>(" + a(1) + ")") : "") + ")";
}

} // namespace plugit::core::datit::transpile_detail
