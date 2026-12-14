#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/SceneModel.h"
#include <nlohmann/json.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace plugit::runtime {

class PlugitAudioProcessor;

// Opt-in JUCE 8 Chromium Edge WebView2 host for HTML/CSS/JS custom front panels.
// Uses Pimpl so host class size and ABI stay identical whether WebView2 SDK is active or 0.
class WebViewSceneHost final : public juce::Component {
public:
    struct VirtualResource {
        std::string body;
        std::string mimeType;
    };

    explicit WebViewSceneHost(PlugitAudioProcessor& processor);
    ~WebViewSceneHost() override;

    [[nodiscard]] static bool isWebView2SdkCompiled() noexcept;

    [[nodiscard]] static std::optional<VirtualResource> resolveVirtualResource(
        const model::SceneModel& scene,
        std::string_view requestPath);

    [[nodiscard]] static nlohmann::json buildParamsSnapshotJson(PlugitAudioProcessor& proc);
    static bool handleBridgeSetParam(
        PlugitAudioProcessor& proc,
        const std::string& paramIdOrIndex,
        float normalizedValue);
    static void handleBridgeMidiNote(
        PlugitAudioProcessor& proc,
        int midiNote,
        int velocity,
        bool noteOn);
    [[nodiscard]] static nlohmann::json buildPresetsSnapshotJson(PlugitAudioProcessor& proc);
    static bool handleBridgeRecallPreset(PlugitAudioProcessor& proc, int index);

    void syncContent(const std::string& html, const std::string& css, const std::string& js, uint32_t bgArgb);
    void reload();
    void pushTelemetry(const core::VisualTelemetryFrame& tele, double beat, double bpm, bool playing);
    void notifyParamChanged(const std::string& id, float normalizedValue);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace plugit::runtime
