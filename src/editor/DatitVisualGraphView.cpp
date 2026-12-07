#include "plugit/editor/DatitVisualGraphView.h"
#include "plugit/editor/CanvasGeometry.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

namespace {

bool isControlFlowStmt(const core::datit::Stmt& s) noexcept
{
    using namespace core::datit;
    return std::holds_alternative<IfStmt>(s.node)
        || std::holds_alternative<SwitchStmt>(s.node)
        || std::holds_alternative<ForRangeStmt>(s.node)
        || std::holds_alternative<CForStmt>(s.node)
        || std::holds_alternative<WhileStmt>(s.node);
}

std::string summarizeStmtLine(const core::datit::Stmt& s)
{
    using namespace core::datit;
    if (std::holds_alternative<IfStmt>(s.node))       return "Code Box: if / else";
    if (std::holds_alternative<SwitchStmt>(s.node))   return "Code Box: switch / case";
    if (std::holds_alternative<ForRangeStmt>(s.node) || std::holds_alternative<CForStmt>(s.node))
        return "Code Box: for loop";
    if (std::holds_alternative<WhileStmt>(s.node))    return "Code Box: while loop";
    if (const auto* tv = std::get_if<TupleVarDeclStmt>(&s.node)) {
        std::string out = "Tuple: ";
        for (size_t i = 0; i < tv->names.size(); ++i) {
            if (i > 0) out += ", ";
            out += tv->names[i];
        }
        return out;
    }
    return "Code Op";
}

std::string extractSourceSnippet(std::string_view src, uint32_t line1Based, uint32_t maxLines = 4)
{
    if (src.empty()) return {};
    uint32_t curLine = 1;
    std::string out;
    uint32_t collected = 0;
    size_t pos = 0;
    while (pos <= src.size() && collected < maxLines) {
        const size_t nl = src.find('\n', pos);
        const std::string_view lineView = (nl == std::string_view::npos)
            ? src.substr(pos)
            : src.substr(pos, nl - pos);
        if (curLine >= line1Based) {
            std::string trimmed(lineView);
            while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == ' '))
                trimmed.pop_back();
            size_t lead = 0;
            while (lead < trimmed.size() && (trimmed[lead] == ' ' || trimmed[lead] == '\t'))
                ++lead;
            if (!out.empty()) out.push_back('\n');
            out += "L" + std::to_string(curLine) + ": " + trimmed.substr(lead);
            ++collected;
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
        ++curLine;
    }
    return out;
}

} // namespace

DatitVisualGraphView::DatitVisualGraphView(const nodes::NodeRegistry& registry)
    : registry_(registry)
{
}

void DatitVisualGraphView::rebuildFromSource(std::string_view datitSource)
{
    lastSource_ = std::string(datitSource);
    previewDoc_.clear(false);
    nodeMeta_.clear();
    topDecls_.clear();
    paramDecls_.clear();
    feedbackWires_.clear();
    usingAstFallback_ = false;

    const auto fe = core::datit::DatitCompilerFrontend::compileSource(datitSource);
    if (fe.success) {
        const auto& prog = fe.program;
        for (const auto& b : prog.buffers) {
            std::string badge = b.isShared ? "SHARED DATA" : (b.isDelay ? "DELAY" : "DATA");
            topDecls_.push_back({badge, b.name, b.name + "(" + std::to_string(b.capacity) + ")", b.capacity, 0u, b.span.begin.line});
        }
        for (const auto& sp : prog.spectrals) {
            topDecls_.push_back({"SPECTRAL", sp.name, sp.name + "(" + std::to_string(sp.frameSize) + ", " + std::to_string(sp.overlap) + ")",
                                 sp.frameSize, sp.overlap, sp.span.begin.line});
        }
        for (const auto& fd : prog.feeds) {
            topDecls_.push_back({"FEED", fd.name, fd.name, 0u, 0u, fd.span.begin.line});
        }
        if (prog.latencyExpr) {
            topDecls_.push_back({"LATENCY", "latency", std::to_string(prog.evaluatedConstantLatency) + " spl PDC",
                                 prog.evaluatedConstantLatency, 0u, prog.latencyExpr->span.begin.line});
        }
        if (!prog.initStmts.empty()) {
            topDecls_.push_back({"INIT", "init", std::to_string(prog.initStmts.size()) + " stmts",
                                 static_cast<uint32_t>(prog.initStmts.size()), 0u, prog.initStmts.front()->span.begin.line});
        }
        for (const auto& p : prog.params) {
            paramDecls_.push_back(ParamDeclInfo{0, p.name, p.minVal, p.maxVal, p.defaultVal, p.step, p.span.begin.line});
        }
    }

    const auto rep = model::DatitAstSync::importDatitToGraph(datitSource, previewDoc_, registry_, true);
    const bool hasComplexV2 = fe.success && (!fe.program.spectrals.empty() || !fe.program.functions.empty()
                                             || !fe.program.buffers.empty() || !fe.program.states.empty());
    if (rep.success && rep.fullSync && previewDoc_.nodes().size() >= 2 && !hasComplexV2) {
        previewDoc_.arrangeNodesAutoLayout(false);
        size_t idx = 0;
        for (const auto& n : previewDoc_.nodes()) {
            uint32_t ln = 1;
            std::string snip = n.typeId;
            if (fe.success && idx < fe.program.sampleStmts.size())
                ln = fe.program.sampleStmts[idx]->span.begin.line;
            else if (fe.success && !fe.program.params.empty())
                ln = fe.program.params[std::min(idx, fe.program.params.size() - 1)].span.begin.line;
            nodeMeta_[n.id] = PreviewMeta{ln, snip, false, false, {}, n.typeId == "ui.widget_knob"};
            ++idx;
        }
        statusBadge_ = "Live Visual Sync (" + juce::String(previewDoc_.nodes().size()) + " nodes)";
    } else if (fe.success) {
        usingAstFallback_ = true;
        buildAstFallbackGraph(fe.program);
    } else {
        statusBadge_ = "Fix syntax errors to view AST graph";
    }
    if (draggingParamName_.empty())
        fitView();
    else
        repaint();
}

void DatitVisualGraphView::buildAstFallbackGraph(const core::datit::ProgramNode& prog)
{
    previewDoc_.clear(false);
    nodeMeta_.clear();
    feedbackWires_.clear();

    const auto inId = previewDoc_.addNode(registry_, "core.audio_in", 48.0f, 140.0f, false);
    if (auto* nm = previewDoc_.findNode(inId)) nm->label = "IN / SIGNALS";
    nodeMeta_[inId] = PreviewMeta{1, "in1, in2", false, false, {}, false};

    float paramY = 260.0f;
    for (size_t pi = 0; pi < prog.params.size(); ++pi) {
        const auto& p = prog.params[pi];
        const auto pid = previewDoc_.addNode(registry_, "ui.widget_knob", 48.0f, paramY, false);
        if (auto* nm = previewDoc_.findNode(pid)) {
            nm->label = "PARAM: " + p.name;
            const double span = std::max(1.0e-6, p.maxVal - p.minVal);
            nm->params["value"] = static_cast<float>(std::clamp((p.defaultVal - p.minVal) / span, 0.0, 1.0));
        }
        if (pi < paramDecls_.size())
            paramDecls_[pi].previewNodeId = pid;
        nodeMeta_[pid] = PreviewMeta{p.span.begin.line, "param " + p.name, false, false, {}, true};
        paramY += 96.0f;
    }

    float stateY = 100.0f;
    uint64_t prevId = inId;
    for (const auto& s : prog.states) {
        if (s.name.rfind("__fn_", 0) == 0) continue; // Keep specialized clutter compact
        const auto nid = previewDoc_.addNode(registry_, "util.unit_delay", 290.0f, stateY, false);
        if (auto* nm = previewDoc_.findNode(nid)) nm->label = (s.isHistory ? "Z^-1: " : "STATE: ") + s.name;
        previewDoc_.addCable(core::SignalType::Audio, prevId, 0, nid, 0, false);
        nodeMeta_[nid] = PreviewMeta{s.span.begin.line, (s.isHistory ? "history " : "state ") + s.name};
        if (s.isHistory)
            feedbackWires_.push_back({nid, s.name});
        prevId = nid;
        stateY += 92.0f;
    }

    float opX = 540.0f;
    float opY = 110.0f;
    int codeBoxes = 0;
    for (const auto& stmt : prog.sampleStmts) {
        if (!stmt) continue;
        if (isControlFlowStmt(*stmt)) {
            const auto cbId = previewDoc_.addNode(registry_, "datit.vm", opX, opY, false);
            const std::string title = summarizeStmtLine(*stmt);
            if (auto* nm = previewDoc_.findNode(cbId)) {
                nm->label = title;
                nm->customAccentColor = juce::Colour(0xffa78bfa).getARGB();
            }
            std::string snip = extractSourceSnippet(lastSource_, stmt->span.begin.line, 4);
            if (snip.empty())
                snip = title + " (line " + std::to_string(stmt->span.begin.line) + ")";
            nodeMeta_[cbId] = PreviewMeta{stmt->span.begin.line, std::move(snip), true, false, {}, false};
            if (!expandedCodeBoxes_.contains(cbId)) expandedCodeBoxes_[cbId] = false;
            previewDoc_.addCable(core::SignalType::Audio, prevId, 0, cbId, 0, false);
            prevId = cbId;
            opY += 108.0f;
            ++codeBoxes;
            if (codeBoxes >= 3) break;
        } else if (const auto* tv = std::get_if<core::datit::TupleVarDeclStmt>(&stmt->node); tv && tv->names.size() > 1) {
            const auto mrId = previewDoc_.addNode(registry_, "datit.vm", opX, opY, false);
            if (auto* nm = previewDoc_.findNode(mrId)) {
                nm->label = "MULTI-RETURN (" + std::to_string(tv->names.size()) + " outs)";
                nm->customAccentColor = theme::kAccentCyan;
            }
            nodeMeta_[mrId] = PreviewMeta{stmt->span.begin.line, summarizeStmtLine(*stmt), false, true, tv->names, false};
            previewDoc_.addCable(core::SignalType::Audio, prevId, 0, mrId, 0, false);
            prevId = mrId;
            opY += 108.0f;
        }
    }

    const auto vmId = previewDoc_.addNode(registry_, "datit.vm", opX + 240.0f, 130.0f, false);
    if (auto* nm = previewDoc_.findNode(vmId)) {
        nm->label = "DSP KERNEL (" + std::to_string(prog.sampleStmts.size()) + " ops)";
        nm->customAccentColor = theme::kAccentCyan;
    }
    const uint32_t sampleLine = prog.sampleStmts.empty() ? 1u : prog.sampleStmts.front()->span.begin.line;
    nodeMeta_[vmId] = PreviewMeta{sampleLine, std::to_string(prog.sampleStmts.size()) + " sample stmts"};
    previewDoc_.addCable(core::SignalType::Audio, prevId, 0, vmId, 0, false);
    if (!prog.params.empty()) {
        for (const auto& n : previewDoc_.nodes()) {
            if (n.typeId == "ui.widget_knob") {
                previewDoc_.addCable(core::SignalType::Audio, n.id, 0, vmId, 1, false);
                break;
            }
        }
    }

    const auto outId = previewDoc_.addNode(registry_, "core.audio_out", opX + 490.0f, 130.0f, false);
    if (auto* nm = previewDoc_.findNode(outId)) nm->label = "AUDIO OUT";
    const uint32_t outLine = prog.sampleStmts.empty() ? 1u : prog.sampleStmts.back()->span.begin.line;
    nodeMeta_[outId] = PreviewMeta{outLine, "out1, out2"};
    previewDoc_.addCable(core::SignalType::Audio, vmId, 0, outId, 0, false);

    statusBadge_ = "AST v2 (" + juce::String(prog.params.size()) + "p, "
                 + juce::String(topDecls_.size()) + " top, "
                 + juce::String(prog.sampleStmts.size()) + " ops)";
}

void DatitVisualGraphView::highlightLineFromEditor(int line1Based)
{
    uint64_t bestId = 0;
    uint32_t bestDist = 100000u;
    for (const auto& [nid, meta] : nodeMeta_) {
        const uint32_t dist = (meta.srcLine >= static_cast<uint32_t>(line1Based))
            ? (meta.srcLine - static_cast<uint32_t>(line1Based))
            : (static_cast<uint32_t>(line1Based) - meta.srcLine);
        if (dist < bestDist) {
            bestDist = dist;
            bestId = nid;
        }
    }
    if (bestId != cursorMatchedId_) {
        cursorMatchedId_ = bestId;
        repaint();
    }
}

void DatitVisualGraphView::fitView()
{
    if (previewDoc_.nodes().empty()) {
        pan_ = {24.0f, 44.0f};
        zoom_ = 0.85f;
        repaint();
        return;
    }
    float minX = 1.0e6f, minY = 1.0e6f, maxX = -1.0e6f, maxY = -1.0e6f;
    for (const auto& n : previewDoc_.nodes()) {
        const auto b = computeNodeLayout(n).bounds;
        minX = std::min(minX, b.getX()); minY = std::min(minY, b.getY());
        maxX = std::max(maxX, b.getRight()); maxY = std::max(maxY, b.getBottom());
    }
    const float gw = std::max(240.0f, maxX - minX + 90.0f);
    const float gh = std::max(180.0f, maxY - minY + 120.0f);
    const float vw = static_cast<float>(std::max(160, getWidth() - 32));
    const float vh = static_cast<float>(std::max(140, getHeight() - 80));
    zoom_ = std::clamp(std::min(vw / gw, vh / gh), 0.35f, 1.15f);
    const float cx = (minX + maxX) * 0.5f;
    const float cy = (minY + maxY) * 0.5f;
    pan_ = {static_cast<float>(getWidth()) * 0.5f - cx * zoom_, static_cast<float>(getHeight()) * 0.5f - cy * zoom_ + 18.0f};
    repaint();
}

void DatitVisualGraphView::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(theme::kBgCanvas));

    const float step = 24.0f * zoom_;
    if (step >= 8.0f) {
        g.setColour(juce::Colour(0xff1b2836));
        const float sx = std::fmod(pan_.x, step);
        const float sy = std::fmod(pan_.y, step);
        for (float x = sx; x < static_cast<float>(getWidth()); x += step)
            for (float y = sy; y < static_cast<float>(getHeight()); y += step)
                g.fillRect(x, y, 1.4f, 1.4f);
    }

    g.saveState();
    g.addTransform(juce::AffineTransform::scale(zoom_).translated(pan_.x, pan_.y));

    for (const auto& c : previewDoc_.cables()) {
        const auto* s = previewDoc_.findNode(c.srcNodeId);
        const auto* d = previewDoc_.findNode(c.dstNodeId);
        if (!s || !d) continue;
        const auto sl = computeNodeLayout(*s);
        const auto dl = computeNodeLayout(*d);
        juce::Point<float> pA, pB;
        bool okA = false, okB = false;
        for (const auto& p : sl.ports) if (p.isOutput && p.localIndex == c.srcPort) { pA = p.center; okA = true; break; }
        for (const auto& p : dl.ports) if (!p.isOutput && p.localIndex == c.dstPort) { pB = p.center; okB = true; break; }
        if (okA && okB) {
            const float dx = std::max(40.0f, std::abs(pB.x - pA.x) * 0.5f);
            juce::Path path;
            path.startNewSubPath(pA);
            path.cubicTo(pA.x + dx, pA.y, pB.x - dx, pB.y, pB.x, pB.y);
            g.setColour(colourForSignal(c.signalType).withAlpha(0.85f));
            g.strokePath(path, juce::PathStrokeType(2.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Data->Audio auto-smoothing step-to-wave badge
            const auto sMeta = nodeMeta_.find(s->id);
            if (c.signalType == core::SignalType::Audio && sMeta != nodeMeta_.end() && sMeta->second.isDataRateSource) {
                const auto mid = pA.getPointOnCircumference(0.0f, 0.0f);
                (void)mid;
                const juce::Point<float> ctr((pA.x + pB.x) * 0.5f, (pA.y + pB.y) * 0.5f);
                const juce::Rectangle<float> badge(ctr.x - 16.0f, ctr.y - 9.0f, 32.0f, 18.0f);
                g.setColour(juce::Colour(0xee0b131b));
                g.fillRoundedRectangle(badge, 4.0f);
                g.setColour(colourForSignal(core::SignalType::Audio));
                g.drawRoundedRectangle(badge, 4.0f, 1.0f);
                g.setFont(8.5f);
                g.drawText("D->A", badge, juce::Justification::centred);
            }
        }
    }

    // Dashed feedback loop arcs for `history` state nodes
    for (const auto& fb : feedbackWires_) {
        const auto* nm = previewDoc_.findNode(fb.nodeId);
        if (!nm) continue;
        const auto l = computeNodeLayout(*nm);
        const float yBot = l.bounds.getBottom() + 14.0f;
        juce::Path p;
        p.startNewSubPath(l.bounds.getRight(), l.bounds.getCentreY());
        p.cubicTo(l.bounds.getRight() + 26.0f, yBot, l.bounds.getX() - 26.0f, yBot, l.bounds.getX(), l.bounds.getCentreY());
        juce::Path dashed;
        const float dashLens[2] = {5.0f, 4.0f};
        juce::PathStrokeType(1.8f).createDashedStroke(dashed, p, dashLens, 2);
        g.setColour(juce::Colour(0xff38bdf8).withAlpha(0.75f));
        g.fillPath(dashed);
    }

    for (const auto& n : previewDoc_.nodes()) {
        const auto layout = computeNodeLayout(n);
        const bool sel = (n.id == selectedId_ || n.id == cursorMatchedId_);
        const auto metaIt = nodeMeta_.find(n.id);
        const bool isCodeBox = (metaIt != nodeMeta_.end() && metaIt->second.isCodeBox);
        const bool isMultiRet = (metaIt != nodeMeta_.end() && metaIt->second.isMultiReturn);

        if (n.id == cursorMatchedId_) {
            g.setColour(juce::Colour(theme::kAccentCyan).withAlpha(0.14f));
            g.fillRoundedRectangle(layout.bounds.expanded(5.0f), 9.0f);
        }
        g.setColour(isCodeBox ? juce::Colour(0xff141129) : juce::Colour(theme::kBgCard));
        g.fillRoundedRectangle(layout.bounds, 7.0f);
        g.setColour(sel ? juce::Colour(theme::kAccentCyan)
                        : (isCodeBox ? juce::Colour(0xffa78bfa) : juce::Colour(theme::kBorderBright)));
        g.drawRoundedRectangle(layout.bounds, 7.0f, sel ? 2.0f : 1.1f);

        const auto hdr = layout.bounds.withHeight(kNodeHeaderHeight);
        g.setColour(sel ? juce::Colour(0xff102c3d) : (isCodeBox ? juce::Colour(0xff221b40) : juce::Colour(theme::kBgElevated)));
        g.fillRoundedRectangle(hdr, 7.0f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(n.label, hdr.reduced(8.0f, 0.0f).withTrimmedRight(38.0f), juce::Justification::centredLeft, true);

        const juce::String lineTag = (metaIt != nodeMeta_.end()) ? ("L" + juce::String(metaIt->second.srcLine)) : (usingAstFallback_ ? "AST" : "CODE");
        g.setColour(juce::Colour(theme::kAccentCyan));
        g.setFont(9.5f);
        g.drawText(lineTag, hdr.reduced(6.0f, 0.0f), juce::Justification::centredRight);

        for (const auto& port : layout.ports) {
            g.setColour(colourForSignal(port.type));
            g.fillEllipse(port.center.x - 4.5f, port.center.y - 4.5f, 9.0f, 9.0f);
        }

        if (isMultiRet && metaIt != nodeMeta_.end()) {
            const float xRight = layout.bounds.getRight();
            float py = layout.bounds.getY() + kNodeHeaderHeight + 12.0f;
            for (const auto& outNm : metaIt->second.extraOutputs) {
                g.setColour(colourForSignal(core::SignalType::Audio));
                g.fillEllipse(xRight - 4.5f, py - 4.5f, 9.0f, 9.0f);
                g.setFont(9.0f);
                g.setColour(juce::Colour(theme::kTextSecondary));
                g.drawText(outNm, static_cast<int>(xRight - 72.0f), static_cast<int>(py - 7.0f), 62, 14, juce::Justification::centredRight);
                py += 16.0f;
            }
        } else if (isCodeBox && metaIt != nodeMeta_.end() && expandedCodeBoxes_[n.id]) {
            const auto boxBody = layout.bounds.withTrimmedTop(kNodeHeaderHeight + 6.0f).reduced(8.0f, 6.0f);
            g.setColour(juce::Colour(0xffd8b65a));
            g.setFont(10.0f);
            g.drawFittedText(metaIt->second.codeSnippet, boxBody.toNearestInt(), juce::Justification::centredLeft, 3);
        }

        if (layout.inlineEditorBounds.getHeight() > 0.0f && !isCodeBox && !isMultiRet)
            InlineNodePainter::paintInlineWidget(g, n, layout.inlineEditorBounds);
    }

    if (hoveredPort_) {
        const auto pill = juce::Rectangle<float>(hoveredPort_->worldPos.x + 10.0f, hoveredPort_->worldPos.y - 24.0f, 148.0f, 20.0f);
        g.setColour(juce::Colour(0xf00a1017));
        g.fillRoundedRectangle(pill, 4.0f);
        g.setColour(colourForSignal(hoveredPort_->sigType));
        g.drawRoundedRectangle(pill, 4.0f, 1.0f);
        g.setColour(juce::Colours::white);
        g.setFont(10.0f);
        g.drawText(hoveredPort_->label, pill.reduced(5.0f, 0.0f), juce::Justification::centredLeft);
    }

    g.restoreState();

    // `At the Top` declarations header strip (top-left pinned non-overlapping bar)
    if (!topDecls_.empty()) {
        float x = 10.0f;
        const float maxX = std::max(140.0f, static_cast<float>(getWidth()) - 332.0f);
        for (const auto& d : topDecls_) {
            const juce::String txt = juce::String(d.kindBadge) + ": " + d.label;
            const float w = std::min(190.0f, static_cast<float>(txt.length()) * 6.3f + 16.0f);
            if (x + w > maxX) break;
            const juce::Rectangle<float> chip(x, 10.0f, w, 24.0f);
            g.setColour(juce::Colour(0xe60c131a));
            g.fillRoundedRectangle(chip, 5.0f);
            g.setColour(d.kindBadge == "SPECTRAL" ? juce::Colour(theme::kAccentCyan)
                      : (d.kindBadge == "PDC" || d.kindBadge == "LATENCY") ? juce::Colour(0xffa78bfa)
                      : juce::Colour(0xff34d399));
            g.drawRoundedRectangle(chip, 5.0f, 1.0f);
            g.setFont(10.0f);
            g.drawText(txt, chip.reduced(6.0f, 0.0f), juce::Justification::centred, true);
            x += w + 5.0f;
        }
    }

    // Floating zoom + AST status pills (top-right)
    const auto zoomPill = juce::Rectangle<float>(static_cast<float>(getWidth()) - 320.0f, 10.0f, 74.0f, 24.0f);
    g.setColour(juce::Colour(0xe60c131a));
    g.fillRoundedRectangle(zoomPill, 6.0f);
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRoundedRectangle(zoomPill, 6.0f, 1.0f);
    g.setColour(juce::Colours::white);
    g.setFont(10.5f);
    g.drawText(juce::String(static_cast<int>(std::round(zoom_ * 100.0f))) + "%", zoomPill, juce::Justification::centred);

    const auto pill = juce::Rectangle<float>(static_cast<float>(getWidth()) - 236.0f, 10.0f, 224.0f, 24.0f);
    g.setColour(juce::Colour(0xe60c131a));
    g.fillRoundedRectangle(pill, 6.0f);
    g.setColour(juce::Colour(theme::kBorderBright));
    g.drawRoundedRectangle(pill, 6.0f, 1.0f);
    g.setColour(juce::Colour(theme::kAccentCyan));
    g.setFont(11.0f);
    g.drawText(statusBadge_, pill.reduced(8.0f, 0.0f), juce::Justification::centred);
}

void DatitVisualGraphView::mouseMove(const juce::MouseEvent& e)
{
    const auto wp = juce::Point<float>((e.position.x - pan_.x) / zoom_, (e.position.y - pan_.y) / zoom_);
    std::optional<HoveredPortInfo> hit;
    for (const auto& n : previewDoc_.nodes()) {
        const auto l = computeNodeLayout(n);
        for (const auto& p : l.ports) {
            if (p.center.getDistanceFrom(wp) <= 10.0f) {
                const char* tStr = (p.type == core::SignalType::Audio) ? "audio"
                                 : (p.type == core::SignalType::CV) ? "cv / f64"
                                 : (p.type == core::SignalType::Midi) ? "midi" : "data";
                hit = HoveredPortInfo{n.id, p.center, p.type, std::string(p.name) + " (" + tStr + ")"};
                break;
            }
        }
        if (hit) break;
    }
    if (hit.has_value() != hoveredPort_.has_value() || (hit && hoveredPort_ && hit->label != hoveredPort_->label)) {
        hoveredPort_ = hit;
        repaint();
    }
}

void DatitVisualGraphView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const juce::Point<float> before((e.position.x - pan_.x) / zoom_, (e.position.y - pan_.y) / zoom_);
    zoom_ = std::clamp(zoom_ * (wheel.deltaY > 0.0f ? 1.12f : 0.89f), 0.35f, 2.0f);
    pan_ = e.position - before * zoom_;
    repaint();
}

} // namespace plugit::editor
