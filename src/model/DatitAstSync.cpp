#include "plugit/model/DatitAstSync.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <queue>
#include <sstream>
#include <unordered_map>

namespace plugit::model {

namespace {

std::string fmtFloat(double v)
{
    std::ostringstream os;
    os << std::setprecision(7) << v;
    std::string s = os.str();
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos)
        s += ".0";
    return s;
}

std::string sanitizeIdent(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size() + 2);
    for (char c : raw) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
            out.push_back(c);
        else
            out.push_back('_');
    }
    if (out.empty() || (out[0] >= '0' && out[0] <= '9'))
        out = "v_" + out;
    return out;
}

} // namespace

DatitSyncReport DatitAstSync::exportGraphToDatit(const PatchDocument& doc)
{
    DatitSyncReport rep;
    const auto& nodes = doc.nodes();
    const auto& cables = doc.cables();
    if (nodes.empty()) {
        rep.warnings.push_back("Graph is empty.");
        return rep;
    }

    // Build topological order over cables
    std::unordered_map<uint64_t, const NodeModel*> nodeMap;
    std::unordered_map<uint64_t, int> inDeg;
    std::unordered_map<uint64_t, std::vector<uint64_t>> adj;
    for (const auto& n : nodes) {
        nodeMap[n.id] = &n;
        inDeg[n.id] = 0;
    }
    for (const auto& c : cables) {
        if (nodeMap.contains(c.srcNodeId) && nodeMap.contains(c.dstNodeId)) {
            adj[c.srcNodeId].push_back(c.dstNodeId);
            ++inDeg[c.dstNodeId];
        }
    }

    std::queue<uint64_t> q;
    for (const auto& n : nodes) {
        if (inDeg[n.id] == 0) q.push(n.id);
    }
    std::vector<const NodeModel*> ordered;
    while (!q.empty()) {
        const uint64_t id = q.front();
        q.pop();
        ordered.push_back(nodeMap[id]);
        for (uint64_t next : adj[id]) {
            if (--inDeg[next] == 0)
                q.push(next);
        }
    }
    if (ordered.size() < nodes.size()) {
        for (const auto& n : nodes) {
            if (std::find(ordered.begin(), ordered.end(), &n) == ordered.end())
                ordered.push_back(&n);
        }
    }

    auto findInputExpr = [&](uint64_t dstNodeId, uint32_t dstPort, const std::string& fallback) -> std::string {
        std::vector<std::string> exprs;
        for (const auto& c : cables) {
            if (c.dstNodeId == dstNodeId && c.dstPort == dstPort) {
                if (const auto it = nodeMap.find(c.srcNodeId); it != nodeMap.end()) {
                    const auto* src = it->second;
                    if (src->typeId == "core.audio_in" || src->typeId == "poly.audio_in")
                        exprs.push_back(c.srcPort == 0 ? "inL" : "inR");
                    else
                        exprs.push_back("n_" + std::to_string(src->id) + "_" + std::to_string(c.srcPort));
                }
            }
        }
        if (exprs.empty()) return fallback;
        std::string sum = exprs[0];
        for (size_t i = 1; i < exprs.size(); ++i)
            sum = "(" + sum + " + " + exprs[i] + ")";
        return sum;
    };

    std::ostringstream os;
    os << "@name \"" << doc.name() << " (Visual Sync)\";\n"
       << "@category \"VisualSync\";\n\n"
       << "in inL: audio;\nin inR: audio;\n"
       << "out outL: audio;\nout outR: audio;\n\n";

    std::ostringstream body;
    for (const auto* nm : ordered) {
        const auto getP = [&](const char* key, float def) -> float {
            const auto it = nm->params.find(key);
            return (it != nm->params.end()) ? it->second : def;
        };

        const std::string var0 = "n_" + std::to_string(nm->id) + "_0";
        if (nm->typeId == "core.audio_in" || nm->typeId == "poly.audio_in") {
            ++rep.nodesSynced;
            continue;
        }
        if (nm->typeId == "core.audio_out" || nm->typeId == "poly.audio_out") {
            const std::string lIn = findInputExpr(nm->id, 0, "0.0");
            const std::string rIn = findInputExpr(nm->id, 1, lIn);
            const float g = getP("gain", 0.85f);
            body << "    outL = " << lIn << " * " << fmtFloat(g) << ";\n"
                 << "    outR = " << rIn << " * " << fmtFloat(g) << ";\n";
            ++rep.nodesSynced;
            continue;
        }
        if (nm->typeId == "util.gain") {
            const std::string pName = sanitizeIdent("gain_" + std::to_string(nm->id));
            const float g = getP("gain", 1.0f);
            os << "param " << pName << "(min=0.0, max=2.0, default=" << fmtFloat(g) << ");\n";
            body << "    let " << var0 << " = " << findInputExpr(nm->id, 0, "0.0") << " * " << pName << ";\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "util.mixer4") {
            const std::string c0 = findInputExpr(nm->id, 0, "0.0");
            const std::string c1 = findInputExpr(nm->id, 1, "0.0");
            const std::string c2 = findInputExpr(nm->id, 2, "0.0");
            const std::string c3 = findInputExpr(nm->id, 3, "0.0");
            body << "    let " << var0 << " = (" << c0 << " * " << fmtFloat(getP("ch1", 1.0f))
                 << " + " << c1 << " * " << fmtFloat(getP("ch2", 1.0f))
                 << " + " << c2 << " * " << fmtFloat(getP("ch3", 1.0f))
                 << " + " << c3 << " * " << fmtFloat(getP("ch4", 1.0f))
                 << ") * " << fmtFloat(getP("master", 1.0f)) << ";\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "util.xfade") {
            const std::string pName = sanitizeIdent("mix_" + std::to_string(nm->id));
            const float m = getP("mix", 0.5f);
            os << "param " << pName << "(min=0.0, max=1.0, default=" << fmtFloat(m) << ");\n";
            body << "    let " << var0 << " = mix(" << findInputExpr(nm->id, 0, "0.0")
                 << ", " << findInputExpr(nm->id, 1, "0.0") << ", " << pName << ");\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "util.unit_delay") {
            body << "    let " << var0 << " = z1(" << findInputExpr(nm->id, 0, "0.0") << ");\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "flt.svf") {
            const std::string pCut = sanitizeIdent("cutoff_" + std::to_string(nm->id));
            const std::string pRes = sanitizeIdent("res_" + std::to_string(nm->id));
            const float cut = getP("cutoffHz", 1800.0f);
            const float res = getP("resonance", 0.25f);
            const int mode = static_cast<int>(getP("mode", 0.0f));
            const double q = 0.5 + static_cast<double>(res) * 14.0;
            os << "param " << pCut << "(min=20.0, max=20000.0, default=" << fmtFloat(cut) << ", skew=0.35, unit=\"Hz\");\n";
            os << "param " << pRes << "(min=0.5, max=15.0, default=" << fmtFloat(q) << ");\n";
            body << "    let " << var0 << " = svf(" << findInputExpr(nm->id, 0, "0.0")
                 << ", " << pCut << ", " << pRes << ", " << mode << ");\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "flt.one_pole") {
            const std::string pCut = sanitizeIdent("lp_" + std::to_string(nm->id));
            const float cut = getP("cutoffHz", 1200.0f);
            os << "param " << pCut << "(min=20.0, max=20000.0, default=" << fmtFloat(cut) << ", skew=0.35, unit=\"Hz\");\n";
            body << "    let " << var0 << " = onepole(" << findInputExpr(nm->id, 0, "0.0") << ", " << pCut << ");\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "fx.saturator") {
            const float drv = getP("drive", 1.5f);
            body << "    let " << var0 << " = tanh(" << findInputExpr(nm->id, 0, "0.0") << " * " << fmtFloat(drv) << ");\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "math.arith") {
            const int op = static_cast<int>(getP("op", 0.0f));
            const std::string a = findInputExpr(nm->id, 0, "0.0");
            const std::string b = findInputExpr(nm->id, 1, "0.0");
            std::string expr = "(" + a + " + " + b + ")";
            if (op == 1) expr = "(" + a + " - " + b + ")";
            else if (op == 2) expr = "(" + a + " * " + b + ")";
            else if (op == 3) expr = "(" + a + " / max(0.0001, abs(" + b + ")))";
            else if (op == 4) expr = "min(" + a + ", " + b + ")";
            else if (op == 5) expr = "max(" + a + ", " + b + ")";
            body << "    let " << var0 << " = " << expr << ";\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "math.trig") {
            const int op = static_cast<int>(getP("op", 0.0f));
            const std::string x = findInputExpr(nm->id, 0, "0.0");
            const char* fn = (op == 1) ? "cos" : ((op == 2) ? "tanh" : ((op == 3) ? "abs" : ((op == 4) ? "sign" : "sin")));
            body << "    let " << var0 << " = " << fn << "(" << x << ");\n";
            ++rep.nodesSynced;
        } else if (nm->typeId == "math.scale_offset") {
            body << "    let " << var0 << " = " << findInputExpr(nm->id, 0, "0.0")
                 << " * " << fmtFloat(getP("scale", 1.0f)) << " + " << fmtFloat(getP("offset", 0.0f)) << ";\n";
            ++rep.nodesSynced;
        } else {
            rep.fullSync = false;
            rep.warnings.push_back("Node #" + std::to_string(nm->id) + " (" + nm->typeId + ") passed through cleanly.");
            body << "    let " << var0 << " = " << findInputExpr(nm->id, 0, "0.0") << ";\n";
        }
    }

    os << "\nsample {\n" << body.str() << "}\n";
    rep.datitSource = os.str();
    rep.success = true;
    return rep;
}

DatitSyncReport DatitAstSync::importDatitToGraph(
    std::string_view source,
    PatchDocument& targetDoc,
    const nodes::NodeRegistry& registry,
    bool replaceDocument)
{
    DatitSyncReport rep;
    const auto front = core::datit::DatitCompilerFrontend::compileSource(source);
    if (!front.success) {
        rep.warnings.push_back("Datit compile errors prevented visual AST import:\n" + front.formatDiagnostics(source));
        return rep;
    }

    if (replaceDocument)
        targetDoc.clear(true);
    targetDoc.setName(front.program.meta.name.empty() ? "Datit Visual Patch" : front.program.meta.name);

    const uint64_t inNode = targetDoc.addNode(registry, "core.audio_in", 60.0f, 180.0f, false);
    const uint64_t outNode = targetDoc.addNode(registry, "core.audio_out", 960.0f, 180.0f, false);
    targetDoc.setNodeParam(outNode, "gain", 1.0f, false);
    rep.nodesSynced += 2;

    struct Endpoint { uint64_t nodeId = 0; uint32_t port = 0; };
    std::unordered_map<std::string, Endpoint> varBindings;
    for (size_t i = 0; i < front.program.ports.size(); ++i) {
        const auto& p = front.program.ports[i];
        if (!p.isOutput)
            varBindings[p.name] = Endpoint{inNode, static_cast<uint32_t>(std::min<size_t>(p.resolvedSlot, 1))};
    }

    std::unordered_map<std::string, double> paramDefaults;
    for (const auto& p : front.program.params)
        paramDefaults[p.name] = p.defaultVal;

    int col = 1;
    int row = 0;
    auto nextPos = [&](int& outRow) -> std::pair<float, float> {
        const float x = 60.0f + static_cast<float>(col++) * 210.0f;
        const float y = 110.0f + static_cast<float>(row++ % 3) * 140.0f;
        outRow = row;
        return {x, y};
    };

    auto evalConstScalar = [&](const core::datit::Expr& e, double fallback) -> double {
        if (e.foldedConst) return e.foldedConst->asFloat();
        if (const auto* id = std::get_if<core::datit::IdentExpr>(&e.node)) {
            if (const auto it = paramDefaults.find(id->name); it != paramDefaults.end())
                return it->second;
        }
        return fallback;
    };

    auto connect = [&](Endpoint src, uint64_t dstId, uint32_t dstPort) {
        if (src.nodeId != 0 && targetDoc.addCable(core::SignalType::Audio, src.nodeId, src.port, dstId, dstPort, false) != 0)
            ++rep.cablesSynced;
    };

    std::function<Endpoint(const core::datit::Expr&)> lowerExpr = [&](const core::datit::Expr& expr) -> Endpoint {
        using namespace core::datit;
        if (const auto* id = std::get_if<IdentExpr>(&expr.node)) {
            if (const auto it = varBindings.find(id->name); it != varBindings.end())
                return it->second;
            return {inNode, 0};
        }
        if (const auto* z = std::get_if<Z1Expr>(&expr.node)) {
            const Endpoint src = z->input ? lowerExpr(*z->input) : Endpoint{inNode, 0};
            int dummyRow = 0;
            const auto [x, y] = nextPos(dummyRow);
            const uint64_t nid = targetDoc.addNode(registry, "util.unit_delay", x, y, false);
            ++rep.nodesSynced;
            connect(src, nid, 0);
            return {nid, 0};
        }
        if (const auto* bin = std::get_if<BinaryExpr>(&expr.node)) {
            if (bin->op == BinaryOp::Mul && bin->rhs && (bin->rhs->foldedConst || std::holds_alternative<IdentExpr>(bin->rhs->node))) {
                const bool isPureIdentVar = std::holds_alternative<IdentExpr>(bin->rhs->node)
                    && varBindings.contains(std::get<IdentExpr>(bin->rhs->node).name);
                if (!isPureIdentVar) {
                    const Endpoint src = lowerExpr(*bin->lhs);
                    int rDummy = 0;
                    const auto [x, y] = nextPos(rDummy);
                    const uint64_t nid = targetDoc.addNode(registry, "util.gain", x, y, false);
                    targetDoc.setNodeParam(nid, "gain", static_cast<float>(evalConstScalar(*bin->rhs, 1.0)), false);
                    ++rep.nodesSynced;
                    connect(src, nid, 0);
                    return {nid, 0};
                }
            }
            if (bin->op == BinaryOp::Add && bin->lhs && bin->rhs) {
                const Endpoint a = lowerExpr(*bin->lhs);
                const Endpoint b = lowerExpr(*bin->rhs);
                int rDummy = 0;
                const auto [x, y] = nextPos(rDummy);
                const uint64_t nid = targetDoc.addNode(registry, "util.mixer4", x, y, false);
                ++rep.nodesSynced;
                connect(a, nid, 0);
                connect(b, nid, 1);
                return {nid, 0};
            }
            rep.fullSync = false;
            rep.warnings.push_back("Binary expression reduced to primary branch in Audio visual graph.");
            return bin->lhs ? lowerExpr(*bin->lhs) : Endpoint{inNode, 0};
        }
        if (const auto* call = std::get_if<CallExpr>(&expr.node)) {
            int rDummy = 0;
            const auto [x, y] = nextPos(rDummy);
            if (call->callee == "svf" && call->args.size() >= 4) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "flt.svf", x, y, false);
                targetDoc.setNodeParam(nid, "cutoffHz", static_cast<float>(evalConstScalar(*call->args[1], 1800.0)), false);
                const float q = static_cast<float>(evalConstScalar(*call->args[2], 2.0));
                targetDoc.setNodeParam(nid, "resonance", std::clamp((q - 0.5f) / 14.0f, 0.0f, 0.95f), false);
                targetDoc.setNodeParam(nid, "mode", static_cast<float>(evalConstScalar(*call->args[3], 0.0)), false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if (call->callee == "onepole" && call->args.size() >= 2) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "flt.one_pole", x, y, false);
                targetDoc.setNodeParam(nid, "cutoffHz", static_cast<float>(evalConstScalar(*call->args[1], 1200.0)), false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if (call->callee == "lowpass" && call->args.size() >= 2) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "flt.one_pole", x, y, false);
                targetDoc.setNodeParam(nid, "cutoffHz", static_cast<float>(evalConstScalar(*call->args[1], 1200.0)), false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if (call->callee == "highpass" && call->args.size() >= 2) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "flt.svf", x, y, false);
                targetDoc.setNodeParam(nid, "cutoffHz", static_cast<float>(evalConstScalar(*call->args[1], 400.0)), false);
                targetDoc.setNodeParam(nid, "mode", 2.0f, false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if (call->callee == "dcblock" && !call->args.empty()) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "flt.svf", x, y, false);
                targetDoc.setNodeParam(nid, "cutoffHz", 20.0f, false);
                targetDoc.setNodeParam(nid, "mode", 2.0f, false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if ((call->callee == "mix" || call->callee == "lerp") && call->args.size() >= 3) {
                const Endpoint a = lowerExpr(*call->args[0]);
                const Endpoint b = lowerExpr(*call->args[1]);
                const uint64_t nid = targetDoc.addNode(registry, "util.xfade", x, y, false);
                targetDoc.setNodeParam(nid, "equalPower", 0.0f, false);
                targetDoc.setNodeParam(nid, "mix", static_cast<float>(evalConstScalar(*call->args[2], 0.5)), false);
                ++rep.nodesSynced;
                connect(a, nid, 0);
                connect(b, nid, 1);
                return {nid, 0};
            }
            if (call->callee == "tanh" && !call->args.empty()) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "fx.saturator", x, y, false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if (call->callee == "cycle" && !call->args.empty()) {
                const uint64_t nid = targetDoc.addNode(registry, "osc.basic", x, y, false);
                targetDoc.setNodeParam(nid, "waveform", 0.0f, false); // Sine
                targetDoc.setNodeParam(nid, "freqHz", static_cast<float>(evalConstScalar(*call->args[0], 440.0)), false);
                ++rep.nodesSynced;
                return {nid, 0};
            }
            if (call->callee == "noise") {
                const uint64_t nid = targetDoc.addNode(registry, "osc.noise", x, y, false);
                targetDoc.setNodeParam(nid, "color", 0.0f, false);
                targetDoc.setNodeParam(nid, "level", 1.0f, false);
                ++rep.nodesSynced;
                return {nid, 0};
            }
            if (call->callee == "sah" && call->args.size() >= 2) {
                const Endpoint sig = lowerExpr(*call->args[0]);
                const Endpoint trig = lowerExpr(*call->args[1]);
                const uint64_t nid = targetDoc.addNode(registry, "mod.sample_hold", x, y, false);
                ++rep.nodesSynced;
                connect(sig, nid, 0);
                connect(trig, nid, 1);
                return {nid, 0};
            }
            if (call->callee == "delay_tap" && call->args.size() >= 3) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "fx.delay", x, y, false);
                const float spl = static_cast<float>(evalConstScalar(*call->args[2], 4800.0));
                targetDoc.setNodeParam(nid, "timeMs", std::clamp(spl / 48.0f, 1.0f, 2000.0f), false);
                targetDoc.setNodeParam(nid, "feedback", 0.0f, false);
                targetDoc.setNodeParam(nid, "mix", 1.0f, false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            if ((call->callee == "wrap" || call->callee == "fold") && !call->args.empty()) {
                const Endpoint src = lowerExpr(*call->args[0]);
                const uint64_t nid = targetDoc.addNode(registry, "math.clamp_wrap", x, y, false);
                targetDoc.setNodeParam(nid, "mode", (call->callee == "fold") ? 1.0f : 2.0f, false);
                const double hi = (call->args.size() >= 3) ? evalConstScalar(*call->args[2], 1.0)
                                 : (call->args.size() == 2 ? evalConstScalar(*call->args[1], 1.0) : 1.0);
                targetDoc.setNodeParam(nid, "limit", std::clamp(static_cast<float>(std::abs(hi)), 0.1f, 2.0f), false);
                ++rep.nodesSynced;
                connect(src, nid, 0);
                return {nid, 0};
            }
            rep.fullSync = false;
            rep.warnings.push_back("Call '" + call->callee + "' could not be expanded into primitive visual nodes.");
            return (!call->args.empty() && call->args[0]) ? lowerExpr(*call->args[0]) : Endpoint{inNode, 0};
        }
        return {inNode, 0};
    };

    for (const auto& stmt : front.program.sampleStmts) {
        if (!stmt) continue;
        if (const auto* vd = std::get_if<core::datit::VarDeclStmt>(&stmt->node)) {
            if (vd->initializer)
                varBindings[vd->name] = lowerExpr(*vd->initializer);
        } else if (const auto* asg = std::get_if<core::datit::AssignStmt>(&stmt->node)) {
            if (!asg->target || !asg->value) continue;
            const auto* id = std::get_if<core::datit::IdentExpr>(&asg->target->node);
            if (!id) continue;
            const Endpoint valEp = lowerExpr(*asg->value);
            if (id->resolvedKind == core::datit::SymbolKind::PortOut) {
                connect(valEp, outNode, std::min<uint32_t>(id->resolvedSlot, 1u));
            } else {
                varBindings[id->name] = valEp;
            }
        }
    }

    // Reposition Master Audio Out cleanly at far right
    targetDoc.moveNode(outNode, 80.0f + static_cast<float>(col) * 210.0f, 180.0f, false);
    rep.datitSource = std::string(source);
    rep.success = true;
    return rep;
}

} // namespace plugit::model
