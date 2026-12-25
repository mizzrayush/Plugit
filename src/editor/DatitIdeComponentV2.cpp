#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/nodes/DatitVmNode.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace plugit::editor {

DatitIdeComponent::ProfilerStripComponent::ProfilerStripComponent(DatitIdeComponent& owner)
    : owner_(owner)
{
}

void DatitIdeComponent::ProfilerStripComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b1017));
    g.setColour(juce::Colour(0xff1e293b));
    g.drawLine(0.5f, 0.0f, 0.5f, static_cast<float>(getHeight()));

    const int lineH = std::max(12, owner_.codeEditor_.getLineHeight());
    const int firstLine = std::max(0, owner_.codeEditor_.getFirstLineOnScreen());
    const int visibleLines = std::max(1, getHeight() / lineH + 1);
    const double peakNs = std::max(10.0, owner_.maxLineNs_);

    for (const auto& [line1, ns] : owner_.lineProfile_) {
        const int idx0 = static_cast<int>(line1) - 1;
        if (idx0 < firstLine || idx0 >= firstLine + visibleLines)
            continue;
        const float y = static_cast<float>((idx0 - firstLine) * lineH);
        const float frac = static_cast<float>(std::clamp(ns / peakNs, 0.05, 1.0));
        const juce::Colour barCol = (frac > 0.7f) ? juce::Colour(0xccf87171)
                                  : (frac > 0.35f) ? juce::Colour(0xccfbbf24)
                                                   : juce::Colour(0xb022d3ee);
        g.setColour(barCol.withAlpha(0.28f));
        g.fillRect(1.0f, y + 1.0f, static_cast<float>(getWidth() - 2) * frac, static_cast<float>(lineH - 2));
        g.setColour(barCol);
        g.fillRect(1.0f, y + 1.0f, 3.0f, static_cast<float>(lineH - 2));
        g.setFont(9.5f);
        g.drawText(juce::String(static_cast<int>(std::round(ns))) + "ns",
                   6, static_cast<int>(y), getWidth() - 8, lineH, juce::Justification::centredRight);
    }
}

void DatitIdeComponent::ProfilerStripComponent::mouseDown(const juce::MouseEvent& e)
{
    const int lineH = std::max(12, owner_.codeEditor_.getLineHeight());
    const int firstLine = std::max(0, owner_.codeEditor_.getFirstLineOnScreen());
    const int clickedLine1 = firstLine + static_cast<int>(e.position.y) / lineH + 1;
    owner_.jumpToSourceLine(clickedLine1);
}

DatitIdeComponent::SplitDividerComponent::SplitDividerComponent(
    bool isVertical,
    std::function<void(int)> onDragDelta,
    std::function<void()> onDoubleClick)
    : isVertical_(isVertical)
    , onDragDelta_(std::move(onDragDelta))
    , onDoubleClick_(std::move(onDoubleClick))
{
    setMouseCursor(isVertical_ ? juce::MouseCursor::LeftRightResizeCursor
                               : juce::MouseCursor::UpDownResizeCursor);
}

void DatitIdeComponent::SplitDividerComponent::paint(juce::Graphics& g)
{
    const bool active = hovered_ || dragging_;
    g.fillAll(juce::Colour(active ? 0xff172436u : 0xff111824u));
    g.setColour(juce::Colour(0xff1e293b));
    if (isVertical_) {
        g.drawVerticalLine(0, 0.0f, static_cast<float>(getHeight()));
        g.drawVerticalLine(getWidth() - 1, 0.0f, static_cast<float>(getHeight()));
        g.setColour(juce::Colour(active ? 0xff38bdf8u : 0xff475569u));
        g.fillRoundedRectangle(static_cast<float>(getWidth()) * 0.5f - 1.5f,
                               static_cast<float>(getHeight()) * 0.5f - 18.0f,
                               3.0f, 36.0f, 1.5f);
    } else {
        g.drawHorizontalLine(0, 0.0f, static_cast<float>(getWidth()));
        g.drawHorizontalLine(getHeight() - 1, 0.0f, static_cast<float>(getWidth()));
        g.setColour(juce::Colour(active ? 0xff38bdf8u : 0xff475569u));
        g.fillRoundedRectangle(static_cast<float>(getWidth()) * 0.5f - 18.0f,
                               static_cast<float>(getHeight()) * 0.5f - 1.5f,
                               36.0f, 3.0f, 1.5f);
    }
}

void DatitIdeComponent::SplitDividerComponent::mouseEnter(const juce::MouseEvent&)
{
    hovered_ = true;
    repaint();
}

void DatitIdeComponent::SplitDividerComponent::mouseExit(const juce::MouseEvent&)
{
    hovered_ = false;
    repaint();
}

void DatitIdeComponent::SplitDividerComponent::mouseDown(const juce::MouseEvent& e)
{
    dragging_ = true;
    lastScreenPos_ = isVertical_ ? e.getScreenX() : e.getScreenY();
    repaint();
}

void DatitIdeComponent::SplitDividerComponent::mouseDrag(const juce::MouseEvent& e)
{
    const int cur = isVertical_ ? e.getScreenX() : e.getScreenY();
    const int delta = cur - lastScreenPos_;
    lastScreenPos_ = cur;
    if (delta != 0 && onDragDelta_)
        onDragDelta_(delta);
}

void DatitIdeComponent::SplitDividerComponent::mouseUp(const juce::MouseEvent&)
{
    dragging_ = false;
    repaint();
}

void DatitIdeComponent::SplitDividerComponent::mouseDoubleClick(const juce::MouseEvent&)
{
    if (onDoubleClick_)
        onDoubleClick_();
}

void DatitIdeComponent::visibilityChanged()
{
    setActiveNodeProfiling(isShowing() && profilerEnabled_);
}

void DatitIdeComponent::toggleLineProfiler()
{
    profilerEnabled_ = !profilerEnabled_;
    setActiveNodeProfiling(isShowing() && profilerEnabled_);
    autocompleteLabel_.setText(profilerEnabled_ ? "Line profiler ON (may add RT clock overhead)" : "Line profiler OFF (zero RT overhead)",
                               juce::dontSendNotification);
    resized();
}

void DatitIdeComponent::setActiveNodeProfiling(bool enabled)
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    if (profiledNodeId_ != 0 && (profiledNodeId_ != selectedNodeId_ || !enabled)) {
        if (auto* prev = processor_.patchDocument().findNodeRecursive(profiledNodeId_)) {
            if (auto* vmNode = dynamic_cast<nodes::DatitVmNode*>(prev->processor.get()))
                vmNode->setProfilingEnabled(false);
        }
        profiledNodeId_ = 0;
    }
    if (enabled && selectedNodeId_ != 0) {
        if (auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
            if (auto* vmNode = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get())) {
                vmNode->setProfilingEnabled(true);
                profiledNodeId_ = selectedNodeId_;
            }
        }
    }
    if (!enabled) {
        lineProfile_.clear();
        profilerStrip_.repaint();
    }
}

void DatitIdeComponent::pollLineProfiler()
{
    if (selectedNodeId_ == 0 || viewMode_ == IdeViewMode::PatchOnly)
        return;

    std::vector<std::pair<uint32_t, double>> latest;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
            if (const auto* vmNode = dynamic_cast<const nodes::DatitVmNode*>(nm->processor.get()))
                vmNode->readLineProfile(latest);
        }
    }

    double peak = 10.0;
    for (const auto& [ln, ns] : latest) {
        (void)ln;
        peak = std::max(peak, ns);
    }
    maxLineNs_ = peak;
    if (latest != lineProfile_) {
        lineProfile_ = std::move(latest);
        profilerStrip_.repaint();
    }
}

void DatitIdeComponent::jumpToSourceLine(int line1Based)
{
    const int maxLine = std::max(0, codeDoc_.getNumLines() - 1);
    const int targetLine = std::clamp(line1Based - 1, 0, maxLine);
    codeEditor_.moveCaretTo(juce::CodeDocument::Position(codeDoc_, targetLine, 0), false);
    codeEditor_.scrollToLine(std::max(0, targetLine - 3));
    codeEditor_.grabKeyboardFocus();
    visualGraph_.highlightLineFromEditor(targetLine + 1);
    autocompleteLabel_.setText("Jumped to line " + juce::String(targetLine + 1), juce::dontSendNotification);
}

namespace {

int extractDiagnosticLineNumber(const std::string& lineText)
{
    size_t i = 0;
    while (i < lineText.size() && (lineText[i] == ' ' || lineText[i] == '\t'))
        ++i;

    // Leading `<line>:<col>:` format (e.g. `6:37: error [DAT2010]: ...`)
    if (i < lineText.size() && std::isdigit(static_cast<unsigned char>(lineText[i]))) {
        int lineNum = 0;
        size_t j = i;
        while (j < lineText.size() && std::isdigit(static_cast<unsigned char>(lineText[j]))) {
            lineNum = lineNum * 10 + (lineText[j] - '0');
            ++j;
        }
        if (j < lineText.size() && lineText[j] == ':') {
            size_t k = j + 1;
            while (k < lineText.size() && std::isdigit(static_cast<unsigned char>(lineText[k])))
                ++k;
            if (k > j + 1 && lineNum > 0)
                return lineNum;
        }
    }

    // Fallback: explicit `line <N>` or `Line <N>`
    for (size_t pos = 0; pos + 5 < lineText.size(); ++pos) {
        if ((lineText.compare(pos, 5, "line ") == 0 || lineText.compare(pos, 5, "Line ") == 0)
            && std::isdigit(static_cast<unsigned char>(lineText[pos + 5]))) {
            int parsed = 0;
            size_t j = pos + 5;
            while (j < lineText.size() && std::isdigit(static_cast<unsigned char>(lineText[j]))) {
                parsed = parsed * 10 + (lineText[j] - '0');
                ++j;
            }
            if (parsed > 0)
                return parsed;
        }
    }
    return 0;
}

} // namespace

void DatitIdeComponent::mouseUp(const juce::MouseEvent& e)
{
    if (e.eventComponent == &telemetryLabel_) {
        if (selectedNodeId_ == 0) return;
        uint32_t trapLine = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
                if (const auto* vmNode = dynamic_cast<const nodes::DatitVmNode*>(nm->processor.get()))
                    trapLine = vmNode->lastOffendingLoopLine();
            }
        }
        if (trapLine > 0) jumpToSourceLine(static_cast<int>(trapLine));
        return;
    }

    if (e.eventComponent == &outputBox_ && activeOutputTab_ == OutputTab::Diagnostics) {
        const juce::String full = outputBox_.getText();
        const int caret = std::clamp(outputBox_.getCaretPosition(), 0, full.length());
        int lineStart = full.substring(0, caret).lastIndexOfChar('\n');
        lineStart = (lineStart < 0) ? 0 : lineStart + 1;
        int lineEnd = full.indexOfChar(caret, '\n');
        if (lineEnd < 0) lineEnd = full.length();

        for (int attempt = 0; attempt < 4; ++attempt) {
            const std::string s = full.substring(lineStart, lineEnd).toStdString();
            if (const int parsed = extractDiagnosticLineNumber(s); parsed > 0) {
                jumpToSourceLine(parsed);
                return;
            }
            if (lineStart <= 0)
                break;
            lineEnd = lineStart - 1;
            const int prevNl = full.substring(0, lineEnd).lastIndexOfChar('\n');
            lineStart = (prevNl < 0) ? 0 : prevNl + 1;
        }
    }
}

void DatitIdeComponent::toggleEditOutside()
{
    if (watchingExternalFile_) {
        watchingExternalFile_ = false;
        editOutsideBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1f2937));
        editOutsideBtn_.setButtonText("Edit Outside");
        updateAutocompleteHint();
        return;
    }

    const juce::File extDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("datit_external");
    extDir.createDirectory();
    std::string titleSlug;
    {
        const auto compiled = core::datit::DatitCompiler::compile(codeDoc_.getAllContent().toStdString());
        if (compiled.success && compiled.bytecode && !compiled.bytecode->meta.name.empty()) {
            for (char c : compiled.bytecode->meta.name) {
                const auto uc = static_cast<unsigned char>(c);
                titleSlug.push_back((std::isalnum(uc) || c == '-' || c == '_') ? c : '_');
            }
        }
    }
    if (titleSlug.empty()) titleSlug = "datit_node";
    const std::string fname = titleSlug + "_" + std::to_string(selectedNodeId_) + ".datit";
    watchedFile_ = extDir.getChildFile(fname);
    watchedFile_.replaceWithText(codeDoc_.getAllContent());
    watchedLastMod_ = watchedFile_.getLastModificationTime();
    watchedLastSize_ = watchedFile_.getSize();
    externalReloadCountdown_ = 0;
    watchingExternalFile_ = true;

    editOutsideBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    editOutsideBtn_.setButtonText("Watching...");
    autocompleteLabel_.setText("Watching external save: " + watchedFile_.getFullPathName(), juce::dontSendNotification);

    StudioPreferences prefs;
    prefs.load();
    bool launched = false;
    if (!prefs.codeEditorPath.empty()) {
        const juce::File editorBin(prefs.codeEditorPath);
        if (editorBin.existsAsFile()) {
            juce::ChildProcess proc;
            launched = proc.start(juce::StringArray{editorBin.getFullPathName(), watchedFile_.getFullPathName()});
        }
    }
    if (!launched)
        watchedFile_.startAsProcess();
}

void DatitIdeComponent::pollExternalFileWatcher()
{
    if (!watchedFile_.existsAsFile())
        return;
    const auto mtime = watchedFile_.getLastModificationTime();
    const int64_t sz = watchedFile_.getSize();
    if (mtime != watchedLastMod_ || sz != watchedLastSize_) {
        watchedLastMod_ = mtime;
        watchedLastSize_ = sz;
        externalReloadCountdown_ = 3; // ~250-300ms debounce before reading
    } else if (externalReloadCountdown_ > 0 && --externalReloadCountdown_ == 0) {
        const juce::String diskText = watchedFile_.loadFileAsString();
        if (diskText.isNotEmpty() && diskText != codeDoc_.getAllContent()) {
            suppressAutoCompile_ = true;
            codeDoc_.replaceAllContent(diskText);
            suppressAutoCompile_ = false;
            compileAndApply(true, false);
            autocompleteLabel_.setText("Reloaded external edit: " + watchedFile_.getFileName(), juce::dontSendNotification);
        }
    }
}

void DatitIdeComponent::updateTelemetryDisplay()
{
    if (selectedNodeId_ == 0) {
        telemetryLabel_.setText(lastCompileOk_ ? "Compiler: OK (unattached)" : "Compiler: ERROR", juce::dontSendNotification);
        return;
    }

    core::datit::VmTelemetrySnapshot tel{};
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
            if (const auto* vmNode = dynamic_cast<const nodes::DatitVmNode*>(nm->processor.get()))
                tel = vmNode->readTelemetrySnapshot();
        }
    }

    const double insPerSmp = (tel.totalSamplesProcessed > 0)
        ? (static_cast<double>(tel.totalInstructionsExecuted) / static_cast<double>(tel.totalSamplesProcessed))
        : 0.0;
    std::ostringstream os;
    os << (lastCompileOk_ ? "VM LIVE" : "ERR")
       << " | " << static_cast<int>(std::round(insPerSmp)) << " ops/smp"
       << " | PDC " << tel.reportedLatencySamples << "spl";
    if (tel.offendingLoopLine > 0)
        os << " | LOOP CAP L" << tel.offendingLoopLine << " (Click)";
    else if (tel.trapFlags != 0)
        os << " | TRAP";
    telemetryLabel_.setText(os.str(), juce::dontSendNotification);
}

void DatitIdeComponent::setOutputTab(OutputTab tab)
{
    activeOutputTab_ = tab;
    auto styleTab = [](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId, active ? juce::Colour(0xff1f6feb) : juce::Colour(0xff21262d));
    };
    styleTab(tabDiagBtn_, tab == OutputTab::Diagnostics);
    styleTab(tabAsmBtn_, tab == OutputTab::Bytecode);
    styleTab(tabCppBtn_, tab == OutputTab::CppTranspile);
    styleTab(tabAnalyzerBtn_, tab == OutputTab::DspAnalyzer);

    const bool showAna = (tab == OutputTab::DspAnalyzer);
    outputBox_.setVisible(!showAna);
    analyzerPanel_.setVisible(showAna);

    if (tab == OutputTab::Diagnostics)       outputBox_.setText(cachedDiagnostics_, juce::dontSendNotification);
    else if (tab == OutputTab::Bytecode)   outputBox_.setText(cachedAsm_, juce::dontSendNotification);
    else if (tab == OutputTab::CppTranspile) outputBox_.setText(cachedCpp_, juce::dontSendNotification);
    else analyzerPanel_.analyzeProgram(lastCompiledProgram_, codeDoc_.getAllContent().toStdString(), processor_.currentSampleRateHz());
}

void DatitIdeComponent::setFindBarVisible(bool visible)
{
    findBarVisible_ = visible;
    resized();
    if (visible)
        findInput_.grabKeyboardFocus();
}

void DatitIdeComponent::exportAsCustomCppSdkNode()
{
    if (cachedCpp_.empty() || cachedCpp_.rfind("// Fix", 0) == 0) {
        autocompleteLabel_.setText("Compile valid Datit code before exporting as C++ SDK node.", juce::dontSendNotification);
        return;
    }
    const std::string nodeName = "DatitCustomNode";
    const auto outDir = std::filesystem::path(StudioPreferences::userPresetsDir().getParentDirectory().getFullPathName().toStdString()) / "CustomNodes";
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    const auto outPath = outDir / (nodeName + ".cpp");

    std::ostringstream oss;
    oss << "// Auto-generated by Plugit Datit IDE -> Custom C++ SDK Node Exporter\n";
    oss << "#include <plugit_sdk/PlugitNodeSdk.h>\n\n";
    oss << "// --- Transpiled Datit Kernel ---\n";
    oss << cachedCpp_ << "\n\n";
    oss << "// ABI Registration hook\n";
    oss << "extern \"C\" int plugit_custom_node_abi_version() { return 1; }\n";

    std::ofstream os(outPath, std::ios::binary);
    if (!os) {
        autocompleteLabel_.setText("Failed to write Custom C++ SDK node.", juce::dontSendNotification);
        return;
    }
    os << oss.str();

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        model::CustomCppNodeSpec spec;
        spec.typeId = "custom.datit_exported";
        spec.displayName = nodeName;
        spec.sourcePath = outPath.string();
        spec.abiVersion = 1;
        processor_.patchDocument().addCustomCppNode(std::move(spec), true);
    }
    autocompleteLabel_.setText("Exported C++ SDK node -> " + juce::String(outPath.filename().string()), juce::dontSendNotification);
}

void DatitIdeComponent::setIdeViewMode(IdeViewMode mode)
{
    viewMode_ = mode;
    auto styleTab = [](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId, active ? juce::Colour(0xff103d52) : juce::Colour(0xff16212d));
        b.setColour(juce::TextButton::textColourOffId, active ? juce::Colour(0xff22d3ee) : juce::Colours::white);
    };
    styleTab(modeCodeBtn_, mode == IdeViewMode::CodeOnly);
    styleTab(modePatchBtn_, mode == IdeViewMode::PatchOnly);
    styleTab(modeSplitBtn_, mode == IdeViewMode::Split);

    codeEditor_.setVisible(mode != IdeViewMode::PatchOnly);
    profilerStrip_.setVisible(mode != IdeViewMode::PatchOnly);
    visualGraph_.setVisible(mode != IdeViewMode::CodeOnly);
    resized();
}

void DatitIdeComponent::toggleReferenceDrawer()
{
    showReference_ = !showReference_;
    refBtn_.setColour(juce::TextButton::buttonColourId,
                      juce::Colour(showReference_ ? 0xff103d52u : 0xff1f2937u));
    referenceDrawer_.setVisible(showReference_);
    resized();
}

void DatitIdeComponent::triggerFeedWavDialog()
{
    if (selectedNodeId_ == 0) {
        autocompleteLabel_.setText("Select or create a datit.vm node before feeding a .wav file", juce::dontSendNotification);
        return;
    }

    size_t nFeeds = 0;
    std::vector<std::string> feedNames;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
            if (const auto* vmNode = dynamic_cast<const nodes::DatitVmNode*>(nm->processor.get())) {
                nFeeds = vmNode->feedCount();
                for (size_t i = 0; i < nFeeds; ++i)
                    feedNames.push_back(vmNode->feedName(i));
            }
        }
    }

    if (nFeeds == 0) {
        autocompleteLabel_.setText("Current Datit program has no `feed <name> { ... }` block", juce::dontSendNotification);
        return;
    }

    juce::Component::SafePointer<DatitIdeComponent> safeMenuThis(this);
    auto launchPicker = [safeMenuThis](uint32_t feedIdx, const std::string& fname) {
        if (!safeMenuThis) return;
        safeMenuThis->feedChooser_ = std::make_unique<juce::FileChooser>(
            "Select Audio File for Feed \"" + juce::String(fname.empty() ? "source" : fname) + "\"",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.wav;*.aiff;*.aif;*.flac;*.ogg;*.mp3");
        const uint64_t nid = safeMenuThis->selectedNodeId_;
        safeMenuThis->feedChooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis = safeMenuThis, nid, feedIdx](const juce::FileChooser& fc) {
                if (safeThis == nullptr) return;
                const auto f = fc.getResult();
                if (!f.existsAsFile()) return;
                bool ok = false;
                std::vector<float> chL, chR;
                double srcSr = 48000.0;
                {
                    juce::AudioFormatManager fm;
                    fm.registerBasicFormats();
                    if (std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(f)); reader && reader->lengthInSamples > 0) {
                        srcSr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
                        const int64_t cap = std::min<int64_t>(reader->lengthInSamples, 2880000);
                        const int nCh = std::max(1, static_cast<int>(reader->numChannels));
                        juce::AudioBuffer<float> buf(nCh, static_cast<int>(cap));
                        if (reader->read(&buf, 0, static_cast<int>(cap), 0, true, nCh > 1)) {
                            const float* pL = buf.getReadPointer(0);
                            const float* pR = (nCh > 1) ? buf.getReadPointer(1) : pL;
                            chL.assign(pL, pL + cap);
                            chR.assign(pR, pR + cap);
                        }
                    }
                }
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    if (auto* nm = safeThis->processor_.patchDocument().findNodeRecursive(nid); nm && nm->processor) {
                        if (auto* vm = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get())) {
                            if (!chL.empty())
                                ok = vm->triggerFeedSamples(feedIdx, chL, chR, srcSr, false);
                            else if (f.hasFileExtension("wav"))
                                ok = vm->triggerFeedFile(feedIdx, f.getFullPathName().toStdString());
                            if (ok) {
                                if (!nm->state.is_object()) nm->state = nlohmann::json::object();
                                nm->state["lastFeedPath"] = f.getFullPathName().toStdString();
                                nm->state["lastFeedIndex"] = static_cast<int>(feedIdx);
                            }
                        }
                    }
                }
                safeThis->autocompleteLabel_.setText(
                    ok ? ("Fed audio into feed #" + juce::String(feedIdx) + ": " + f.getFileName())
                       : "Failed to decode or execute feed audio file",
                    juce::dontSendNotification);
            });
    };

    if (nFeeds == 1) {
        launchPicker(0u, feedNames[0]);
        return;
    }

    juce::PopupMenu menu;
    for (size_t i = 0; i < nFeeds; ++i)
        menu.addItem(static_cast<int>(i) + 1, "Feed \"" + juce::String(feedNames[i]) + "\"");
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&feedWavBtn_),
                       [launchPicker, feedNames](int chosen) {
                           if (chosen > 0 && static_cast<size_t>(chosen - 1) < feedNames.size())
                               launchPicker(static_cast<uint32_t>(chosen - 1), feedNames[static_cast<size_t>(chosen - 1)]);
                       });
}

} // namespace plugit::editor
