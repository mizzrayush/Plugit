#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

struct ExportedParamDesc {
    const char* id = "";
    const char* displayName = "";
    uint64_t targetNodeId = 0;
    const char* targetParamName = "";
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.5f;
    float skew = 1.0f;
    const char* unit = "";
    float step = 0.0f;
    const char* choiceLabels = "";
    bool polyModulatable = false;
};

// Phase 7 (7.31 / 7.39): one baked factory preset. Values are normalized
// 0..1 against the exported parameter binding, and the graph never changes.
struct ExportedPresetValueDesc {
    const char* exposedId = "";
    double normalizedValue = 0.0;
};

struct ExportedPresetWidgetDesc {
    uint64_t widgetId = 0;
    const char* targetParamName = "";
    double value = 0.0;
    const char* textValue = "";
    bool hasTextValue = false;
};

struct ExportedPresetDesc {
    const char* id = "";
    const char* name = "";
    const char* category = "";
    const char* author = "";
    std::vector<ExportedPresetValueDesc> values;
    std::vector<ExportedPresetWidgetDesc> widgets;
};

struct ExportedPluginSpec {
    const char* pluginName = "PlugitPlugin";
    bool isSynth = true;
    bool acceptsMidi = true;
    bool producesMidi = false;
    bool isMidiEffect = false;
    std::string_view patchJson;
    void (*registerNodesFn)(nodes::NodeRegistry&) = nullptr;
    std::vector<ExportedParamDesc> parameters;
    std::vector<ExportedPresetDesc> presets;
    int defaultPresetIndex = -1; // -1 = host state wins (7.41)
    const char* companyName = "Plugit";
    const char* bundleId = "";
    const char* version = "1.0.0";
    bool (*onLicenseLoadFn)(const char* pluginName,
                            const char* companyName,
                            const char* bundleId,
                            const char* version) noexcept = nullptr;
    bool (*onLicensePeriodicCheckFn)(const char* pluginName,
                                     const char* companyName,
                                     const char* bundleId,
                                     const char* version) noexcept = nullptr;
    int auxOutputBusCount = 0;
    bool auxOutputStereoFallback = true;
    bool supportsMidi2 = false;
    const char* runtimeAssetPolicy = "embed";
    int realtimeOversampling = 1;
    int offlineOversampling = 1;
    bool exposeHqOversamplingHeader = false;
    bool enableNetworking = false;
    model::LicensingUiConfig licensingUi{};
};

// AudioProcessor hosting a self-contained exported Plugit patch with exact DAW parameters
// and Perform Mode UI (zero dependency on plugit_editor).
class PlugitExportedProcessor : public PlugitAudioProcessor {
public:
    explicit PlugitExportedProcessor(ExportedPluginSpec spec);
    ~PlugitExportedProcessor() override;

    [[nodiscard]] int32_t resolveSlotForBinding(const model::ParameterBindingModel& binding) const noexcept override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;

    [[nodiscard]] bool isLicenseAuthorized() const noexcept { return licenseAuthorized_.load(std::memory_order_acquire); }
    void runPeriodicLicenseCheck() noexcept;

    [[nodiscard]] std::vector<RuntimeFactoryPreset> runtimeFactoryPresets() const override;
    [[nodiscard]] std::string activeFactoryPresetName() const override;
    [[nodiscard]] int defaultRuntimeFactoryPresetIndex() const noexcept override { return spec_.defaultPresetIndex; }
    bool applyRuntimeFactoryPreset(const std::string& presetId) override;

protected:
    void appendCustomTapeBindings(core::CompiledExecutionTape& tape) override;
    void syncRegisteredParametersFromPatch() override;
    void flushRegisteredParametersToPatch() override;

private:
    bool applyFactoryPresetByIndex(size_t index);

    ExportedPluginSpec spec_;
    bool hostStateRestored_ = false;
    bool defaultPresetApplied_ = false;
    std::atomic<bool> licenseAuthorized_{true};
    std::atomic<int> activePresetIndex_{-1};
    std::unique_ptr<juce::Timer> periodicLicenseTimer_;
};

} // namespace plugit::runtime
