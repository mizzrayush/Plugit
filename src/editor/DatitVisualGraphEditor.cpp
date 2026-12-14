#include "plugit/editor/DatitVisualGraphView.h"
#include "plugit/editor/CanvasGeometry.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <regex>
#include <sstream>

namespace plugit::editor {

namespace {

std::string formatParamLiteral(double v)
{
    if (std::abs(v - std::round(v)) < 1.0e-5)
        return std::to_string(static_cast<long long>(std::llround(v))) + ".0";
    std::ostringstream os;
    os << std::fixed << std::setprecision(4) << v;
    std::string s = os.str();
    while (s.size() > 3 && s.back() == '0' && s[s.size() - 2] != '.')
        s.pop_back();
    return s;
}

std::string rewriteParamDefaultInSource(const std::string& src, const std::string& paramName, double newDefault)
{
    const std::string valStr = formatParamLiteral(newDefault);
    // Pattern 1: param name = defaultVal (min .. max)
    const std::regex assignRe("(\\bparam\\s+" + paramName + "\\s*=\\s*)([-+]?[0-9]*\\.?[0-9]+)([^\\n]*)");
    std::smatch mAssign;
    if (std::regex_search(src, mAssign, assignRe)) {
        return src.substr(0, static_cast<size_t>(mAssign.position(2)))
             + valStr
             + src.substr(static_cast<size_t>(mAssign.position(2) + mAssign.length(2)));
    }

    // Pattern 2: param name: min..max = defaultVal
    const std::regex colonRe("(\\bparam\\s+" + paramName + "\\s*:[^\\n=]*=\\s*)([-+]?[0-9]*\\.?[0-9]+)([^\\n]*)");
    std::smatch mColon;
    if (std::regex_search(src, mColon, colonRe)) {
        return src.substr(0, static_cast<size_t>(mColon.position(2)))
             + valStr
             + src.substr(static_cast<size_t>(mColon.position(2) + mColon.length(2)));
    }

    // Pattern 3: param name(min=..., max=..., default=...)
    const std::regex paramRe("(\\bparam\\s+" + paramName + "\\s*\\()([^)]*)(\\))");
    std::smatch m;
    if (!std::regex_search(src, m, paramRe))
        return src;

    const std::string inside = m[2].str();
    const std::regex defRe("(\\bdefault\\s*=\\s*)([-+]?[0-9]*\\.?[0-9]+)");
    std::smatch mDef;
    std::string updatedInside;
    if (std::regex_search(inside, mDef, defRe)) {
        updatedInside = inside.substr(0, static_cast<size_t>(mDef.position(2)))
                      + valStr
                      + inside.substr(static_cast<size_t>(mDef.position(2) + mDef.length(2)));
    } else {
        updatedInside = inside.empty() ? ("default=" + valStr) : (inside + ", default=" + valStr);
    }
    return src.substr(0, static_cast<size_t>(m.position(2)))
         + updatedInside
         + src.substr(static_cast<size_t>(m.position(2) + m.length(2)));
}

std::string rewriteSpectralSpecInSource(const std::string& src, const std::string& specName, uint32_t frameSize, uint32_t overlap)
{
    const std::regex specRe("(\\bspectral\\s+" + specName + "\\s*\\()([^)]*)(\\))");
    std::smatch m;
    if (!std::regex_search(src, m, specRe))
        return src;
    return src.substr(0, static_cast<size_t>(m.position(2)))
         + std::to_string(frameSize) + ", " + std::to_string(overlap)
         + src.substr(static_cast<size_t>(m.position(2) + m.length(2)));
}

std::string rewriteDelayCapInSource(const std::string& src, const std::string& delayName, uint32_t capacity)
{
    const std::regex dlyRe("(\\bdelay\\s+" + delayName + "\\s*\\()([^)]*)(\\))");
    std::smatch m;
    if (!std::regex_search(src, m, dlyRe))
        return src;
    return src.substr(0, static_cast<size_t>(m.position(2)))
         + std::to_string(capacity)
         + src.substr(static_cast<size_t>(m.position(2) + m.length(2)));
}

std::string insertTopLevelDecl(const std::string& src, const std::string& declLine)
{
    const size_t samplePos = src.find("sample {");
    const size_t pos = (samplePos != std::string::npos) ? samplePos : src.size();
    std::string prefix = src.substr(0, pos);
    if (!prefix.empty() && prefix.back() != '\n')
        prefix.push_back('\n');
    return prefix + declLine + "\n" + src.substr(pos);
}

std::string insertSampleStatement(const std::string& src, const std::string& stmtLine)
{
    const size_t samplePos = src.find("sample {");
    if (samplePos != std::string::npos) {
        const size_t openBrace = samplePos + 7;
        return src.substr(0, openBrace + 1) + "\n    " + stmtLine + src.substr(openBrace + 1);
    }
    std::string out = src;
    if (!out.empty() && out.back() != '\n')
        out.push_back('\n');
    return out + stmtLine + "\n";
}

} // namespace

void DatitVisualGraphView::openTopChipMenu(const TopDeclSummary& decl, juce::Point<int> screenPos)
{
    juce::PopupMenu m;
    m.addItem(1, "Jump to Line " + juce::String(decl.line));

    if (decl.kindBadge == "SPECTRAL") {
        m.addSeparator();
        m.addSectionHeader("FFT Frame Size (Overlap = " + juce::String(decl.paramB) + "x)");
        constexpr uint32_t kFrames[] = {256u, 512u, 1024u, 2048u};
        for (int i = 0; i < 4; ++i)
            m.addItem(100 + i, juce::String(kFrames[i]) + " samples", true, decl.paramA == kFrames[i]);
        m.addSeparator();
        m.addSectionHeader("STFT Overlap Factor");
        constexpr uint32_t kOverlaps[] = {4u, 8u};
        for (int i = 0; i < 2; ++i)
            m.addItem(200 + i, juce::String(kOverlaps[i]) + "x overlap", true, decl.paramB == kOverlaps[i]);
    } else if (decl.kindBadge == "DELAY") {
        m.addSeparator();
        m.addSectionHeader("Delay Line Capacity");
        constexpr uint32_t kCaps[] = {1024u, 4096u, 16384u, 48000u, 96000u};
        for (int i = 0; i < 5; ++i)
            m.addItem(300 + i, juce::String(kCaps[i]) + " samples", true, decl.paramA == kCaps[i]);
    }

    juce::Component::SafePointer<DatitVisualGraphView> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPos.x, screenPos.y, 1, 1}),
                    [safeThis, decl](int choice) {
                        if (safeThis == nullptr || choice <= 0) return;
                        if (choice == 1) {
                            if (safeThis->onFocusSourceLine)
                                safeThis->onFocusSourceLine(static_cast<int>(decl.line));
                            return;
                        }
                        constexpr uint32_t kFrames[] = {256u, 512u, 1024u, 2048u};
                        constexpr uint32_t kOverlaps[] = {4u, 8u};
                        constexpr uint32_t kCaps[] = {1024u, 4096u, 16384u, 48000u, 96000u};

                        std::string updated = safeThis->lastSource_;
                        if (choice >= 100 && choice < 104)
                            updated = rewriteSpectralSpecInSource(safeThis->lastSource_, decl.name, kFrames[choice - 100], std::max(4u, decl.paramB));
                        else if (choice >= 200 && choice < 202)
                            updated = rewriteSpectralSpecInSource(safeThis->lastSource_, decl.name, std::max(64u, decl.paramA), kOverlaps[choice - 200]);
                        else if (choice >= 300 && choice < 305)
                            updated = rewriteDelayCapInSource(safeThis->lastSource_, decl.name, kCaps[choice - 300]);

                        if (updated != safeThis->lastSource_ && safeThis->onSourceRewritten)
                            safeThis->onSourceRewritten(updated);
                    });
}

void DatitVisualGraphView::openParamContextMenu(const ParamDeclInfo& param, juce::Point<int> screenPos)
{
    juce::PopupMenu m;
    m.addSectionHeader("Param: " + juce::String(param.name));
    m.addItem(1, "Jump to Line " + juce::String(param.line));
    m.addSeparator();
    m.addItem(2, "Set Default -> Min (" + juce::String(formatParamLiteral(param.minVal)) + ")");
    m.addItem(3, "Set Default -> Mid (" + juce::String(formatParamLiteral(0.5 * (param.minVal + param.maxVal))) + ")");
    m.addItem(4, "Set Default -> Max (" + juce::String(formatParamLiteral(param.maxVal)) + ")");

    juce::Component::SafePointer<DatitVisualGraphView> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPos.x, screenPos.y, 1, 1}),
                    [safeThis, param](int choice) {
                        if (!safeThis || choice <= 0) return;
                        if (choice == 1) {
                            if (safeThis->onFocusSourceLine)
                                safeThis->onFocusSourceLine(static_cast<int>(param.line));
                            return;
                        }
                        double target = param.defaultVal;
                        if (choice == 2) target = param.minVal;
                        else if (choice == 3) target = 0.5 * (param.minVal + param.maxVal);
                        else if (choice == 4) target = param.maxVal;
                        const std::string updated = rewriteParamDefaultInSource(safeThis->lastSource_, param.name, target);
                        if (updated != safeThis->lastSource_ && safeThis->onSourceRewritten)
                            safeThis->onSourceRewritten(updated);
                    });
}

void DatitVisualGraphView::openCanvasInsertMenu(juce::Point<int> screenPos)
{
    juce::PopupMenu m;
    m.addSectionHeader("Insert Datit Block into Visual Patch");
    m.addItem(1, "+ Param Declaration (gain/cutoff)");
    m.addItem(2, "+ Delay Line Buffer (4096 spl)");
    m.addItem(3, "+ Spectral STFT Block (1024, 4)");
    m.addSeparator();
    m.addItem(4, "+ SVF Filter Stage (sample)");
    m.addItem(5, "+ Soft Saturator Stage (sample)");
    m.addSeparator();
    m.addItem(6, "Reset Pan / Fit View");

    juce::Component::SafePointer<DatitVisualGraphView> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPos.x, screenPos.y, 1, 1}),
                    [safeThis](int choice) {
                        if (!safeThis || choice <= 0) return;
                        if (choice == 6) {
                            safeThis->fitView();
                            return;
                        }
                        std::string updated = safeThis->lastSource_;
                        auto uniqueSuffix = [&updated](const std::string& base) {
                            std::string name = base;
                            int idx = 1;
                            while (updated.find(name) != std::string::npos)
                                name = base + std::to_string(++idx);
                            return name;
                        };
                        if (choice == 1) {
                            const std::string p = uniqueSuffix("macroGain");
                            updated = insertTopLevelDecl(updated, "param " + p + "(min=0.0, max=1.0, default=0.5);");
                        } else if (choice == 2) {
                            const std::string d = uniqueSuffix("dlyLine");
                            updated = insertTopLevelDecl(updated, "delay " + d + "(4096);");
                        } else if (choice == 3) {
                            const std::string sp = uniqueSuffix("specStage");
                            updated = insertTopLevelDecl(updated, "spectral " + sp + "(1024, 4) {\n    mag = mag;\n}");
                        } else if (choice == 4) {
                            const std::string v = uniqueSuffix("fltStage");
                            updated = insertSampleStatement(updated, "let " + v + " = svf(inL, 1200.0, 0.7, 0);");
                        } else if (choice == 5) {
                            updated = insertSampleStatement(updated, "outL = tanh(outL * 1.4);");
                        }
                        if (updated != safeThis->lastSource_ && safeThis->onSourceRewritten)
                            safeThis->onSourceRewritten(updated);
                    });
}

void DatitVisualGraphView::mouseDown(const juce::MouseEvent& e)
{
    dragStart_ = e.position;
    panStart_ = pan_;
    draggingParamName_.clear();
    lastEmittedParamText_.clear();

    // `At the Top` declaration chips: interactive popup menus for SPECTRAL / DELAY, or jump-to-line
    if (!topDecls_.empty() && e.position.y >= 10.0f && e.position.y <= 34.0f) {
        float x = 10.0f;
        const float maxX = std::max(140.0f, static_cast<float>(getWidth()) - 332.0f);
        for (const auto& d : topDecls_) {
            const juce::String txt = juce::String(d.kindBadge) + ": " + d.label;
            const float w = std::min(190.0f, static_cast<float>(txt.length()) * 6.3f + 16.0f);
            if (x + w > maxX) break;
            if (e.position.x >= x && e.position.x <= x + w) {
                if (d.kindBadge == "SPECTRAL" || d.kindBadge == "DELAY")
                    openTopChipMenu(d, e.getScreenPosition());
                else if (onFocusSourceLine)
                    onFocusSourceLine(static_cast<int>(d.line));
                return;
            }
            x += w + 5.0f;
        }
    }

    const auto wp = juce::Point<float>((e.position.x - pan_.x) / zoom_, (e.position.y - pan_.y) / zoom_);
    for (auto it = previewDoc_.nodes().rbegin(); it != previewDoc_.nodes().rend(); ++it) {
        if (computeNodeLayout(*it).bounds.contains(wp)) {
            selectedId_ = it->id;
            const auto mit = nodeMeta_.find(it->id);

            for (const auto& p : paramDecls_) {
                if (p.previewNodeId == it->id) {
                    if (e.mods.isPopupMenu()) {
                        openParamContextMenu(p, e.getScreenPosition());
                        return;
                    }
                    draggingParamName_ = p.name;
                    dragParamStartVal_ = p.defaultVal;
                    break;
                }
            }

            if (mit != nodeMeta_.end() && mit->second.isCodeBox && !e.mods.isPopupMenu())
                expandedCodeBoxes_[it->id] = !expandedCodeBoxes_[it->id];

            repaint();
            if (onFocusSourceLine)
                onFocusSourceLine(mit != nodeMeta_.end() ? static_cast<int>(mit->second.srcLine) : 1);
            return;
        }
    }

    if (e.mods.isPopupMenu()) {
        openCanvasInsertMenu(e.getScreenPosition());
    }
}

void DatitVisualGraphView::mouseDrag(const juce::MouseEvent& e)
{
    if (!draggingParamName_.empty()) {
        for (const auto& entry : paramDecls_) {
            if (entry.name != draggingParamName_) continue;
            const ParamDeclInfo p = entry;
            const double span = std::max(1.0e-6, p.maxVal - p.minVal);
            const double deltaFrac = static_cast<double>(e.position.x - dragStart_.x) / 140.0;
            double nextVal = std::clamp(dragParamStartVal_ + deltaFrac * span, p.minVal, p.maxVal);
            if (p.step > 0.0) {
                nextVal = p.minVal + std::round((nextVal - p.minVal) / p.step) * p.step;
                nextVal = std::clamp(nextVal, p.minVal, p.maxVal);
            }
            const std::string formatted = formatParamLiteral(nextVal);
            if (formatted != lastEmittedParamText_) {
                lastEmittedParamText_ = formatted;
                const std::string updated = rewriteParamDefaultInSource(lastSource_, p.name, nextVal);
                if (updated != lastSource_ && onSourceRewritten)
                    onSourceRewritten(updated);
            }
            return;
        }
    }

    pan_ = panStart_ + (e.position - dragStart_);
    repaint();
}

void DatitVisualGraphView::mouseUp(const juce::MouseEvent&)
{
    draggingParamName_.clear();
    lastEmittedParamText_.clear();
}

} // namespace plugit::editor
