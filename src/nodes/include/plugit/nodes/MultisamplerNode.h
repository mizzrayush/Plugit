#pragma once
#include "plugit/core/EpochReclaimer.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/DfdStreamEngine.h"
#include "plugit/core/dsp/MultisampleModel.h"
#include "plugit/core/dsp/SamplePackArchive.h"
#include "plugit/core/dsp/SfzParser.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace plugit::nodes {

class MultisamplerNode final : public core::NodeProcessor {
public:
    enum class LoadState : uint8_t {
        Empty = 0,
        Loading = 1,
        Loaded = 2,
        MissingLibrary = 3,
        CorruptOrInvalid = 4
    };

    struct BankSnapshot {
        std::string bankName;
        std::string sourcePath;
        size_t regionCount = 0;
        size_t ramBytes = 0;
        uint32_t activeVoices = 0;
        uint64_t underruns = 0;
        LoadState state = LoadState::Empty;
        std::string lastError;
        core::dsp::MultisampleBank model;
    };

    MultisamplerNode();
    ~MultisamplerNode() override;

    const char* getTypeId() const noexcept override { return "gen.multisampler"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;

    bool readVisualTelemetry(core::NodeVisualTelemetry& out) const noexcept override;
    std::unique_ptr<core::RetiredResource> takeRetiredResource();

    bool setProgramSource(std::string_view pathOrSfz, std::string* errOut = nullptr) override;
    [[nodiscard]] std::string_view getProgramSource() const noexcept override;
    std::string saveNodeCustomDataJson() const;
    bool applyNodeCustomDataJson(const std::string& json);
    bool waitForPendingWork(int timeoutMs = 4000) override;

    // Studio & test helpers
    bool loadBankSynchronous(const std::string& pathOrSfz, std::string* errOut = nullptr);
    bool applyAuthoredBank(const core::dsp::MultisampleBank& bank, std::string* errOut = nullptr);
    [[nodiscard]] BankSnapshot snapshot() const;
    [[nodiscard]] core::dsp::DfdStreamEngine& dfdEngine() noexcept { return engine_; }
    [[nodiscard]] const core::dsp::CompiledMultisampleBank* activeCompiledBank() const noexcept
    {
        return activeBankPtr_.load(std::memory_order_acquire);
    }

private:
    struct RetiredBankHolder final : public core::RetiredResource {
        std::shared_ptr<const core::dsp::CompiledMultisampleBank> ref;
        uint64_t retiredAtEpoch = 0;
    };

    void waitAudioEpochIdle(uint64_t expectedEpoch) const noexcept
    {
        if ((expectedEpoch & 1u) != 0u) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
            while (audioEpoch_.load(std::memory_order_seq_cst) == expectedEpoch
                   && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
        }
    }

    void enqueueLoad(std::string source);
    void workerLoop();
    bool buildAndPublishBank(const std::string& source,
                             const core::dsp::MultisampleBank* explicitBank,
                             std::string* errOut);

    core::dsp::DfdStreamEngine engine_;
    std::atomic<const core::dsp::CompiledMultisampleBank*> activeBankPtr_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    std::shared_ptr<const core::dsp::CompiledMultisampleBank> ownedBank_;
    std::deque<std::unique_ptr<RetiredBankHolder>> retiredQueue_;

    // Parameters (lock-free audio reads)
    std::atomic<float> gain_{0.85f};
    std::atomic<float> transpose_{0.0f};
    std::atomic<float> tuneCents_{0.0f};
    std::atomic<int> polyphony_{64};
    std::atomic<float> attackScale_{1.0f};
    std::atomic<float> releaseScale_{1.0f};
    std::atomic<float> velCurve_{1.0f};
    std::atomic<float> bendRange_{2.0f};
    std::atomic<int> preloadKb_{64};
    std::atomic<int> ramBudgetMb_{512};
    std::atomic<bool> multiOut_{false};
    std::atomic<bool> dfdMode_{true};

    // Status & metadata
    std::atomic<uint8_t> loadState_{static_cast<uint8_t>(LoadState::Empty)};
    std::atomic<uint32_t> regionCountAtom_{0};
    std::atomic<uint64_t> ramBytesAtom_{0};
    std::atomic<float> outPeakAtom_{0.0f};
    std::atomic<int> lastDataIndex_{-1};

    mutable std::mutex stateMutex_;
    std::string sourcePath_;
    mutable std::string cachedSourceView_;
    std::string inlineSfzFallback_;
    std::string lastError_;
    core::dsp::MultisampleBank cachedModel_;

    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::string queuedSource_;
    bool hasJob_ = false;
    bool quitWorker_ = false;
    std::atomic<bool> pendingLoad_{false};
    std::thread worker_;
};

} // namespace plugit::nodes
