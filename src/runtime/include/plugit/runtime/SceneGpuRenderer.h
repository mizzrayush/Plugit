#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_opengl/juce_opengl.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/SceneModel.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/OpenGl3DPbrEngine.h"
#include "plugit/runtime/OpenGlMultipassFbo.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace plugit::runtime {

class PlugitAudioProcessor;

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
    void updateShaderConfig(const std::string& presetId, const std::string& customGlsl,
                            uint32_t accentArgb, float xyX, float xyY,
                            model::SceneSkinPreset skin = model::SceneSkinPreset::ObsidianCyan);
    void updateParamUniforms(const std::array<float, 8>& paramValues) noexcept;
    void updateTelemetry(const core::VisualTelemetryFrame& frame);
    [[nodiscard]] static const char* defaultShaderIdForSkin(model::SceneSkinPreset skin) noexcept;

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
    void newOpenGLContextCreated() override;
    void renderOpenGL() override;
    void openGLContextClosing() override;
    void rebuildShaderLocked();
    void renderPresetShader(int w, int h);
    void compositeUiOverlay(int w, int h);

    PlugitAudioProcessor& processor_;
    juce::OpenGLContext glContext_;
    bool attached_ = false;

    std::mutex shaderMutex_;
    std::string desiredPresetId_{"obsidian_grid"};
    std::string desiredCustomGlsl_;
    model::SceneSkinPreset desiredSkin_{model::SceneSkinPreset::ObsidianCyan};
    bool shaderDirty_ = true;
    std::string lastError_;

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
    int overlayStagingW_ = 0;
    int overlayStagingH_ = 0;
    bool overlayDirty_ = false;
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
    core::VisualTelemetryFrame latestTelemetry_{};
    OpenGl3DPbrEngine gl3dEngine_;
    OpenGlMultipassFbo multipassFbo_;
    Scene3DRenderSnapshot glSnapshot_{};
};

} // namespace plugit::runtime
