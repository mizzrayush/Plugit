#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/MaterialBrowserDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/SceneShaderIdeDialog.h"
#include "plugit/editor/WorldLevelEditorDialog.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/Vst3PluginScanner.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

namespace {
struct NodeAppearanceClip {
    bool valid = false;
    uint32_t accentColor = 0;
    model::NodeViewMode viewMode = model::NodeViewMode::ShowParams;
    float customHeight = 0.0f;
};
NodeAppearanceClip& sharedNodeAppearClip()
{
    static NodeAppearanceClip clip;
    return clip;
}
} // namespace

int NodeCanvasComponent::hitTestFrameResizeHandle(juce::Rectangle<float> fr, juce::Point<float> pt) noexcept
{
    constexpr float kR = 9.0f;
    const std::array<juce::Point<float>, 8> pts = {{
        {fr.getX(), fr.getY()},
        {fr.getCentreX(), fr.getY()},
        {fr.getRight(), fr.getY()},
        {fr.getRight(), fr.getCentreY()},
        {fr.getRight(), fr.getBottom()},
        {fr.getCentreX(), fr.getBottom()},
        {fr.getX(), fr.getBottom()},
        {fr.getX(), fr.getCentreY()}
    }};
    for (int i = 0; i < 8; ++i) {
        if (pts[static_cast<size_t>(i)].getDistanceFrom(pt) <= kR)
            return i;
    }
    return -1;
}

std::string NodeCanvasComponent::converterTypeForSignals(core::SignalType src, core::SignalType dst) noexcept
{
    if (src == dst) return {};
    if (src == core::SignalType::CV && dst == core::SignalType::Audio) return "cv.to_audio";
    if (src == core::SignalType::Audio && dst == core::SignalType::CV) return "audio.to_cv";
    if (src == core::SignalType::CV && dst == core::SignalType::Data) return "conv.cv_to_data";
    if (src == core::SignalType::Data && dst == core::SignalType::CV) return "conv.data_to_cv";
    if (src == core::SignalType::Midi && dst == core::SignalType::CV) return "midi.note_to_cv";
    return {};
}

void NodeCanvasComponent::paintGroupFrames(juce::Graphics& g, const model::PatchDocument& doc) const
{
    for (const auto& f : doc.frames()) {
        const juce::Rectangle<float> r(f.x, f.y, f.w, f.h);
        const juce::Colour accent(f.accentColor);
        const bool isActive = (f.id == activeFrameId_);
        g.setColour(accent.withAlpha(0.06f));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(accent.withAlpha(isActive ? 0.85f : 0.35f));
        g.drawRoundedRectangle(r, 10.0f, 1.4f);

        const auto hdr = r.withHeight(26.0f);
        g.setColour(accent.withAlpha(0.16f));
        g.fillRoundedRectangle(hdr, 10.0f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
        g.drawText(f.title, hdr.reduced(10.0f, 0.0f).withTrimmedRight(24.0f), juce::Justification::centredLeft);

        g.setColour(juce::Colour(theme::kTextSecondary));
        g.setFont(11.0f);
        g.drawText("x", juce::Rectangle<float>(r.getRight() - 22.0f, r.getY() + 4.0f, 16.0f, 18.0f), juce::Justification::centred);

        // 8-handle resize pips (MNodes Frame Editing parity 5.11)
        const std::array<juce::Point<float>, 8> handles = {{
            {r.getX(), r.getY()}, {r.getCentreX(), r.getY()}, {r.getRight(), r.getY()}, {r.getRight(), r.getCentreY()},
            {r.getRight(), r.getBottom()}, {r.getCentreX(), r.getBottom()}, {r.getX(), r.getBottom()}, {r.getX(), r.getCentreY()}
        }};
        g.setColour(accent.withAlpha(isActive ? 0.9f : 0.4f));
        for (const auto& hp : handles)
            g.fillRect(hp.x - 3.0f, hp.y - 3.0f, 6.0f, 6.0f);
    }
}

void NodeCanvasComponent::paintDragDropPreview(juce::Graphics& g) const
{
    if (!dragDropActive_) return;
    float gx = dragDropWorld_.x - kNodeWidth * 0.5f;
    float gy = dragDropWorld_.y - 32.0f;
    if (snapEnabled_) {
        gx = std::round(gx / gridStep_) * gridStep_;
        gy = std::round(gy / gridStep_) * gridStep_;
    }
    const juce::Rectangle<float> preview(gx, gy, kNodeWidth, 76.0f);
    const auto col = dropSpliceCableId_ != 0 ? juce::Colour(theme::kAccentGreen) : juce::Colour(theme::kAccentCyan);
    g.setColour(col.withAlpha(0.16f));
    g.fillRoundedRectangle(preview, 7.0f);
    g.setColour(col.withAlpha(0.9f));
    g.drawRoundedRectangle(preview, 7.0f, 1.8f);
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(dropSpliceCableId_ != 0 ? ("Auto-Splice: " + juce::String(dragDropTypeId_)) : juce::String(dragDropTypeId_),
               preview.reduced(8.0f), juce::Justification::centred);
}

void NodeCanvasComponent::paintLiveSignalProbe(juce::Graphics& g) const
{
    const auto readout = processor_.getProbeReadout();
    if (!readout.active && hoveredCableId_ == 0) return;

    const auto sigType = readout.active ? readout.type : core::SignalType::Audio;
    core::VisualTelemetryFrame tele{};
    processor_.readVisualTelemetry(tele);

    juce::String header;
    if (readout.active && (readout.type == core::SignalType::Audio || readout.type == core::SignalType::CV)) {
        const float db = (readout.rmsValue > 1.0e-5f) ? (20.0f * std::log10(readout.rmsValue)) : -100.0f;
        header = juce::String(readout.type == core::SignalType::Audio ? "Audio  " : "CV  ")
               + juce::String(readout.instantValue, 3) + "  (" + juce::String(db, 1) + " dBFS)";
    } else if (readout.active && readout.type == core::SignalType::Midi) {
        header = "MIDI  " + juce::String(readout.eventCount) + " ev/blk";
    } else if (readout.active) {
        header = "Data  " + juce::String(readout.eventCount) + " atom/blk";
    } else {
        header = "Wire Probe";
    }

    const bool showWave = readout.active && readout.type == core::SignalType::Audio;
    const bool showCvBar = readout.active && readout.type == core::SignalType::CV;
    const float cardW = 204.0f;
    const float cardH = (showWave ? 54.0f : (showCvBar ? 40.0f : 26.0f));
    const juce::Rectangle<float> pill(probeAnchorWorld_.x + 12.0f, probeAnchorWorld_.y - cardH - 6.0f, cardW, cardH);

    g.setColour(juce::Colour(0xf20a1017));
    g.fillRoundedRectangle(pill, 6.0f);
    g.setColour(colourForSignal(sigType));
    g.drawRoundedRectangle(pill, 6.0f, 1.1f);
    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText(header, pill.reduced(7.0f, 3.0f).withHeight(16.0f), juce::Justification::centredLeft, true);

    if (showWave) {
        const auto wr = pill.reduced(7.0f, 4.0f).withTrimmedTop(19.0f);
        g.setColour(juce::Colour(0xff111923));
        g.fillRoundedRectangle(wr, 3.0f);
        juce::Path wave;
        for (size_t i = 0; i < tele.waveformSamples.size(); ++i) {
            const float px = wr.getX() + (static_cast<float>(i) / static_cast<float>(tele.waveformSamples.size() - 1)) * wr.getWidth();
            const float py = wr.getCentreY() - std::clamp(tele.waveformSamples[i], -1.0f, 1.0f) * (wr.getHeight() * 0.44f);
            if (i == 0) wave.startNewSubPath(px, py);
            else wave.lineTo(px, py);
        }
        g.setColour(colourForSignal(sigType));
        g.strokePath(wave, juce::PathStrokeType(1.3f));
    } else if (showCvBar) {
        const auto br = pill.reduced(7.0f, 5.0f).withTrimmedTop(20.0f);
        g.setColour(juce::Colour(0xff111923));
        g.fillRoundedRectangle(br, 3.0f);
        const float midX = br.getCentreX();
        const float norm = std::clamp(readout.instantValue, -1.0f, 1.0f);
        const float fillX = norm >= 0.0f ? midX : midX + norm * br.getWidth() * 0.5f;
        const float fillW = std::abs(norm) * br.getWidth() * 0.5f;
        g.setColour(colourForSignal(sigType));
        g.fillRoundedRectangle(fillX, br.getY(), std::max(2.0f, fillW), br.getHeight(), 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.5f));
        g.drawVerticalLine(static_cast<int>(midX), br.getY(), br.getBottom());
    }
}

void NodeCanvasComponent::paintPinHoverCallout(juce::Graphics& g) const
{
    if (!hoveredPort_) return;
    const auto& doc = activeDocument();
    const auto* nm = doc.findNode(hoveredPort_->nodeId);
    if (!nm) return;
    const auto layout = computeNodeLayout(*nm, &doc, dragMode_ == DragMode::DrawCable);
    const char* portName = "Pin";
    for (const auto& p : layout.ports) {
        if (p.isOutput == hoveredPort_->isOutput && p.localIndex == hoveredPort_->localIndex) {
            portName = p.name;
            break;
        }
    }
    const char* sigName = (hoveredPort_->type == core::SignalType::Audio) ? "Audio"
                        : (hoveredPort_->type == core::SignalType::CV ? "CV/Data"
                        : (hoveredPort_->type == core::SignalType::Midi ? "MIDI" : "Data"));
    juce::String text = juce::String(portName) + " • " + sigName;
    const auto pr = processor_.getProbeReadout();
    if (pr.active && (hoveredPort_->type == core::SignalType::Audio || hoveredPort_->type == core::SignalType::CV))
        text += " • " + juce::String(pr.instantValue, 3);
    const float pillW = std::max(108.0f, static_cast<float>(text.length()) * 6.5f + 16.0f);
    const float px = hoveredPort_->isOutput ? (hoveredPort_->worldCenter.x + 10.0f) : (hoveredPort_->worldCenter.x - pillW - 10.0f);
    const juce::Rectangle<float> pill(px, hoveredPort_->worldCenter.y - 10.0f, pillW, 20.0f);
    g.setColour(juce::Colour(0xf20b1219));
    g.fillRoundedRectangle(pill, 4.0f);
    g.setColour(colourForSignal(hoveredPort_->type));
    g.drawRoundedRectangle(pill, 4.0f, 1.0f);
    g.setColour(juce::Colours::white);
    g.setFont(10.5f);
    g.drawText(text, pill, juce::Justification::centred);
}

void NodeCanvasComponent::enterSelectedSubgraph()
{
    const uint64_t nid = primarySelectedNodeId();
    if (nid == 0) return;
    bool canEnter = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = activeDocument().findNode(nid))
            canEnter = (n->subgraph != nullptr);
    }
    if (!canEnter) return;
    subgraphStack_.push_back(nid);
    selectedNodeIds_.clear();
    resetView();
    if (onSubgraphChanged) onSubgraphChanged();
    notifySelectionChanged();
}

void NodeCanvasComponent::promptRenameSelectedNode()
{
    const uint64_t nid = primarySelectedNodeId();
    if (nid == 0) return;
    juce::String curLabel;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = activeDocument().findNode(nid)) curLabel = n->label;
        else return;
    }
    auto* aw = new juce::AlertWindow("Rename Node", "Enter node label:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("label", curLabel, "Label:");
    aw->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, nid](int res) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (res == 1 && safeThis) {
            const auto t = aw->getTextEditorContents("label").trim().toStdString();
            if (!t.empty()) {
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    if (auto* n = safeThis->activeDocument().findNode(nid)) {
                        safeThis->activeDocument().commitHistoryCheckpoint("Rename Node");
                        n->label = t;
                    }
                }
                if (safeThis->onGraphChanged) safeThis->onGraphChanged();
                safeThis->repaint();
            }
        }
    }));
}

void NodeCanvasComponent::openRenameFrameDialog(uint64_t frameId)
{
    juce::String curTitle;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* f = activeDocument().findGroupFrame(frameId)) curTitle = f->title;
        else return;
    }
    auto* aw = new juce::AlertWindow("Rename Frame", "Enter frame title:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("title", curTitle, "Title:");
    aw->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, frameId](int res) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (res == 1 && safeThis) {
            const auto t = aw->getTextEditorContents("title").trim().toStdString();
            if (!t.empty()) {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                if (auto* f = safeThis->activeDocument().findGroupFrame(frameId)) {
                    safeThis->activeDocument().commitHistoryCheckpoint("Rename Frame");
                    f->title = t;
                }
            }
            safeThis->repaint();
        }
    }));
}

void NodeCanvasComponent::showFrameContextMenu(uint64_t frameId, juce::Point<int>)
{
    juce::PopupMenu m;
    m.addItem(1, "Rename Frame... (F2)");
    juce::PopupMenu colors;
    colors.addItem(10, "Cyan");
    colors.addItem(11, "Violet");
    colors.addItem(12, "Emerald");
    colors.addItem(13, "Amber");
    colors.addItem(14, "Rose");
    m.addSubMenu("Frame Color", colors);
    m.addSeparator();
    m.addItem(2, "Delete Frame Only (Keep Nodes)");
    m.addItem(3, "Delete Frame & Enclosed Nodes (Shift+Del)");
    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, frameId](int r) {
        if (!safeThis || r == 0) return;
        if (r == 1) { safeThis->openRenameFrameDialog(frameId); return; }
        bool recompile = false;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& doc = safeThis->activeDocument();
            if (r == 2) doc.removeGroupFrame(frameId, true, false);
            else if (r == 3) { doc.removeGroupFrame(frameId, true, true); recompile = true; }
            else if (r >= 10 && r <= 14) {
                static constexpr uint32_t kCols[5] = {0xff22d3eeu, 0xffa78bfau, 0xff10b981u, 0xfff59e0bu, 0xffff4d6du};
                if (auto* f = doc.findGroupFrame(frameId)) f->accentColor = kCols[r - 10];
            }
        }
        if (recompile) { safeThis->processor_.recompileGraph(); if (safeThis->onGraphChanged) safeThis->onGraphChanged(); }
        safeThis->repaint();
    });
}

void NodeCanvasComponent::showCableContextMenu(uint64_t cableId, juce::Point<int>)
{
    model::CableModel cab{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        for (const auto& c : activeDocument().cables()) {
            if (c.id == cableId) { cab = c; found = true; break; }
        }
    }
    if (!found) return;
    juce::PopupMenu m;
    m.addItem(1, "Delete Cable");
    m.addSeparator();
    m.addItem(2, "Go to Source Node");
    m.addItem(3, "Go to Destination Node");
    m.addSeparator();
    m.addItem(4, "New Cable from Source");
    m.addItem(5, "New Cable to Destination");
    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, cab](int r) {
        if (!safeThis || r == 0) return;
        if (r == 1) {
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                safeThis->activeDocument().removeCable(cab.id, true);
            }
            safeThis->processor_.recompileGraph();
            if (safeThis->onGraphChanged) safeThis->onGraphChanged();
            safeThis->repaint();
        } else if (r == 2) {
            safeThis->selectNodes({cab.srcNodeId}, true);
        } else if (r == 3) {
            safeThis->selectNodes({cab.dstNodeId}, true);
        } else if (r == 4 || r == 5) {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            const auto& doc = safeThis->activeDocument();
            const uint64_t targetNid = (r == 4) ? cab.srcNodeId : cab.dstNodeId;
            const uint32_t targetPort = (r == 4) ? cab.srcPort : cab.dstPort;
            const bool isOut = (r == 4);
            if (const auto* nm = doc.findNode(targetNid)) {
                const auto lay = computeNodeLayout(*nm, &doc, true);
                for (const auto& p : lay.ports) {
                    if (p.isOutput == isOut && p.localIndex == targetPort) {
                        safeThis->dragMode_ = DragMode::DrawCable;
                        safeThis->cableStartPort_ = PortHit{targetNid, targetPort, isOut, p.type, p.center};
                        safeThis->cableCurrentWorld_ = p.center;
                        break;
                    }
                }
            }
            safeThis->repaint();
        }
    });
}

bool NodeCanvasComponent::isInterestedInDragSource(const SourceDetails& d)
{
    const auto desc = d.description.toString();
    return desc.startsWith("plugit-node:")
        || desc.startsWith("plugit-vst3:")
        || desc.startsWith("plugit-factory-mod:")
        || desc.startsWith("plugit-mod:")
        || desc.startsWith("plugit-subgraph:")
        || desc.startsWith("plugit-help:");
}

void NodeCanvasComponent::itemDragEnter(const SourceDetails& d) { itemDragMove(d); }

void NodeCanvasComponent::itemDragMove(const SourceDetails& d)
{
    dragDropActive_ = true;
    const auto desc = d.description.toString();
    dragDropTypeId_ = desc.startsWith("plugit-vst3:")
                          ? std::string("host.vst3")
                          : desc.fromFirstOccurrenceOf("plugit-node:", false, false).toStdString();
    dragDropWorld_ = screenToWorld(d.localPosition.toFloat());
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        dropSpliceCableId_ = hitTestCable(dragDropWorld_);
    }
    repaint();
}

void NodeCanvasComponent::itemDragExit(const SourceDetails&)
{
    dragDropActive_ = false;
    dropSpliceCableId_ = 0;
    repaint();
}

void NodeCanvasComponent::itemDropped(const SourceDetails& d)
{
    const auto desc = d.description.toString();
    const bool isVst3Drop = desc.startsWith("plugit-vst3:");
    const bool isFactoryModDrop = desc.startsWith("plugit-factory-mod:");
    const bool isModFileDrop = desc.startsWith("plugit-mod:");
    const bool isSubgraphDrop = desc.startsWith("plugit-subgraph:");
    const bool isHelpDrop = desc.startsWith("plugit-help:");

    const auto worldPos = screenToWorld(d.localPosition.toFloat());
    dragDropActive_ = false;
    const uint64_t spliceCid = dropSpliceCableId_;
    dropSpliceCableId_ = 0;

    float nx = worldPos.x - kNodeWidth * 0.5f;
    float ny = worldPos.y - 32.0f;
    if (snapEnabled_) {
        nx = std::round(nx / gridStep_) * gridStep_;
        ny = std::round(ny / gridStep_) * gridStep_;
    }

    uint64_t newNodeId = 0;
    nodes::Vst3HostNode* droppedVst3 = nullptr;
    std::string vst3Path;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();

        if (isFactoryModDrop) {
            const auto specId = desc.fromFirstOccurrenceOf("plugit-factory-mod:", false, false).toStdString();
            const auto entry = model::FactoryModuleLibrary6B::buildModuleEntry(specId, processor_.registry());
            newNodeId = model::ModulePackager::instantiatePackagedModule(doc, processor_.registry(), entry, nx, ny, true);
        } else if (isModFileDrop) {
            const auto rawMod = desc.fromFirstOccurrenceOf("plugit-mod:", false, false);
            const auto hashPos = rawMod.indexOfChar('#');
            const std::filesystem::path modPath((hashPos >= 0 ? rawMod.substring(0, hashPos) : rawMod).toStdString());
            const std::string targetModId = (hashPos >= 0) ? rawMod.substring(hashPos + 1).toStdString() : std::string{};
            model::PackagedModuleEntry entry;
            bool loaded = model::ModulePackager::loadSingleModule(modPath, entry);
            if (!loaded) {
                model::ModulePackBundle pack;
                if (model::ModulePackager::loadModulePack(modPath, pack) && !pack.modules.empty()) {
                    entry = pack.modules.front();
                    for (const auto& m : pack.modules) {
                        if (!targetModId.empty() && (m.meta.id == targetModId || m.meta.name == targetModId)) {
                            entry = m;
                            break;
                        }
                    }
                    loaded = true;
                }
            }
            if (loaded)
                newNodeId = model::ModulePackager::instantiatePackagedModule(doc, processor_.registry(), entry, nx, ny, true);
        } else if (isSubgraphDrop) {
            const auto subPath = desc.fromFirstOccurrenceOf("plugit-subgraph:", false, false).toStdString();
            newNodeId = doc.importSubgraphFromFile(subPath, processor_.registry(), nx, ny, true);
        } else {
            const auto typeId = isVst3Drop
                                    ? std::string("host.vst3")
                                    : (isHelpDrop
                                           ? desc.fromFirstOccurrenceOf("plugit-help:", false, false).toStdString()
                                           : desc.fromFirstOccurrenceOf("plugit-node:", false, false).toStdString());
            if (isVst3Drop)
                vst3Path = desc.fromFirstOccurrenceOf("plugit-vst3:", false, false).toStdString();

            newNodeId = doc.addNode(processor_.registry(), typeId, nx, ny, true);
            if (newNodeId != 0 && isVst3Drop) {
                if (auto* n = doc.findNode(newNodeId)) {
                    droppedVst3 = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
                    if (droppedVst3) {
                        droppedVst3->setPluginPath(vst3Path);
                        if (auto* sc = processor_.vst3Scanner()) {
                            for (const auto& pl : sc->catalogSnapshot().plugins) {
                                if (pl.filePath == vst3Path) {
                                    n->label = pl.name.empty() ? "VST3 Host" : pl.name;
                                    droppedVst3->applyCatalogMetadata(pl);
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        if (newNodeId != 0 && spliceCid != 0)
            doc.spliceNodeOnCable(spliceCid, newNodeId, false);
        if (newNodeId != 0) {
            selectedNodeIds_.clear();
            selectedNodeIds_.insert(newNodeId);
        }
    }
    if (newNodeId != 0 && isVst3Drop && droppedVst3 != nullptr && !vst3Path.empty()) {
        if (auto* sup = processor_.vst3Supervisor()) {
            (void)sup->attachAndLoadNode(newNodeId, droppedVst3, vst3Path, processor_.currentSampleRateHz(), 64);
        }
    }
    if (newNodeId != 0) {
        processor_.recompileGraph();
        notifySelectionChanged();
        if (onGraphChanged) onGraphChanged();
    }
    repaint();
}

void NodeCanvasComponent::autoArrangeGraph()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        activeDocument().arrangeNodesAutoLayout(true);
    }
    fitAllNodes();
    if (onGraphChanged) onGraphChanged();
}

void NodeCanvasComponent::alignSelection(model::PatchDocument::AlignMode mode)
{
    if (selectedNodeIds_.size() < 2) return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        std::vector<uint64_t> ids(selectedNodeIds_.begin(), selectedNodeIds_.end());
        activeDocument().alignSelectedNodes(ids, mode, true);
    }
    repaint();
}

void NodeCanvasComponent::wrapSelectionInFrame()
{
    model::GraphGroupFrame frame;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        if (selectedNodeIds_.empty()) {
            const auto c = viewportCenterWorld();
            frame.x = c.x - 180.0f;
            frame.y = c.y - 120.0f;
            frame.w = 360.0f;
            frame.h = 240.0f;
            frame.title = "Section " + std::to_string(doc.frames().size() + 1);
        } else {
            float minX = 1.0e6f, minY = 1.0e6f, maxX = -1.0e6f, maxY = -1.0e6f;
            for (uint64_t sid : selectedNodeIds_) {
                if (const auto* n = doc.findNode(sid)) {
                    const auto b = computeNodeLayout(*n).bounds;
                    minX = std::min(minX, b.getX()); minY = std::min(minY, b.getY());
                    maxX = std::max(maxX, b.getRight()); maxY = std::max(maxY, b.getBottom());
                }
            }
            frame.x = minX - 24.0f;
            frame.y = minY - 40.0f;
            frame.w = std::max(220.0f, maxX - minX + 48.0f);
            frame.h = std::max(140.0f, maxY - minY + 64.0f);
            frame.title = "Group " + std::to_string(doc.frames().size() + 1);
        }
        activeFrameId_ = doc.addGroupFrame(std::move(frame), true);
    }
    if (onGraphChanged) onGraphChanged();
    repaint();
}

void NodeCanvasComponent::toggleHideUnconnectedSelected()
{
    if (selectedNodeIds_.empty()) return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        bool targetHidden = true;
        if (const auto* n = doc.findNode(*selectedNodeIds_.begin()))
            targetHidden = !n->hiddenUnconnected;
        for (uint64_t sid : selectedNodeIds_)
            doc.setNodeHiddenUnconnected(sid, targetHidden, true);
    }
    repaint();
}

void NodeCanvasComponent::setSelectedViewMode(model::NodeViewMode mode)
{
    if (selectedNodeIds_.empty()) return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        for (uint64_t sid : selectedNodeIds_)
            doc.setNodeViewMode(sid, mode, true);
    }
    repaint();
}

void NodeCanvasComponent::cycleSelectedViewMode()
{
    if (selectedNodeIds_.empty()) return;
    model::NodeViewMode next = model::NodeViewMode::ShowParams;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = activeDocument().findNode(*selectedNodeIds_.begin())) {
            const int m = (static_cast<int>(n->viewMode) + 1) % 3;
            next = static_cast<model::NodeViewMode>(m);
        }
    }
    setSelectedViewMode(next);
}

void NodeCanvasComponent::straightenSelectedCables()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        std::vector<uint64_t> ids(selectedNodeIds_.begin(), selectedNodeIds_.end());
        activeDocument().straightenSelectedCables(ids, true);
    }
    repaint();
}

void NodeCanvasComponent::selectNodes(const std::vector<uint64_t>& ids, bool panToPrimary)
{
    selectedNodeIds_.clear();
    for (uint64_t id : ids) selectedNodeIds_.insert(id);
    if (panToPrimary && !ids.empty()) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = activeDocument().findNode(ids.front())) {
            const auto b = computeNodeLayout(*n, &activeDocument()).bounds;
            centerViewOnWorld(b.getCentreX(), b.getCentreY());
        }
    }
    notifySelectionChanged();
    repaint();
}

void NodeCanvasComponent::navigateToSearchHit(const model::PatchSearchHit& hit)
{
    subgraphStack_ = hit.subgraphPath;
    if (onSubgraphChanged) onSubgraphChanged();
    selectNodes({hit.nodeId}, true);
}

void NodeCanvasComponent::showContextMenuAt(juce::Point<float> worldPos, juce::Point<int> screenPos)
{
    uint64_t hitNodeId = 0;
    model::NodeViewMode hitMode = model::NodeViewMode::ShowParams;
    bool hitHidden = false;
    bool hitBypassed = false;
    bool hitIsSceneNode = false;
    std::string hitTypeId;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = activeDocument();
        for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
            if (computeNodeLayout(*it, &doc).bounds.contains(worldPos)) {
                hitNodeId = it->id;
                hitMode = it->viewMode;
                hitHidden = it->hiddenUnconnected;
                hitBypassed = it->bypassed;
                hitTypeId = it->typeId;
                hitIsSceneNode = (it->typeId == "scene.root" || it->typeId == "scene3d.view"
                                  || it->typeId == "scene2d.world" || it->typeId == "scene3d.world");
                break;
            }
        }
    }

    juce::PopupMenu m;
    if (hitNodeId != 0) {
        if (!selectedNodeIds_.contains(hitNodeId)) {
            selectedNodeIds_.clear();
            selectedNodeIds_.insert(hitNodeId);
            notifySelectionChanged();
        }
        m.addItem(10, "Show Params", true, hitMode == model::NodeViewMode::ShowParams);
        m.addItem(11, "Show UI Only (Ctrl+U)", true, hitMode == model::NodeViewMode::ShowUiOnly);
        m.addItem(12, "Compact Node (Ctrl+K)", true, hitMode == model::NodeViewMode::Compact);
        m.addSeparator();
        m.addItem(13, "Hide Unconnected Pins (H)", true, hitHidden);
        m.addItem(14, "Straighten Connected Cables (Q)");
        m.addItem(15, "Bypass Node (B)", true, hitBypassed);
        m.addItem(16, "Swap Node (Preserve Cables)...");
        m.addItem(17, "Help / Live Example... (F1)");
        uint64_t linkedWidgetId = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            for (const auto& w : processor_.patchDocument().scene().widgets) {
                if (w.binding.targetNodeId == hitNodeId || w.scopeNodeId == hitNodeId || w.appearanceNodeId == hitNodeId) {
                    linkedWidgetId = w.id;
                    break;
                }
            }
        }
        if (linkedWidgetId != 0)
            m.addItem(18, "Show in Front Panel");
        m.addItem(30, "Add to Front Panel");
        m.addItem(31, "Show in Inspector");
        m.addSeparator();
        {
            juce::PopupMenu colorMenu;
            colorMenu.addItem(40, "Automatic (Category)");
            colorMenu.addItem(41, "Cyan");
            colorMenu.addItem(42, "Purple");
            colorMenu.addItem(43, "Emerald");
            colorMenu.addItem(44, "Amber");
            colorMenu.addItem(45, "Pink");
            colorMenu.addItem(46, "Blue");
            colorMenu.addItem(47, "Crimson");
            m.addSubMenu("Colour", colorMenu);
        }
        m.addItem(32, "Rename Node... (F2)");
        m.addItem(33, "Copy Appearance");
        m.addItem(34, "Paste Appearance", sharedNodeAppearClip().valid);
        m.addSeparator();
        m.addItem(35, "Duplicate (Ctrl+D)");
        m.addItem(36, "Delete (Del)");
        m.addSeparator();
        m.addItem(37, "Save As Node Preset...");
        m.addItem(38, "Set Current As Default");
        m.addItem(39, "Reset Node");
        m.addItem(48, "Randomize Params");
        m.addItem(51, "Batch Swap All of Type...");
        if (hitIsSceneNode) {
            auto& live = processor_.liveSceneRuntime();
            m.addSeparator();
            m.addItem(20, "Pin Live Scene Preview");
            m.addItem(21, "Show Interactive Zones", true, live.showZones());
            m.addItem(22, "Edit Interactive Zones", true, live.editZonesMode());
            m.addItem(23, "Edit 3D Objects (Gizmos)", true, live.editObjectsMode());
            m.addItem(24, "Copy Scene Subtree as Script (JS)");
            m.addItem(25, "Restart / Reset Scene Simulation");
        }
        if (hitTypeId == "scene.shader_code" || hitTypeId == "scene.script") {
            m.addSeparator();
            m.addItem(26, hitTypeId == "scene.script" ? "Open Script IDE (QuickJS)..." : "Open Shader Code IDE (GLSL)...");
        } else if (hitTypeId == "scene3d.material" || hitTypeId == "scene3d.env_map") {
            m.addSeparator();
            m.addItem(27, "Open Material & HDR IBL Browser...");
        } else if (hitTypeId == "scene3d.world" || hitTypeId == "scene2d.world") {
            m.addSeparator();
            m.addItem(28, "Open World, Tilemap & Cutter Studio...");
        } else if (hitTypeId == "scene2d.sprite") {
            m.addSeparator();
            m.addItem(29, "Open Pixel Sprite Editor...");
        } else if (hitTypeId == "host.vst3") {
            m.addSeparator();
            m.addItem(49, "Open VST3 GUI...");
            m.addItem(50, "Reload Sandbox Worker");
        }
        m.addSeparator();
    } else {
        m.addItem(1, "Add Node Here...");
        m.addSeparator();
    }

    m.addItem(2, "Wrap Selection in Group Frame");
    m.addItem(19, "Group Selection into Subgraph (Ctrl+G)", !selectedNodeIds_.empty());
    m.addItem(3, "Tidy / Auto-Layout Graph");
    m.addItem(14, "Straighten Selected Cables (Q)");
    m.addSeparator();
    const bool multiSel = selectedNodeIds_.size() >= 2;
    m.addItem(4, "Align Left", multiSel);
    m.addItem(5, "Align Top", multiSel);
    m.addItem(6, "Distribute Horizontally", multiSel);
    m.addItem(7, "Distribute Vertically", multiSel);
    m.addSeparator();
    m.addItem(8, "Fit All Nodes (F)");

    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, worldPos, screenPos, hitNodeId, hitTypeId](int res) {
        if (safeThis == nullptr) return;
        if (res == 1 && safeThis->onRequestPalette) safeThis->onRequestPalette(worldPos, screenPos);
        else if (res == 2) safeThis->wrapSelectionInFrame();
        else if (res == 19) safeThis->encapsulateSelectedIntoSubgraph();
        else if (res == 3) safeThis->autoArrangeGraph();
        else if (res == 4) safeThis->alignSelection(model::PatchDocument::AlignMode::Left);
        else if (res == 5) safeThis->alignSelection(model::PatchDocument::AlignMode::Top);
        else if (res == 6) safeThis->alignSelection(model::PatchDocument::AlignMode::DistributeH);
        else if (res == 7) safeThis->alignSelection(model::PatchDocument::AlignMode::DistributeV);
        else if (res == 8) safeThis->fitAllNodes();
        else if (res == 10) safeThis->setSelectedViewMode(model::NodeViewMode::ShowParams);
        else if (res == 11) safeThis->setSelectedViewMode(model::NodeViewMode::ShowUiOnly);
        else if (res == 12) safeThis->setSelectedViewMode(model::NodeViewMode::Compact);
        else if (res == 13) safeThis->toggleHideUnconnectedSelected();
        else if (res == 14) safeThis->straightenSelectedCables();
        else if (res == 15) safeThis->toggleBypassSelected();
        else if (res == 16 && safeThis->onRequestSwapNode) safeThis->onRequestSwapNode(hitNodeId);
        else if (res == 17 && safeThis->onRequestNodeHelp) safeThis->onRequestNodeHelp(hitNodeId);
        else if (res == 18 && safeThis->onShowWidgetInFrontPanel) {
            uint64_t wid = 0;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                for (const auto& w : safeThis->processor_.patchDocument().scene().widgets) {
                    if (w.binding.targetNodeId == hitNodeId || w.scopeNodeId == hitNodeId || w.appearanceNodeId == hitNodeId) {
                        wid = w.id;
                        break;
                    }
                }
            }
            if (wid != 0) safeThis->onShowWidgetInFrontPanel(wid);
        } else if (res == 20 && safeThis->onRequestPinScenePreview) {
            safeThis->onRequestPinScenePreview(hitNodeId);
        } else if (res == 21) {
            auto& live = safeThis->processor_.liveSceneRuntime();
            live.setShowZones(!live.showZones());
            safeThis->repaint();
        } else if (res == 22) {
            auto& live = safeThis->processor_.liveSceneRuntime();
            const bool next = !live.editZonesMode();
            live.setEditZonesMode(next);
            if (next) live.setShowZones(true);
            safeThis->repaint();
        } else if (res == 23) {
            auto& live = safeThis->processor_.liveSceneRuntime();
            live.setEditObjectsMode(!live.editObjectsMode());
            safeThis->repaint();
        } else if (res == 24) {
            std::string js;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                js = runtime::LiveScene2DRenderer::copySubtreeAsScript(
                    safeThis->activeDocument(), hitNodeId);
            }
            if (!js.empty())
                juce::SystemClipboard::copyTextToClipboard(juce::String(js));
        } else if (res == 25) {
            safeThis->processor_.liveSceneRuntime().resetSimulation(safeThis->processor_);
            safeThis->repaint();
        } else if (res == 26) {
            const auto mode = (hitTypeId == "scene.script")
                ? SceneShaderIdeDialog::IdeMode::QuickJsScript
                : SceneShaderIdeDialog::IdeMode::GlslMultipass;
            SceneShaderIdeDialog::launch(safeThis->processor_, hitNodeId, mode, safeThis, [safeThis]() {
                if (safeThis) safeThis->repaint();
            });
        } else if (res == 27) {
            MaterialBrowserDialog::launch(safeThis->processor_, hitNodeId, safeThis, [safeThis]() {
                if (safeThis) safeThis->repaint();
            });
        } else if (res == 28 || res == 29) {
            const int initTab = (hitTypeId == "scene2d.sprite" || res == 29) ? 2 : (hitTypeId == "scene2d.world" ? 1 : 0);
            WorldLevelEditorDialog::launch(safeThis->processor_, hitNodeId, initTab, safeThis, [safeThis]() {
                if (safeThis) safeThis->repaint();
            });
        } else if (res == 30 && safeThis->onAddNodeToFrontPanel) {
            safeThis->onAddNodeToFrontPanel(hitNodeId);
        } else if (res == 31 && safeThis->onShowNodeInInspector) {
            safeThis->onShowNodeInInspector(hitNodeId);
        } else if (res == 49 && safeThis->onOpenVst3Editor) {
            safeThis->onOpenVst3Editor(hitNodeId);
        } else if (res == 50 && safeThis->onReloadVst3Worker) {
            safeThis->onReloadVst3Worker(hitNodeId);
        } else if (res == 51 && !hitTypeId.empty()) {
            safeThis->promptBatchSwapNodesOfType(hitTypeId);
        } else if (res == 32) {
            std::string curLabel;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                if (const auto* n = safeThis->activeDocument().findNode(hitNodeId))
                    curLabel = n->label;
            }
            auto* aw = new juce::AlertWindow("Rename Node", "Enter new node label:", juce::MessageBoxIconType::NoIcon, safeThis);
            aw->addTextEditor("label", curLabel, "Label:");
            aw->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
            aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
            aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, hitNodeId](int btn) {
                std::unique_ptr<juce::AlertWindow> holder(aw);
                if (!safeThis || btn != 1) return;
                const auto next = aw->getTextEditorContents("label").trim().toStdString();
                if (next.empty()) return;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    auto& doc = safeThis->activeDocument();
                    if (auto* n = doc.findNode(hitNodeId)) {
                        doc.commitHistoryCheckpoint("Rename Node");
                        n->label = next;
                    }
                }
                safeThis->repaint();
                if (safeThis->onGraphChanged) safeThis->onGraphChanged();
            }), false);
        } else if (res == 33) {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            if (const auto* n = safeThis->activeDocument().findNode(hitNodeId)) {
                auto& clip = sharedNodeAppearClip();
                clip.valid = true;
                clip.accentColor = n->customAccentColor;
                clip.viewMode = n->viewMode;
                clip.customHeight = n->customHeight;
            }
        } else if (res == 34 && sharedNodeAppearClip().valid) {
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->activeDocument();
                doc.commitHistoryCheckpoint("Paste Node Appearance");
                const auto& clip = sharedNodeAppearClip();
                auto targets = safeThis->selectedNodeIds_;
                if (targets.empty()) targets.insert(hitNodeId);
                for (uint64_t nid : targets) {
                    if (auto* n = doc.findNode(nid)) {
                        n->customAccentColor = clip.accentColor;
                        n->viewMode = clip.viewMode;
                        n->customHeight = clip.customHeight;
                    }
                }
            }
            safeThis->repaint();
            if (safeThis->onGraphChanged) safeThis->onGraphChanged();
        } else if (res == 35) {
            safeThis->duplicateSelected();
        } else if (res == 36) {
            safeThis->deleteSelected(false);
        } else if (res == 37 && safeThis->onSaveNodePresetRequested) {
            safeThis->onSaveNodePresetRequested(hitNodeId);
        } else if (res == 38 && safeThis->onSetNodeDefaultPresetRequested) {
            safeThis->onSetNodeDefaultPresetRequested(hitNodeId);
        } else if (res == 39) {
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                safeThis->activeDocument().resetNodeParams(hitNodeId, true, true);
            }
            safeThis->processor_.recompileGraph();
            safeThis->repaint();
            if (safeThis->onGraphChanged) safeThis->onGraphChanged();
        } else if (res == 48) {
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                safeThis->activeDocument().randomizeNodeParams(hitNodeId, 0, true);
            }
            safeThis->processor_.recompileGraph();
            safeThis->repaint();
            if (safeThis->onGraphChanged) safeThis->onGraphChanged();
        } else if (res >= 40 && res <= 47) {
            static constexpr uint32_t kColors[8] = {
                0u, 0xff22d3eeu, 0xffa78bfau, 0xff34d399u, 0xfff59e0bu, 0xfff472b6u, 0xff38bdf8u, 0xffef4444u
            };
            const uint32_t col = kColors[res - 40];
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->activeDocument();
                doc.commitHistoryCheckpoint("Set Node Colour");
                auto targets = safeThis->selectedNodeIds_;
                if (targets.empty()) targets.insert(hitNodeId);
                for (uint64_t nid : targets) {
                    if (auto* n = doc.findNode(nid))
                        n->customAccentColor = col;
                }
            }
            safeThis->repaint();
            if (safeThis->onGraphChanged) safeThis->onGraphChanged();
        }
    });
}

void NodeCanvasComponent::mouseExit(const juce::MouseEvent&)
{
    hoveredPort_.reset();
    hoveredCableId_ = 0;
    hoveredNodeId_ = 0;
    processor_.clearProbeTarget();
    repaint();
}

void NodeCanvasComponent::mouseMove(const juce::MouseEvent& e)
{
    const auto worldPos = screenToWorld(e.position);
    std::optional<PortHit> hit;
    uint64_t cid = 0;
    uint64_t cSrcNode = 0;
    uint32_t cSrcPort = 0;
    uint64_t hitNid = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        hit = hitTestPort(worldPos);
        if (!hit) {
            const auto& doc = activeDocument();
            for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
                if (computeVisualNodeLayout(*it, &doc).bounds.contains(worldPos)) {
                    hitNid = it->id;
                    break;
                }
            }
        }
        if (!hit && hitNid == 0) {
            cid = hitTestCable(worldPos);
            if (cid != 0) {
                for (const auto& c : activeDocument().cables()) {
                    if (c.id == cid) { cSrcNode = c.srcNodeId; cSrcPort = c.srcPort; break; }
                }
            }
        }
    }
    const bool hoverNodeChanged = (hitNid != hoveredNodeId_);
    hoveredNodeId_ = hitNid;

    if (hit) {
        processor_.setProbeTarget(hit->nodeId, hit->localIndex, hit->isOutput);
        probeAnchorWorld_ = hit->worldCenter;
    } else if (cid != 0 && cSrcNode != 0) {
        processor_.setProbeTarget(cSrcNode, cSrcPort, true);
        probeAnchorWorld_ = worldPos;
    } else {
        processor_.clearProbeTarget();
    }

    const bool portChanged = (hit.has_value() != hoveredPort_.has_value())
        || (hit && hoveredPort_ && (hit->nodeId != hoveredPort_->nodeId || hit->localIndex != hoveredPort_->localIndex || hit->isOutput != hoveredPort_->isOutput));
    if (portChanged || cid != hoveredCableId_ || hoverNodeChanged) {
        hoveredPort_ = hit;
        hoveredCableId_ = cid;
        repaint();
    }
}

void NodeCanvasComponent::mouseDown(const juce::MouseEvent& e)
{
    const auto worldPos = screenToWorld(e.position);
    dragStartScreen_ = e.position;
    dragStartWorld_ = worldPos;

    const bool panTrigger = e.mods.isMiddleButtonDown()
        || (panWithAltDrag_ && e.mods.isLeftButtonDown() && e.mods.isAltDown() && hitTestCable(worldPos) == 0 && !hitTestCableJoint(worldPos))
        || (e.mods.isLeftButtonDown() && juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey));
    if (panTrigger) {
        dragMode_ = DragMode::PanCanvas;
        panStartOffset_ = panOffset_;
        return;
    }

    bool graphMutated = false;
    bool selectionTouched = false;
    uint64_t pickerNodeId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();

        // 1. Cable Joints & Branch Rings
        if (const auto jointHit = hitTestCableJoint(worldPos)) {
            if (e.mods.isRightButtonDown()) {
                doc.removeCableJoint(jointHit->cableId, jointHit->jointId, true);
                graphMutated = true;
            } else if (jointHit->isBranchRing && !e.mods.isAltDown()) {
                for (const auto& c : doc.cables()) {
                    if (c.id == jointHit->cableId) {
                        dragMode_ = DragMode::DrawCable;
                        cableStartPort_ = PortHit{c.srcNodeId, c.srcPort, true, c.signalType, jointHit->pos};
                        cableCurrentWorld_ = worldPos;
                        ctrlMultiWire_ = e.mods.isCtrlDown();
                        break;
                    }
                }
                if (dragMode_ == DragMode::DrawCable) { repaint(); return; }
            } else {
                dragMode_ = DragMode::MoveCableJoint;
                activeJointCableId_ = jointHit->cableId;
                activeJointId_ = jointHit->jointId;
                doc.commitHistoryCheckpoint("Move Cable Joint");
                repaint();
                return;
            }
        }

        // 2. Cable Ties (move or delete)
        if (!graphMutated && dragMode_ == DragMode::None) {
            if (const auto tieHit = hitTestCableTie(worldPos)) {
                if (e.mods.isRightButtonDown()) {
                    doc.removeCableTie(tieHit->tieId, true);
                    graphMutated = true;
                } else if (e.mods.isLeftButtonDown()) {
                    dragMode_ = DragMode::MoveCableTie;
                    activeTieId_ = tieHit->tieId;
                    doc.commitHistoryCheckpoint("Move Cable Tie");
                    repaint();
                    return;
                }
            }
        }

        // 3. Alt+Left-Click/Drag on cable: Shift+Alt = Branch Ring or branch directly from cable source; plain Alt = Joint
        if (!graphMutated && e.mods.isLeftButtonDown() && e.mods.isAltDown()) {
            if (const uint64_t cid = hitTestCable(worldPos); cid != 0) {
                if (e.mods.isShiftDown()) {
                    doc.addCableJoint(cid, worldPos.x, worldPos.y, true, true);
                    for (const auto& c : doc.cables()) {
                        if (c.id == cid) {
                            dragMode_ = DragMode::DrawCable;
                            cableStartPort_ = PortHit{c.srcNodeId, c.srcPort, true, c.signalType, worldPos};
                            cableCurrentWorld_ = worldPos;
                            break;
                        }
                    }
                } else {
                    doc.addCableJoint(cid, worldPos.x, worldPos.y, false, true);
                }
                repaint();
                return;
            }
        }

        if (e.mods.isLeftButtonDown()) {
            if (const auto port = hitTestPort(worldPos)) {
                dragMode_ = DragMode::DrawCable;
                cableStartPort_ = *port;
                cableCurrentWorld_ = worldPos;
                ctrlMultiWire_ = e.mods.isCtrlDown();
                return;
            }
        }

        const auto& nodes = doc.nodes();
        for (auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
            const auto layout = computeVisualNodeLayout(*it, &doc);
            if (!layout.bounds.contains(worldPos)) continue;

            if (e.mods.isLeftButtonDown() && layout.closeButton.contains(worldPos)) {
                selectedNodeIds_.erase(it->id);
                doc.removeNode(it->id, true);
                graphMutated = true;
                selectionTouched = true;
                break;
            }

            if (e.mods.isLeftButtonDown() && it->hiddenUnconnected && layout.hiddenDotsBadge.contains(worldPos)) {
                doc.setNodeHiddenUnconnected(it->id, false, true);
                repaint();
                return;
            }

            // Bottom-edge drag height resize -> wraps pins into columns cleanly
            if (e.mods.isLeftButtonDown() && it->viewMode != model::NodeViewMode::Compact
                && worldPos.y >= layout.bounds.getBottom() - 7.0f) {
                dragMode_ = DragMode::ResizeNodeHeight;
                activeNodeId_ = it->id;
                resizeNodeStartH_ = layout.bounds.getHeight();
                doc.commitHistoryCheckpoint("Resize Node Height");
                break;
            }

            if (e.mods.isLeftButtonDown()) {
                if (layout.inlineEditorBounds.contains(worldPos)) {
                    if (nodeHasAssetPicker(it->typeId)
                        && worldPos.y >= layout.inlineEditorBounds.getBottom() - 20.0f)
                    {
                        pickerNodeId = it->id;
                        break;
                    }
                    if (it->typeId == "host.vst3") {
                        const auto innerV = layout.inlineEditorBounds.reduced(5.0f, 5.0f);
                        const auto btnStrip = innerV.withTop(innerV.getBottom() - 22.0f);
                        if (btnStrip.contains(worldPos)) {
                            const uint64_t vstNodeId = it->id;
                            const bool clickLeft = (worldPos.x < btnStrip.getCentreX());
                            selectedNodeIds_.clear();
                            selectedNodeIds_.insert(vstNodeId);
                            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<NodeCanvasComponent>(this), vstNodeId, clickLeft]() {
                                if (!safe) return;
                                safe->notifySelectionChanged();
                                if (clickLeft && safe->onSelectVst3Plugin)
                                    safe->onSelectVst3Plugin(vstNodeId);
                                else if (!clickLeft && safe->onOpenVst3Editor)
                                    safe->onOpenVst3Editor(vstNodeId);
                            });
                            return;
                        }
                    }
                    if (it->typeId == "datit.vm") {
                        const bool isExp = it->state.is_object() && it->state.value("datitLiveExpanded", false);
                        if (!isExp) {
                            doc.commitHistoryCheckpoint("Expand Live Datit Split Node");
                            if (auto* mutableNode = doc.findNode(it->id)) {
                                if (!mutableNode->state.is_object())
                                    mutableNode->state = nlohmann::json::object();
                                mutableNode->state["datitLiveExpanded"] = true;
                            }
                            selectedNodeIds_.clear();
                            selectedNodeIds_.insert(it->id);
                            juce::MessageManager::callAsync([safe = juce::Component::SafePointer<NodeCanvasComponent>(this)]() {
                                if (safe) { safe->notifySelectionChanged(); safe->syncInlineNodeComponents(); safe->repaint(); }
                            });
                            return;
                        }
                    }
                    if (it->typeId == "ui.widget_text") {
                        const uint64_t textNid = it->id;
                        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<NodeCanvasComponent>(this), textNid]() {
                            if (safe) safe->openTextEditorForNode(textNid);
                        });
                        break;
                    }
                    doc.commitHistoryCheckpoint();
                    if (InlineNodePainter::handleInlineDrag(processor_, doc, *it, layout.inlineEditorBounds, worldPos, true, inlineHandleIndex_)) {
                        dragMode_ = DragMode::AdjustInline;
                        activeNodeId_ = it->id;
                        activeInlineRect_ = layout.inlineEditorBounds;
                        if (!selectedNodeIds_.contains(it->id)) {
                            selectedNodeIds_.clear();
                            selectedNodeIds_.insert(it->id);
                            selectionTouched = true;
                        }
                        break;
                    }
                }
                for (const auto& ps : layout.params) {
                    if (ps.barBounds.contains(worldPos)) {
                        dragMode_ = DragMode::AdjustParam;
                        activeNodeId_ = it->id;
                        activeParamIndex_ = ps.paramIndex;
                        activeParamName_ = ps.desc.id;
                        paramMin_ = ps.desc.minValue;
                        paramMax_ = ps.desc.maxValue;
                        paramStep_ = ps.desc.step;
                        const auto pIt = it->params.find(ps.desc.id);
                        paramStartValue_ = (pIt != it->params.end()) ? pIt->second : ps.desc.defaultValue;
                        doc.commitHistoryCheckpoint();
                        if (!selectedNodeIds_.contains(it->id)) {
                            selectedNodeIds_.clear();
                            selectedNodeIds_.insert(it->id);
                            selectionTouched = true;
                        }
                        break;
                    }
                }
                if (dragMode_ == DragMode::AdjustParam) break;

                if (e.mods.isCtrlDown() && worldPos.y <= layout.bounds.getY() + kNodeHeaderHeight) {
                    // Ctrl+Drag Node Header duplicates selection and immediately drags the clone (5.10)
                    std::vector<uint64_t> srcIds;
                    if (selectedNodeIds_.contains(it->id))
                        srcIds.assign(selectedNodeIds_.begin(), selectedNodeIds_.end());
                    else
                        srcIds.push_back(it->id);
                    const auto clip = doc.exportSelectionJson(srcIds);
                    const auto clones = doc.importSelectionJson(clip, processor_.registry(), 16.0f, 16.0f, true);
                    if (!clones.empty()) {
                        selectedNodeIds_.clear();
                        for (uint64_t cid : clones) selectedNodeIds_.insert(cid);
                        selectionTouched = true;
                        graphMutated = true;
                    }
                } else if (e.mods.isShiftDown()) {
                    if (selectedNodeIds_.contains(it->id)) selectedNodeIds_.erase(it->id);
                    else selectedNodeIds_.insert(it->id);
                    selectionTouched = true;
                } else if (!selectedNodeIds_.contains(it->id)) {
                    selectedNodeIds_.clear();
                    selectedNodeIds_.insert(it->id);
                    selectionTouched = true;
                }

                moveStartPositions_.clear();
                for (const uint64_t sid : selectedNodeIds_) {
                    if (const auto* sn = doc.findNode(sid)) moveStartPositions_[sid] = {sn->x, sn->y};
                }
                dragMode_ = DragMode::MoveNodes;
                nodesMoved_ = graphMutated;
                break;
            }
        }

        // Check backdrop GroupFrames if no node hit (8-handle resize + right-click menu)
        if (!graphMutated && dragMode_ == DragMode::None && (e.mods.isLeftButtonDown() || e.mods.isRightButtonDown())) {
            const auto& frames = doc.frames();
            for (auto fit = frames.rbegin(); fit != frames.rend(); ++fit) {
                const juce::Rectangle<float> fr(fit->x, fit->y, fit->w, fit->h);
                if (e.mods.isRightButtonDown() && fr.withHeight(28.0f).contains(worldPos)) {
                    activeFrameId_ = fit->id;
                    showFrameContextMenu(fit->id, e.getScreenPosition());
                    return;
                }
                if (!e.mods.isLeftButtonDown()) continue;
                const juce::Rectangle<float> closeBtn(fr.getRight() - 22.0f, fr.getY() + 4.0f, 16.0f, 18.0f);
                if (closeBtn.contains(worldPos)) {
                    doc.removeGroupFrame(fit->id, true);
                    graphMutated = true;
                    break;
                }
                const int handle = hitTestFrameResizeHandle(fr, worldPos);
                if (handle >= 0) {
                    activeFrameId_ = fit->id;
                    frameResizeHandle_ = handle;
                    frameStartRect_ = fr;
                    dragMode_ = DragMode::ResizeFrame;
                    doc.commitHistoryCheckpoint("Resize Frame");
                    break;
                }
                if (fr.withHeight(28.0f).contains(worldPos)) {
                    activeFrameId_ = fit->id;
                    frameStartRect_ = fr;
                    frameContainedNodeStarts_.clear();
                    for (const auto& n : doc.nodes()) {
                        if (fr.contains(n.x + 20.0f, n.y + 20.0f))
                            frameContainedNodeStarts_[n.id] = {n.x, n.y};
                    }
                    dragMode_ = DragMode::MoveFrame;
                    doc.commitHistoryCheckpoint("Move Frame");
                    break;
                }
            }
        }

        if (!graphMutated && dragMode_ == DragMode::None && e.mods.isRightButtonDown()) {
            if (e.mods.isShiftDown()) {
                dragMode_ = DragMode::CutCableTie;
                tieDrawStartWorld_ = worldPos;
                tieDrawEndWorld_ = worldPos;
                return;
            }
            if (const uint64_t cableId = hitTestCable(worldPos); cableId != 0) {
                showCableContextMenu(cableId, e.getScreenPosition());
                return;
            }
            bool hitAnyNode = false;
            for (const auto& n : doc.nodes()) {
                if (computeNodeLayout(n, &doc).bounds.contains(worldPos)) { hitAnyNode = true; break; }
            }
            if (!hitAnyNode && onRequestPalette) {
                // MNodes Keyboard Shortcuts parity: Right-click empty canvas opens Quick Palette directly!
                onRequestPalette(worldPos, e.getScreenPosition());
                return;
            }
            showContextMenuAt(worldPos, e.getScreenPosition());
            return;
        }
    }

    if (selectionTouched) notifySelectionChanged();
    if (pickerNodeId != 0) {
        openAssetPickerForNode(pickerNodeId);
        return;
    }
    if (dragMode_ != DragMode::None) { repaint(); return; }
    if (graphMutated) {
        processor_.recompileGraph();
        if (onGraphChanged) onGraphChanged();
        repaint();
        return;
    }

    if (e.mods.isLeftButtonDown()) {
        if (!e.mods.isShiftDown() && !selectedNodeIds_.empty()) {
            selectedNodeIds_.clear();
            selectionTouched = true;
        }
        activeFrameId_ = 0;
        dragMode_ = DragMode::MarqueeSelect;
        marqueeWorld_ = juce::Rectangle<float>(worldPos, worldPos);
        if (selectionTouched) notifySelectionChanged();
        repaint();
    }
}

void NodeCanvasComponent::mouseDoubleClick(const juce::MouseEvent& e)
{
    const auto worldPos = screenToWorld(e.position);
    uint64_t enterNodeId = 0;
    uint64_t openVst3GuiNodeId = 0;
    uint64_t toggleInspNodeId = 0;
    uint64_t renameFrameId = 0;
    uint64_t deleteCableId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
            const auto b = computeVisualNodeLayout(*it, &doc).bounds;
            if (b.contains(worldPos)) {
                if (it->subgraph) enterNodeId = it->id;
                else if (it->typeId == "host.vst3") openVst3GuiNodeId = it->id;
                else if (worldPos.y <= b.getY() + kNodeHeaderHeight) toggleInspNodeId = it->id;
                break;
            }
        }
        if (enterNodeId == 0 && toggleInspNodeId == 0) {
            for (auto fit = doc.frames().rbegin(); fit != doc.frames().rend(); ++fit) {
                if (juce::Rectangle<float>(fit->x, fit->y, fit->w, 28.0f).contains(worldPos)) {
                    renameFrameId = fit->id;
                    break;
                }
            }
        }
        if (enterNodeId == 0 && toggleInspNodeId == 0 && renameFrameId == 0)
            deleteCableId = hitTestCable(worldPos);
        if (deleteCableId != 0)
            doc.removeCable(deleteCableId, true);
    }
    if (enterNodeId != 0) {
        subgraphStack_.push_back(enterNodeId);
        selectedNodeIds_.clear();
        resetView();
        if (onSubgraphChanged) onSubgraphChanged();
        notifySelectionChanged();
    } else if (openVst3GuiNodeId != 0) {
        selectedNodeIds_.clear();
        selectedNodeIds_.insert(openVst3GuiNodeId);
        notifySelectionChanged();
        if (onOpenVst3Editor) onOpenVst3Editor(openVst3GuiNodeId);
    } else if (toggleInspNodeId != 0) {
        selectedNodeIds_.clear();
        selectedNodeIds_.insert(toggleInspNodeId);
        notifySelectionChanged();
        if (onToggleInspectorRequested) onToggleInspectorRequested();
    } else if (renameFrameId != 0) {
        openRenameFrameDialog(renameFrameId);
    } else if (deleteCableId != 0) {
        processor_.recompileGraph();
        if (onGraphChanged) onGraphChanged();
        repaint();
    }
}

void NodeCanvasComponent::mouseDrag(const juce::MouseEvent& e)
{
    const auto deltaScreen = e.position - dragStartScreen_;
    const auto worldPos = screenToWorld(e.position);

    switch (dragMode_) {
    case DragMode::PanCanvas:
        panOffset_ = panStartOffset_ + deltaScreen;
        targetPanOffset_ = panOffset_;
        cameraAnimating_ = false;
        syncInlineNodeComponents();
        repaint();
        break;
    case DragMode::MarqueeSelect: {
        marqueeWorld_ = juce::Rectangle<float>::leftTopRightBottom(
            std::min(dragStartWorld_.x, worldPos.x), std::min(dragStartWorld_.y, worldPos.y),
            std::max(dragStartWorld_.x, worldPos.x), std::max(dragStartWorld_.y, worldPos.y));
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            selectedNodeIds_.clear();
            for (const auto& node : activeDocument().nodes()) {
                if (computeNodeLayout(node).bounds.intersects(marqueeWorld_))
                    selectedNodeIds_.insert(node.id);
            }
        }
        notifySelectionChanged();
        repaint();
        break;
    }
    case DragMode::MoveNodes: {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = activeDocument();
            if (!nodesMoved_) { doc.commitHistoryCheckpoint("Move Nodes"); nodesMoved_ = true; }
            const float dx = deltaScreen.x / zoom_;
            const float dy = deltaScreen.y / zoom_;
            straightSnapActive_ = false;
            for (const auto& [sid, startPos] : moveStartPositions_) {
                float nx = startPos.x + dx;
                float ny = startPos.y + dy;
                if (snapEnabled_) {
                    nx = std::round(nx / gridStep_) * gridStep_;
                    ny = std::round(ny / gridStep_) * gridStep_;
                }
                if (snapNodesToCables_ && moveStartPositions_.size() == 1 && !(e.mods.isCtrlDown() && e.mods.isShiftDown())) {
                    const auto* dragged = doc.findNode(sid);
                    if (dragged) {
                        const auto dLayout = computeNodeLayout(*dragged, &doc);
                        for (const auto& c : doc.cables()) {
                            if (c.srcNodeId != sid && c.dstNodeId != sid) continue;
                            const uint64_t peerId = (c.srcNodeId == sid) ? c.dstNodeId : c.srcNodeId;
                            const uint32_t peerPort = (c.srcNodeId == sid) ? c.dstPort : c.srcPort;
                            const uint32_t selfPort = (c.srcNodeId == sid) ? c.srcPort : c.dstPort;
                            const bool peerIsOut = (c.dstNodeId == sid);
                            const bool selfIsOut = (c.srcNodeId == sid);
                            const auto* peer = doc.findNode(peerId);
                            if (!peer) continue;
                            const auto pLayout = computeNodeLayout(*peer, &doc);
                            float peerPinY = 0.0f, selfPinOffsetY = 0.0f;
                            bool foundP = false, foundS = false;
                            for (const auto& p : pLayout.ports)
                                if (p.isOutput == peerIsOut && p.localIndex == peerPort) { peerPinY = p.center.y; foundP = true; break; }
                            for (const auto& p : dLayout.ports)
                                if (p.isOutput == selfIsOut && p.localIndex == selfPort) { selfPinOffsetY = p.center.y - dragged->y; foundS = true; break; }
                            if (foundP && foundS) {
                                const float desiredY = peerPinY - selfPinOffsetY;
                                if (std::abs(ny - desiredY) <= 10.0f) {
                                    ny = desiredY;
                                    straightSnapActive_ = true;
                                    straightSnapY_ = peerPinY;
                                    break;
                                }
                            }
                        }
                    }
                }
                doc.moveNode(sid, nx, ny, false);
            }
        }
        syncInlineNodeComponents();
        repaint();
        break;
    }
    case DragMode::ResizeNodeHeight: {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const float nextH = std::max(54.0f, resizeNodeStartH_ + deltaScreen.y / zoom_);
            activeDocument().setNodeCustomHeight(activeNodeId_, nextH, false);
        }
        syncInlineNodeComponents();
        repaint();
        break;
    }
    case DragMode::MoveCableJoint: {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        activeDocument().moveCableJoint(activeJointCableId_, activeJointId_, worldPos.x, worldPos.y);
        repaint();
        break;
    }
    case DragMode::MoveCableTie: {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        for (const auto& tie : activeDocument().cableTies()) {
            if (tie.id == activeTieId_) {
                const_cast<model::CableTieModel&>(tie).x = worldPos.x;
                const_cast<model::CableTieModel&>(tie).y = worldPos.y;
                break;
            }
        }
        repaint();
        break;
    }
    case DragMode::CutCableTie:
        tieDrawEndWorld_ = worldPos;
        repaint();
        break;
    case DragMode::MoveFrame: {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = activeDocument();
            const float dx = deltaScreen.x / zoom_;
            const float dy = deltaScreen.y / zoom_;
            if (auto* f = doc.findGroupFrame(activeFrameId_)) {
                f->x = frameStartRect_.getX() + dx;
                f->y = frameStartRect_.getY() + dy;
            }
            for (const auto& [nid, startPos] : frameContainedNodeStarts_)
                doc.moveNode(nid, startPos.x + dx, startPos.y + dy, false);
        }
        syncInlineNodeComponents();
        repaint();
        break;
    }
    case DragMode::ResizeFrame: {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* f = activeDocument().findGroupFrame(activeFrameId_)) {
            const float dx = deltaScreen.x / zoom_;
            const float dy = deltaScreen.y / zoom_;
            float l = frameStartRect_.getX(), t = frameStartRect_.getY();
            float r = frameStartRect_.getRight(), b = frameStartRect_.getBottom();
            // 0=NW, 1=N, 2=NE, 3=E, 4=SE, 5=S, 6=SW, 7=W
            if (frameResizeHandle_ == 0 || frameResizeHandle_ == 6 || frameResizeHandle_ == 7) l = std::min(r - 180.0f, l + dx);
            if (frameResizeHandle_ == 2 || frameResizeHandle_ == 3 || frameResizeHandle_ == 4) r = std::max(l + 180.0f, r + dx);
            if (frameResizeHandle_ == 0 || frameResizeHandle_ == 1 || frameResizeHandle_ == 2) t = std::min(b - 110.0f, t + dy);
            if (frameResizeHandle_ == 4 || frameResizeHandle_ == 5 || frameResizeHandle_ == 6) b = std::max(t + 110.0f, b + dy);
            f->x = l; f->y = t; f->w = r - l; f->h = b - t;
        }
        repaint();
        break;
    }
    case DragMode::DrawCable:
        cableCurrentWorld_ = worldPos;
        ctrlMultiWire_ = e.mods.isCtrlDown();
        hoveredPort_ = hitTestPort(worldPos);
        repaint();
        break;
    case DragMode::AdjustParam: {
        const float range = paramMax_ - paramMin_;
        float nextVal = std::clamp(paramStartValue_ + (deltaScreen.x / 140.0f) * range, paramMin_, paramMax_);
        if (paramStep_ > 0.0f) {
            nextVal = paramMin_ + std::round((nextVal - paramMin_) / paramStep_) * paramStep_;
            nextVal = std::clamp(nextVal, paramMin_, paramMax_);
        }
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            activeDocument().setNodeParam(activeNodeId_, activeParamName_, nextVal, false);
        }
        notifySelectionChanged();
        repaint();
        break;
    }
    case DragMode::AdjustInline: {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = activeDocument();
            if (const auto* nm = doc.findNode(activeNodeId_))
                InlineNodePainter::handleInlineDrag(processor_, doc, *nm, activeInlineRect_, worldPos, false, inlineHandleIndex_);
        }
        notifySelectionChanged();
        repaint();
        break;
    }
    case DragMode::None:
        break;
    }
}

void NodeCanvasComponent::mouseUp(const juce::MouseEvent& e)
{
    straightSnapActive_ = false;
    if (dragMode_ == DragMode::MoveNodes && e.mods.isShiftDown() && selectedNodeIds_.size() == 1) {
        // Shift+Drag existing node onto a cable or stereo pair -> Auto-Splice! (5.18)
        const uint64_t draggedId = *selectedNodeIds_.begin();
        bool spliced = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = activeDocument();
            if (const uint64_t cid = hitTestCable(screenToWorld(e.position)); cid != 0)
                spliced = doc.spliceNodeOnCable(cid, draggedId, true);
        }
        if (spliced) {
            processor_.recompileGraph();
            if (onGraphChanged) onGraphChanged();
        }
    }

    bool keepAltWire = false;
    if (dragMode_ == DragMode::DrawCable) {
        const auto worldPos = screenToWorld(e.position);
        bool created = false;
        bool droppedEmpty = false;
        PortHit emptyStart{};
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = activeDocument();
            if (const auto endPort = hitTestPort(worldPos)) {
                if (endPort->nodeId != cableStartPort_.nodeId && endPort->isOutput != cableStartPort_.isOutput) {
                    const auto& src = cableStartPort_.isOutput ? cableStartPort_ : *endPort;
                    const auto& dst = cableStartPort_.isOutput ? *endPort : cableStartPort_;
                    // Input CV pins accept Data cables directly as hybrid pins; other convertible mismatches insert converters
                    const bool dstIsHybridModPin = (src.type == core::SignalType::Data && dst.type == core::SignalType::CV);
                    const auto convType = converterTypeForSignals(src.type, dst.type);
                    if (src.type == dst.type || dstIsHybridModPin || (convType.empty() && core::areSignalTypesCompatible(src.type, dst.type))) {
                        created = doc.addCable(src.type, src.nodeId, src.localIndex, dst.nodeId, dst.localIndex, true) != 0;
                    } else if (!convType.empty()) {
                        // Auto-insert converter node cleanly between mismatched signal types (MNodes 5.18 parity)
                        const float mx = (src.worldCenter.x + dst.worldCenter.x) * 0.5f - kNodeWidth * 0.5f;
                        const float my = (src.worldCenter.y + dst.worldCenter.y) * 0.5f - 32.0f;
                        doc.commitHistoryCheckpoint("Insert Converter (" + convType + ")");
                        const uint64_t convId = doc.addNode(processor_.registry(), convType, mx, my, false);
                        if (convId != 0) {
                            doc.addCable(src.type, src.nodeId, src.localIndex, convId, 0, false);
                            doc.addCable(dst.type, convId, 0, dst.nodeId, dst.localIndex, false);
                            created = true;
                        }
                    }
                    // Ctrl+Drag Stereo / Multi-pin sequential wiring across up to 16 adjacent matching ports!
                    if (created && src.type == dst.type && (ctrlMultiWire_ || e.mods.isCtrlDown())) {
                        const auto* sn = doc.findNode(src.nodeId);
                        const auto* dn = doc.findNode(dst.nodeId);
                        if (sn && dn && sn->processor && dn->processor) {
                            const auto sPorts = sn->processor->getPorts();
                            const auto dPorts = dn->processor->getPorts();
                            std::vector<core::SignalType> sOutTypes, dInTypes;
                            for (const auto& sp : sPorts) if (sp.isOutput) sOutTypes.push_back(sp.type);
                            for (const auto& dp : dPorts) if (!dp.isOutput) dInTypes.push_back(dp.type);
                            for (uint32_t offset = 1; offset < 16; ++offset) {
                                const size_t si = src.localIndex + offset;
                                const size_t di = dst.localIndex + offset;
                                if (si >= sOutTypes.size() || di >= dInTypes.size())
                                    break;
                                if (sOutTypes[si] != dInTypes[di])
                                    break;
                                doc.addCable(sOutTypes[si], src.nodeId, static_cast<uint32_t>(si),
                                             dst.nodeId, static_cast<uint32_t>(di), false);
                            }
                        }
                    }
                    // Alt-hold keep-source multi-drop! (MNodes Keyboard Shortcuts parity)
                    if (created && e.mods.isAltDown())
                        keepAltWire = true;
                }
            } else if (onCableDroppedEmpty && (worldPos - cableStartPort_.worldCenter).getDistanceFromOrigin() > 14.0f) {
                droppedEmpty = true;
                emptyStart = cableStartPort_;
            }
        }
        if (droppedEmpty && onCableDroppedEmpty) {
            dragMode_ = DragMode::None;
            repaint();
            onCableDroppedEmpty(emptyStart.nodeId, emptyStart.localIndex, emptyStart.isOutput, emptyStart.type, worldPos, e.getScreenPosition());
            return;
        }
        if (created) {
            processor_.recompileGraph();
            if (onGraphChanged) onGraphChanged();
        }
    } else if (dragMode_ == DragMode::CutCableTie) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        const juce::Line<float> cutLine(tieDrawStartWorld_, tieDrawEndWorld_);
        std::vector<uint64_t> crossed;
        for (const auto& cable : doc.cables()) {
            const auto pts = cablePolylinePoints(doc, cable);
            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                juce::Point<float> inter;
                if (cutLine.intersects(juce::Line<float>(pts[i], pts[i + 1]), inter)) {
                    crossed.push_back(cable.id);
                    break;
                }
            }
        }
        if (crossed.size() >= 2) {
            const bool vertical = std::abs(tieDrawEndWorld_.y - tieDrawStartWorld_.y) >= std::abs(tieDrawEndWorld_.x - tieDrawStartWorld_.x);
            doc.addCableTie(crossed, vertical, cutLine.getPointAlongLineProportionally(0.5f).x, cutLine.getPointAlongLineProportionally(0.5f).y, true);
        }
    }

    ctrlMultiWire_ = false;
    if (!keepAltWire)
        dragMode_ = DragMode::None;
    repaint();
}

void NodeCanvasComponent::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const bool doZoom = mouseWheelZooms_ ? !e.mods.isCommandDown() : e.mods.isCommandDown();
    if (doZoom) {
        const auto worldBefore = (e.position - targetPanOffset_) / targetZoom_;
        const float factor = (wheel.deltaY > 0.0f) ? 1.12f : 0.89f;
        targetZoom_ = std::clamp(targetZoom_ * factor, 0.35f, 2.20f);
        targetPanOffset_ = e.position - worldBefore * targetZoom_;
        cameraAnimating_ = true;
    } else if (e.mods.isShiftDown()) {
        targetPanOffset_.x += (wheel.deltaY + wheel.deltaX) * 80.0f;
        cameraAnimating_ = true;
    } else {
        targetPanOffset_.x += wheel.deltaX * 80.0f;
        targetPanOffset_.y += wheel.deltaY * 80.0f;
        cameraAnimating_ = true;
    }
    repaint();
}

} // namespace plugit::editor
