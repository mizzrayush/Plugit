#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_opengl/juce_opengl.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/SceneModel.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/OpenGl3DPbrEngine.h"
#include "plugit/runtime/OpenGlMultipassFbo.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace plugit::runtime {

class PlugitAudioProcessor;

enum class GpuInsetKind : uint8_t {
    Shader = 0,
    Scene3D = 1,
    ScriptView3D = 2
};

struct GpuInsetDescriptor {
    uint64_t widgetId = 0;
    GpuInsetKind kind = GpuInsetKind::Shader;
    float normX = 0.0f;
    float normY = 0.0f;
    float normW = 0.0f;
    float normH = 0.0f;
    float cornerRadiusPx = 8.0f;
    std::string presetId;
    std::string customGlsl;
    uint32_t accentArgb = 0xff38bdf8u;
    float mouseNormX = 0.5f;
    float mouseNormY = 0.5f;
    bool mouseDown = false;
    bool mouseHover = false;
    std::optional<Scene3DRenderPacket> script3DPacket;
};

// Hardware-accelerated JUCE OpenGLContext backdrop with graceful deterministic software parity.
// Attaches OpenGL ONLY when component has a real native peer and GPU mode is enabled, guaranteeing
// zero headless crashes or hangs inside DAW/pluginval background probes.
class SceneGpuRenderer final : private juce::OpenGLRenderer {
public:
    explicit SceneGpuRenderer(PlugitAudioProcessor& processor);
    ~SceneGpuRenderer() override;

    void attachIfReady(juce::Component& target);
    void detach();
    void updateViewportSize(int width, int height, float scale) noexcept;
    void uploadUiOverlay(const juce::Image& image);
    [[nodiscard]] bool hasOverlayPixelsForTest() const;
    [[nodiscard]] bool hasUploadedOverlay() const noexcept { return overlayUploadedOnce_.load(std::memory_order_acquire); }
    void updateShaderConfig(const std::string& presetId, const std::string& customGlsl,
                            uint32_t accentArgb, float xyX, float xyY,
                            model::SceneSkinPreset skin = model::SceneSkinPreset::ObsidianCyan);
    void updateParamUniforms(const std::array<float, 8>& paramValues) noexcept;
    void updateTelemetry(const core::VisualTelemetryFrame& frame, bool triggerGlRepaint = true);
    void updateGpuInsets(std::vector<GpuInsetDescriptor> insets);
    [[nodiscard]] size_t activeGpuInsetCountForTest() const;
    [[nodiscard]] std::vector<GpuInsetDescriptor> gpuInsetsForTest() const;
    [[nodiscard]] static const char* defaultShaderIdForSkin(model::SceneSkinPreset skin) noexcept;
    [[nodiscard]] static bool validateFragmentShaderSafety(std::string_view glsl, std::string& outReason);

    [[nodiscard]] bool isContextActive() const noexcept { return attached_; }
    [[nodiscard]] bool isGl3DPbrActive() const noexcept { return attached_ && gl3dEngine_.isInitialized(); }
    [[nodiscard]] std::string lastCompileError() const;
    [[nodiscard]] std::vector<core::scene::GlslCompileDiagnostic> lastMultipassDiagnostics() const;
    [[nodiscard]] OpenGl3DPbrEngine& gl3DEngine() noexcept { return gl3dEngine_; }
    [[nodiscard]] OpenGlMultipassFbo& multipassFbo() noexcept { return multipassFbo_; }

    // Deterministic software fallback / overlay painter for headless rendering or non-GL peers
    static void paintSoftwareShaderBackdrop(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneModel& scene,
        const core::VisualTelemetryFrame& tele,
        float phaseSec);

private:
    struct CachedInsetProgram {
        std::unique_ptr<juce::OpenGLShaderProgram> prog;
        std::unique_ptr<juce::OpenGLShaderProgram::Attribute> posAttr;
        std::unique_ptr<juce::OpenGLShaderProgram::Uniform> uRes, uTime, uRms, uPeak, uAccent, uXy, uMouse, uSpec;
        std::array<std::unique_ptr<juce::OpenGLShaderProgram::Uniform>, 8> uParams;
    };

    void newOpenGLContextCreated() override;
    void renderOpenGL() override;
    void openGLContextClosing() override;
    void rebuildShader(const std::string& presetId, const std::string& customGlsl, model::SceneSkinPreset skin, bool forceFallbackDefault = false);
    CachedInsetProgram* resolveInsetProgram(const GpuInsetDescriptor& ins, model::SceneSkinPreset fallbackSkin);
    bool renderPresetShader(int w, int h);
    void renderGpuInsets(const std::vector<GpuInsetDescriptor>& insets, int fullW, int fullH, model::SceneSkinPreset fallbackSkin);
    void compositeUiOverlay(int w, int h);

    PlugitAudioProcessor& processor_;
    juce::OpenGLContext glContext_;
    bool attached_ = false;

    std::mutex shaderMutex_;
    std::string desiredPresetId_{"obsidian_grid"};
    std::string desiredCustomGlsl_;
    model::SceneSkinPreset desiredSkin_{model::SceneSkinPreset::ObsidianCyan};
    bool shaderDirty_ = true;
    bool customShaderCircuitBroken_ = false;
    std::string circuitBrokenShaderKey_;
    std::string lastError_;

    bool activeProgramIsCustom_ = false;
    int slowCustomFrameStreak_ = 0;

    std::unique_ptr<juce::OpenGLShaderProgram> program_;
    std::unique_ptr<juce::OpenGLShaderProgram::Attribute> posAttr_;
    std::unique_ptr<juce::OpenGLShaderProgram::Uniform> uRes_, uTime_, uRms_, uPeak_, uAccent_, uXy_, uSpec_;
    std::array<std::unique_ptr<juce::OpenGLShaderProgram::Uniform>, 8> uParams_;
    unsigned int quadVao_ = 0;
    unsigned int vbo_ = 0;

    std::atomic<bool> shuttingDown_{false};
    std::atomic<int> viewportW_{800};
    std::atomic<int> viewportH_{500};
    std::atomic<float> renderScale_{1.0f};

    std::mutex overlayMutex_;
    std::vector<uint8_t> overlayStagingRgba_;
    std::vector<uint8_t> overlayCpuScratch_;
    std::vector<uint8_t> overlayUploadScratch_;
    int overlayStagingW_ = 0;
    int overlayStagingH_ = 0;
    bool overlayDirty_ = false;
    std::atomic<bool> overlayUploadedOnce_{false};
    std::unique_ptr<juce::OpenGLShaderProgram> overlayProg_;
    unsigned int overlayVao_ = 0;
    unsigned int overlayVbo_ = 0;
    unsigned int overlayTex_ = 0;
    int overlayTexW_ = 0;
    int overlayTexH_ = 0;

    std::atomic<uint32_t> accentArgb_{0xff38bdf8u};
    std::atomic<float> xyX_{0.5f}, xyY_{0.5f};
    std::atomic<float> rms_{0.0f}, peak_{0.0f}, timeSec_{0.0f};
    std::array<std::atomic<float>, 32> spec_{};
    std::array<std::atomic<float>, 8> paramUniforms_{};
    std::atomic<bool> useMultipass_{false};
    mutable std::mutex insetMutex_;
    std::vector<GpuInsetDescriptor> gpuInsets_;
    std::unordered_map<std::string, std::unique_ptr<CachedInsetProgram>> insetPrograms_;
    std::unordered_set<std::string> failedInsetKeys_;
    OpenGl3DPbrEngine gl3dEngine_;
    OpenGlMultipassFbo multipassFbo_;
    Scene3DRenderSnapshot glSnapshot_{};
};

} // namespace plugit::runtime
