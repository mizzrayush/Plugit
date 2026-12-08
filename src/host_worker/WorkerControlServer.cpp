#include "WorkerControlServer.h"
#include "WorkerScanMode.h"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

namespace plugit::host_worker {

using namespace plugit::core::host;

class HostedEditorContainerWindow final : public juce::Component {
public:
    HostedEditorContainerWindow(std::unique_ptr<juce::AudioProcessorEditor> ed,
                                uint64_t parentHwnd,
                                const juce::String& title)
        : editor_(std::move(ed)), title_(title)
    {
        setOpaque(true);
        if (editor_) {
            addAndMakeVisible(editor_.get());
            const int w = std::max(240, editor_->getWidth());
            const int h = std::max(160, editor_->getHeight());
            setSize(w, h);
        } else {
            setSize(360, 220);
        }

        const int styleFlags = (parentHwnd != 0)
            ? 0
            : (juce::ComponentPeer::windowHasTitleBar
               | juce::ComponentPeer::windowHasCloseButton
               | juce::ComponentPeer::windowIsResizable
               | juce::ComponentPeer::windowAppearsOnTaskbar);

        addToDesktop(styleFlags, reinterpret_cast<void*>(static_cast<uintptr_t>(parentHwnd)));
        if (parentHwnd == 0) {
            centreWithSize(getWidth(), getHeight());
        } else {
            setTopLeftPosition(0, 0);
        }
        setVisible(true);
    }

    ~HostedEditorContainerWindow() override
    {
        removeFromDesktop();
        editor_.reset();
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff10141c));
    }

    void resized() override
    {
        if (editor_) {
            editor_->setBounds(getLocalBounds());
        }
    }

    void userTriedToCloseWindow() override
    {
        setVisible(false);
    }

private:
    std::unique_ptr<juce::AudioProcessorEditor> editor_;
    juce::String title_;
};

WorkerControlServer::WorkerControlServer(SharedWorkerSessionMemory* shm,
                                         WorkerAudioLoop* audioLoop,
                                         uint32_t watchParentPid)
    : shm_(shm), audioLoop_(audioLoop), watchParentPid_(watchParentPid)
{
    vst3Format_ = std::make_unique<juce::VST3PluginFormat>();
}

WorkerControlServer::~WorkerControlServer()
{
    stop();
}

void WorkerControlServer::start()
{
    if (shm_ != nullptr) {
        shm_->audio.header.heartbeatEpochMs.store(monotonicNowMilliseconds(), std::memory_order_release);
        shm_->audio.header.workerState.store(static_cast<uint32_t>(WorkerState::Ready), std::memory_order_release);
    }
    startTimer(20);
}

void WorkerControlServer::stop()
{
    stopTimer();
    closeEditor();
    unloadPlugin();
}

bool WorkerControlServer::isParentAlive() const noexcept
{
    if (watchParentPid_ == 0) return true;
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(watchParentPid_));
    if (!h) return false;
    const DWORD r = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return r == WAIT_TIMEOUT;
#else
    return kill(static_cast<pid_t>(watchParentPid_), 0) == 0;
#endif
}

void WorkerControlServer::timerCallback()
{
    if (shm_ == nullptr) return;

    shm_->audio.header.heartbeatEpochMs.store(monotonicNowMilliseconds(), std::memory_order_release);

    if (!isParentAlive()) {
        stop();
        if (audioLoop_) audioLoop_->stop();
        juce::MessageManager::getInstance()->stopDispatchLoop();
        return;
    }

    const uint32_t cmdSeq = shm_->control.commandSeq.load(std::memory_order_acquire);
    if (cmdSeq > lastHandledSeq_) {
        lastHandledSeq_ = cmdSeq;
        const auto kind = static_cast<ControlCommandKind>(
            shm_->control.commandKind.load(std::memory_order_acquire));
        handleCommand(kind);
        shm_->control.ackSeq.store(cmdSeq, std::memory_order_release);
    }

    // Keep live editor state mirrored for parent notifications.
    if (editorWindow_) {
        shm_->control.editorWidth.store(static_cast<uint32_t>(editorWindow_->getWidth()), std::memory_order_relaxed);
        shm_->control.editorHeight.store(static_cast<uint32_t>(editorWindow_->getHeight()), std::memory_order_relaxed);
        shm_->control.editorOpen.store(editorWindow_->isVisible() ? 1u : 0u, std::memory_order_relaxed);
    }
}

void WorkerControlServer::handleCommand(ControlCommandKind kind)
{
    auto& ctl = shm_->control;
    auto writeResponseText = [&](const std::string& text) {
        const uint32_t n = static_cast<uint32_t>(std::min(text.size(), static_cast<size_t>(kVst3MaxControlPayload - 1)));
        if (n > 0) std::memcpy(ctl.responsePayload, text.data(), n);
        ctl.responsePayload[n] = '\0';
        ctl.responseBytes.store(n, std::memory_order_release);
    };

    const uint32_t reqLen = std::min(ctl.requestBytes.load(std::memory_order_acquire),
                                     kVst3MaxControlPayload - 1);
    const std::string reqStr(ctl.requestPayload, ctl.requestPayload + reqLen);

    switch (kind) {
    case ControlCommandKind::LoadPlugin: {
        std::string metaJson;
        std::string errMsg;
        if (loadPluginFromPath(reqStr, metaJson, errMsg)) {
            writeResponseText(metaJson);
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        } else {
            writeResponseText(errMsg);
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Failed), std::memory_order_release);
        }
        break;
    }
    case ControlCommandKind::UnloadPlugin: {
        unloadPlugin();
        writeResponseText("");
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::ConfigureAudio: {
        const double sr = ctl.requestedSampleRate.load(std::memory_order_acquire);
        const uint32_t bs = std::max(1u, ctl.requestedBlockSize.load(std::memory_order_acquire));
        if (plugin_) {
            plugin_->prepareToPlay(sr > 0.0 ? sr : 48000.0, static_cast<int>(bs));
            if (audioLoop_) {
                audioLoop_->setPluginInstance(plugin_, sr, static_cast<int>(bs));
            }
            ctl.reportedLatencySamples.store(
                static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples())), std::memory_order_release);
            shm_->audio.header.latencySamples.store(
                static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples())), std::memory_order_release);
        }
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::ResetAudio: {
        if (audioLoop_) audioLoop_->resetAudioState();
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::SetParameter: {
        if (!plugin_) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::NotLoaded), std::memory_order_release);
            break;
        }
        const uint32_t idx = ctl.paramIndex.load(std::memory_order_acquire);
        const float val = std::clamp(ctl.paramValue.load(std::memory_order_acquire), 0.0f, 1.0f);
        const auto& params = plugin_->getParameters();
        if (idx < static_cast<uint32_t>(params.size()) && params[static_cast<int>(idx)] != nullptr) {
            params[static_cast<int>(idx)]->setValueNotifyingHost(val);
            if (idx < kVst3MaxPairedParams) {
                shm_->audio.paramReadback[idx].store(val, std::memory_order_release);
            }
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        } else {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Failed), std::memory_order_release);
        }
        break;
    }
    case ControlCommandKind::GetStateChunk: {
        if (!plugin_) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::NotLoaded), std::memory_order_release);
            break;
        }
        juce::MemoryBlock mb;
        plugin_->getStateInformation(mb);
        const std::string b64 = Vst3CatalogStore::encodeBase64(
            static_cast<const uint8_t*>(mb.getData()), mb.getSize());
        if (b64.size() >= kVst3MaxControlPayload - 1) {
            const auto spillFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                .getChildFile("plugit_vst3_get_" + juce::String(juce::Random::getSystemRandom().nextInt64()) + ".b64");
            if (spillFile.replaceWithText(juce::String(b64))) {
                writeResponseText("@file:" + spillFile.getFullPathName().toStdString());
                ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
                break;
            }
        }
        writeResponseText(b64);
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::SetStateChunk: {
        if (!plugin_) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::NotLoaded), std::memory_order_release);
            break;
        }
        std::string chunkB64 = reqStr;
        if (chunkB64.rfind("@file:", 0) == 0) {
            const juce::File spillFile(juce::String(chunkB64.substr(6)));
            if (spillFile.existsAsFile()) {
                chunkB64 = spillFile.loadFileAsString().toStdString();
                spillFile.deleteFile();
            } else {
                chunkB64.clear();
            }
        }
        std::vector<uint8_t> raw;
        if (!Vst3CatalogStore::decodeBase64(chunkB64, raw)) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Failed), std::memory_order_release);
            break;
        }
        if (!raw.empty()) {
            plugin_->setStateInformation(raw.data(), static_cast<int>(raw.size()));
            ctl.reportedLatencySamples.store(
                static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples())), std::memory_order_release);
            shm_->audio.header.latencySamples.store(
                static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples())), std::memory_order_release);
        }
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::SetProgram: {
        if (!plugin_) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::NotLoaded), std::memory_order_release);
            break;
        }
        const int prog = ctl.programIndex.load(std::memory_order_acquire);
        if (prog >= 0 && prog < plugin_->getNumPrograms()) {
            plugin_->setCurrentProgram(prog);
            const uint32_t lat = static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples()));
            ctl.reportedLatencySamples.store(lat, std::memory_order_release);
            shm_->audio.header.latencySamples.store(lat, std::memory_order_release);
            const auto& params = plugin_->getParameters();
            const uint32_t mirrorCount = std::min(static_cast<uint32_t>(params.size()), kVst3MaxPairedParams);
            for (uint32_t i = 0; i < mirrorCount; ++i) {
                if (params[static_cast<int>(i)]) {
                    shm_->audio.paramReadback[i].store(params[static_cast<int>(i)]->getValue(),
                                                       std::memory_order_release);
                }
            }
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        } else {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Failed), std::memory_order_release);
        }
        break;
    }
    case ControlCommandKind::OpenEditorWindow: {
        openEditor(ctl.parentHwnd.load(std::memory_order_acquire));
        ctl.responseStatus.store(
            editorWindow_ ? static_cast<uint32_t>(ControlResponseStatus::Ok)
                          : static_cast<uint32_t>(ControlResponseStatus::Failed),
            std::memory_order_release);
        break;
    }
    case ControlCommandKind::CloseEditorWindow: {
        closeEditor();
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::ResizeEditor: {
        if (editorWindow_) {
            const int w = std::max(160, static_cast<int>(ctl.editorWidth.load(std::memory_order_acquire)));
            const int h = std::max(120, static_cast<int>(ctl.editorHeight.load(std::memory_order_acquire)));
            editorWindow_->setSize(w, h);
        }
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::QueryMetadata: {
        if (!plugin_) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::NotLoaded), std::memory_order_release);
            break;
        }
        const auto meta = extractMetadataFromInstance(currentDesc_, *plugin_, currentPath_);
        writeResponseText(Vst3CatalogStore::serializePluginMetadataJson(meta));
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::Heartbeat: {
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
    case ControlCommandKind::Shutdown: {
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        shm_->audio.header.workerState.store(static_cast<uint32_t>(WorkerState::ShuttingDown), std::memory_order_release);
        stop();
        if (audioLoop_) audioLoop_->stop();
        juce::MessageManager::getInstance()->stopDispatchLoop();
        break;
    }
    case ControlCommandKind::CaptureEditorThumbnail: {
        if (!plugin_) {
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::NotLoaded), std::memory_order_release);
            break;
        }
        const std::string b64 = captureEditorThumbnailBase64();
        if (b64.empty()) {
            writeResponseText("");
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Failed), std::memory_order_release);
        } else {
            if (b64.size() >= kVst3MaxControlPayload - 1) {
                const auto spillFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                    .getChildFile("plugit_vst3_thumb_" + juce::String(juce::Random::getSystemRandom().nextInt64()) + ".b64");
                if (spillFile.replaceWithText(juce::String(b64))) {
                    writeResponseText("@file:" + spillFile.getFullPathName().toStdString());
                    ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
                    break;
                }
            }
            writeResponseText(b64);
            ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        }
        break;
    }
    default:
        ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
        break;
    }
}

bool WorkerControlServer::loadPluginFromPath(const std::string& filePath,
                                             std::string& outMetadataJson,
                                             std::string& outError)
{
    closeEditor();
    unloadPlugin();

    if (filePath.empty()) {
        outError = "Empty VST3 file path";
        return false;
    }

    juce::OwnedArray<juce::PluginDescription> descs;
    vst3Format_->findAllTypesForFile(descs, juce::String(filePath));
    if (descs.isEmpty()) {
        outError = "No VST3 plugin class found in: " + filePath;
        return false;
    }

    const double sr = shm_->control.requestedSampleRate.load(std::memory_order_acquire);
    const int bs = static_cast<int>(std::max(1u, shm_->control.requestedBlockSize.load(std::memory_order_acquire)));
    const double prepSr = sr > 0.0 ? sr : 48000.0;

    juce::AudioPluginFormatManager mgr;
    mgr.addFormat(std::make_unique<juce::VST3PluginFormat>());
    juce::String loadErr;
    auto inst = mgr.createPluginInstance(*descs[0], prepSr, bs, loadErr);
    if (!inst) {
        outError = "Failed to instantiate VST3: " + loadErr.toStdString();
        return false;
    }

    inst->enableAllBuses();
    inst->prepareToPlay(prepSr, bs);

    std::shared_ptr<juce::AudioPluginInstance> sharedInst(inst.release());
    plugin_ = sharedInst;
    currentDesc_ = *descs[0];
    currentPath_ = filePath;

    const auto& params = plugin_->getParameters();
    const uint32_t mirrorCount = std::min(static_cast<uint32_t>(params.size()), kVst3MaxPairedParams);
    for (uint32_t i = 0; i < mirrorCount; ++i) {
        if (params[static_cast<int>(i)]) {
            shm_->audio.paramReadback[i].store(params[static_cast<int>(i)]->getValue(), std::memory_order_release);
        }
    }
    shm_->audio.paramReadbackCount.store(mirrorCount, std::memory_order_release);

    shm_->control.reportedLatencySamples.store(
        static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples())), std::memory_order_release);
    shm_->control.reportedTailSeconds.store(plugin_->getTailLengthSeconds(), std::memory_order_release);
    shm_->control.isInstrumentPlugin.store(currentDesc_.isInstrument ? 1u : 0u, std::memory_order_release);
    shm_->control.acceptsMidi.store(plugin_->acceptsMidi() ? 1u : 0u, std::memory_order_release);
    shm_->control.producesMidi.store(plugin_->producesMidi() ? 1u : 0u, std::memory_order_release);
    shm_->control.hasNativeEditor.store(plugin_->hasEditor() ? 1u : 0u, std::memory_order_release);

    shm_->audio.header.latencySamples.store(
        static_cast<uint32_t>(std::max(0, plugin_->getLatencySamples())), std::memory_order_release);

    if (audioLoop_) {
        audioLoop_->setPluginInstance(sharedInst, prepSr, bs);
    }

    const auto meta = extractMetadataFromInstance(currentDesc_, *plugin_, currentPath_);
    outMetadataJson = Vst3CatalogStore::serializePluginMetadataJson(meta);
    return true;
}

void WorkerControlServer::unloadPlugin()
{
    if (audioLoop_) {
        audioLoop_->clearPluginInstance();
    }
    plugin_.reset();
    currentPath_.clear();
}

void WorkerControlServer::openEditor(uint64_t parentHwnd)
{
    closeEditor();
    if (!plugin_ || !plugin_->hasEditor()) return;

    std::unique_ptr<juce::AudioProcessorEditor> ed(plugin_->createEditorAndMakeActive());
    if (!ed) return;

    editorWindow_ = std::make_unique<HostedEditorContainerWindow>(
        std::move(ed), parentHwnd, currentDesc_.name);

    shm_->control.editorWidth.store(static_cast<uint32_t>(editorWindow_->getWidth()), std::memory_order_release);
    shm_->control.editorHeight.store(static_cast<uint32_t>(editorWindow_->getHeight()), std::memory_order_release);
    shm_->control.editorOpen.store(1u, std::memory_order_release);
}

void WorkerControlServer::closeEditor()
{
    if (editorWindow_) {
        editorWindow_.reset();
    }
    if (shm_) {
        shm_->control.editorOpen.store(0u, std::memory_order_release);
    }
}

std::string WorkerControlServer::captureEditorThumbnailBase64()
{
    if (!plugin_ || !plugin_->hasEditor())
        return {};

    juce::Image snap;
    if (editorWindow_) {
        const auto lb = editorWindow_->getLocalBounds();
        if (!lb.isEmpty())
            snap = editorWindow_->createComponentSnapshot(lb, false);
    }
    if (!snap.isValid()) {
        std::unique_ptr<juce::AudioProcessorEditor> ownedEd;
        juce::AudioProcessorEditor* ed = plugin_->getActiveEditor();
        if (!ed) {
            ownedEd.reset(plugin_->createEditorAndMakeActive());
            ed = ownedEd.get();
        }
        if (!ed)
            return {};
        int w = ed->getWidth() > 20 ? ed->getWidth() : 480;
        int h = ed->getHeight() > 20 ? ed->getHeight() : 300;
        w = std::clamp(w, 160, 1280);
        h = std::clamp(h, 120, 860);
        if (ownedEd)
            ed->setSize(w, h);
        snap = ed->createComponentSnapshot(juce::Rectangle<int>(0, 0, ed->getWidth(), ed->getHeight()), false);
    }
    if (!snap.isValid() || snap.getWidth() <= 0 || snap.getHeight() <= 0)
        return {};

    constexpr int kMaxW = 280;
    constexpr int kMaxH = 180;
    const float sx = static_cast<float>(kMaxW) / static_cast<float>(snap.getWidth());
    const float sy = static_cast<float>(kMaxH) / static_cast<float>(snap.getHeight());
    const float sc = std::min(1.0f, std::min(sx, sy));
    const int tw = std::max(40, static_cast<int>(std::lround(static_cast<float>(snap.getWidth()) * sc)));
    const int th = std::max(28, static_cast<int>(std::lround(static_cast<float>(snap.getHeight()) * sc)));
    const juce::Image scaled = (tw == snap.getWidth() && th == snap.getHeight())
        ? snap
        : snap.rescaled(tw, th, juce::Graphics::mediumResamplingQuality);

    juce::MemoryOutputStream mos;
    juce::PNGImageFormat pngFmt;
    if (!pngFmt.writeImageToStream(scaled, mos) || mos.getDataSize() == 0)
        return {};

    return Vst3CatalogStore::encodeBase64(static_cast<const uint8_t*>(mos.getData()), mos.getDataSize());
}

} // namespace plugit::host_worker
