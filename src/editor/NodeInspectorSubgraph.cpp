#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {
namespace {

struct PortEntryInfo {
    uint64_t ioNodeId = 0;
    bool isOutput = false;
    std::string label;
    std::string sigLabel;
    int order = 0;
};

[[nodiscard]] bool classifyBoundaryNode(const model::NodeModel& sn, PortEntryInfo& out)
{
    const auto& tid = sn.typeId;
    if (tid == "sub.in_audio")       { out.isOutput = false; out.sigLabel = "AUD"; }
    else if (tid == "sub.in_cv")     { out.isOutput = false; out.sigLabel = "CV"; }
    else if (tid == "sub.in_midi")   { out.isOutput = false; out.sigLabel = "MIDI"; }
    else if (tid == "sub.in_data")   { out.isOutput = false; out.sigLabel = "DATA"; }
    else if (tid == "sub.out_audio") { out.isOutput = true;  out.sigLabel = "AUD"; }
    else if (tid == "sub.out_cv")    { out.isOutput = true;  out.sigLabel = "CV"; }
    else if (tid == "sub.out_midi")  { out.isOutput = true;  out.sigLabel = "MIDI"; }
    else if (tid == "sub.out_data")  { out.isOutput = true;  out.sigLabel = "DATA"; }
    else return false;

    out.ioNodeId = sn.id;
    out.label = sn.label;
    if (const auto it = sn.params.find("portIndex"); it != sn.params.end())
        out.order = static_cast<int>(std::round(it->second));
    return true;
}

class SubgraphHeaderRow final : public juce::Component {
public:
    SubgraphHeaderRow(
        std::function<void()> onAddPort,
        std::function<void()> onExport)
    {
        title_.setText("Subgraph Ports", juce::dontSendNotification);
        title_.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        title_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        addAndMakeVisible(title_);

        addBtn_.onClick = std::move(onAddPort);
        addAndMakeVisible(addBtn_);

        exportBtn_.setTooltip("Export this Subgraph as .plugsubgraph");
        exportBtn_.onClick = std::move(onExport);
        addAndMakeVisible(exportBtn_);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        exportBtn_.setBounds(b.removeFromRight(68).reduced(1, 3));
        addBtn_.setBounds(b.removeFromRight(58).reduced(1, 3));
        title_.setBounds(b);
    }

private:
    juce::Label title_;
    juce::TextButton addBtn_{"+ Port"};
    juce::TextButton exportBtn_{"Export..."};
};

class SubgraphPortRow final : public juce::Component {
public:
    SubgraphPortRow(
        const PortEntryInfo& info,
        std::function<void(const std::string&)> onRename,
        std::function<void(int)> onMove,
        std::function<void()> onDelete)
    {
        badge_.setText((info.isOutput ? "OUT " : "IN ") + juce::String(info.sigLabel), juce::dontSendNotification);
        badge_.setFont(9.5f);
        badge_.setColour(juce::Label::textColourId, theme::live(info.isOutput ? ThemeToken::WireAudio : ThemeToken::WireCv));
        addAndMakeVisible(badge_);

        nameEdit_.setText(info.label, juce::dontSendNotification);
        nameEdit_.onReturnKey = [this, cb = std::move(onRename)]() {
            const auto t = nameEdit_.getText().trim().toStdString();
            if (!t.empty() && cb) cb(t);
        };
        nameEdit_.onFocusLost = nameEdit_.onReturnKey;
        addAndMakeVisible(nameEdit_);

        upBtn_.onClick = [onMove]() { if (onMove) onMove(-1); };
        dnBtn_.onClick = [onMove]() { if (onMove) onMove(+1); };
        delBtn_.onClick = std::move(onDelete);
        addAndMakeVisible(upBtn_);
        addAndMakeVisible(dnBtn_);
        addAndMakeVisible(delBtn_);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        delBtn_.setBounds(b.removeFromRight(22).reduced(1, 3));
        dnBtn_.setBounds(b.removeFromRight(22).reduced(1, 3));
        upBtn_.setBounds(b.removeFromRight(22).reduced(1, 3));
        badge_.setBounds(b.removeFromLeft(56));
        nameEdit_.setBounds(b.reduced(2, 2));
    }

private:
    juce::Label badge_;
    juce::TextEditor nameEdit_;
    juce::TextButton upBtn_{"^"};
    juce::TextButton dnBtn_{"v"};
    juce::TextButton delBtn_{"x"};
};

} // namespace

void NodeInspectorComponent::appendSubgraphPortSection(const model::NodeModel& groupNode)
{
    if (groupNode.typeId != "core.macro_group" || !groupNode.subgraph)
        return;

    const uint64_t groupId = groupNode.id;
    juce::Component::SafePointer<NodeInspectorComponent> safeThis(this);

    auto scheduleRefresh = [safeThis]() {
        juce::MessageManager::callAsync([safeThis]() {
            if (!safeThis) return;
            safeThis->rebuildFields();
            if (safeThis->onMutated) safeThis->onMutated();
        });
    };

    auto hdr = std::make_unique<SubgraphHeaderRow>(
        [safeThis, groupId, scheduleRefresh]() {
            if (!safeThis) return;
            juce::PopupMenu m;
            m.addItem(1, "Add Input: Audio");
            m.addItem(2, "Add Input: CV");
            m.addItem(3, "Add Input: MIDI");
            m.addItem(4, "Add Input: Data");
            m.addSeparator();
            m.addItem(5, "Add Output: Audio");
            m.addItem(6, "Add Output: CV");
            m.addItem(7, "Add Output: MIDI");
            m.addItem(8, "Add Output: Data");
            m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, groupId, scheduleRefresh](int r) {
                if (!safeThis || r <= 0) return;
                static constexpr const char* kTypes[8] = {
                    "sub.in_audio", "sub.in_cv", "sub.in_midi", "sub.in_data",
                    "sub.out_audio", "sub.out_cv", "sub.out_midi", "sub.out_data"
                };
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    auto* grp = safeThis->processor_.patchDocument().findNodeRecursive(groupId);
                    if (grp && grp->subgraph) {
                        const uint64_t nid = grp->subgraph->addNode(
                            safeThis->processor_.registry(), kTypes[r - 1],
                            r <= 4 ? 40.0f : 620.0f, 80.0f + static_cast<float>(grp->subgraph->nodes().size() * 60), false);
                        if (auto* sn = grp->subgraph->findNode(nid))
                            grp->subgraph->setNodeParam(nid, "portIndex", 15.0f, false);
                        model::PatchDocument::syncMacroGroupPorts(*grp);
                    }
                }
                safeThis->processor_.recompileGraph();
                scheduleRefresh();
            });
        },
        [safeThis, groupId]() {
            if (!safeThis) return;
            safeThis->subgraphChooser_ = std::make_unique<juce::FileChooser>(
                "Export Subgraph (.plugsubgraph)", juce::File(), "*.plugsubgraph");
            safeThis->subgraphChooser_->launchAsync(
                juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                [safeThis, groupId](const juce::FileChooser& fc) {
                    if (!safeThis) return;
                    auto f = fc.getResult();
                    if (f == juce::File{}) return;
                    if (!f.hasFileExtension(".plugsubgraph"))
                        f = f.withFileExtension(".plugsubgraph");
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    (void)safeThis->processor_.patchDocument().exportSubgraphToFile(
                        groupId, f.getFullPathName().toStdString());
                });
        });

    if (auto* viewed = viewport_.getViewedComponent())
        viewed->addAndMakeVisible(*hdr);
    subgraphRows_.push_back(std::move(hdr));

    std::vector<PortEntryInfo> entries;
    for (const auto& sn : groupNode.subgraph->nodes()) {
        PortEntryInfo info{};
        if (classifyBoundaryNode(sn, info))
            entries.push_back(std::move(info));
    }
    std::sort(entries.begin(), entries.end(), [](const PortEntryInfo& a, const PortEntryInfo& b) {
        if (a.isOutput != b.isOutput) return !a.isOutput;
        if (a.order != b.order) return a.order < b.order;
        return a.ioNodeId < b.ioNodeId;
    });

    for (const auto& pe : entries) {
        const uint64_t ioId = pe.ioNodeId;
        auto row = std::make_unique<SubgraphPortRow>(
            pe,
            [safeThis, groupId, ioId, scheduleRefresh](const std::string& nextName) {
                if (!safeThis) return;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    if (auto* grp = safeThis->processor_.patchDocument().findNodeRecursive(groupId); grp && grp->subgraph) {
                        if (auto* sn = grp->subgraph->findNode(ioId)) sn->label = nextName;
                        model::PatchDocument::syncMacroGroupPorts(*grp);
                    }
                }
                safeThis->processor_.recompileGraph();
                scheduleRefresh();
            },
            [safeThis, groupId, ioId, scheduleRefresh](int delta) {
                if (!safeThis) return;
                bool ok = false;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    ok = safeThis->processor_.patchDocument().reorderSubgraphPort(groupId, ioId, delta, true);
                }
                if (ok) {
                    safeThis->processor_.recompileGraph();
                    scheduleRefresh();
                }
            },
            [safeThis, groupId, ioId, scheduleRefresh]() {
                if (!safeThis) return;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    if (auto* grp = safeThis->processor_.patchDocument().findNodeRecursive(groupId); grp && grp->subgraph) {
                        grp->subgraph->removeNode(ioId, true);
                        model::PatchDocument::syncMacroGroupPorts(*grp);
                    }
                }
                safeThis->processor_.recompileGraph();
                scheduleRefresh();
            });
        if (auto* viewed = viewport_.getViewedComponent())
            viewed->addAndMakeVisible(*row);
        subgraphRows_.push_back(std::move(row));
    }
}

} // namespace plugit::editor
