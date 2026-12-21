#pragma once
#include <juce_graphics/juce_graphics.h>
#include <juce_opengl/juce_opengl.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GlslShaderTranspiler.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

// Manages OpenGL 3.3 Core Multipass ShaderToy/MNodes FBO pipeline:
// ping-pong GL_RGBA16F Buffer A & Buffer B framebuffers, 4096x2 iWave RGBA8 audio texture,
// iParam[60], iMouse, iBeat/iBpm/iBar, ShaderCache binary reuse, and line-mapped error diagnostics.
class OpenGlMultipassFbo {
public:
    OpenGlMultipassFbo();
    ~OpenGlMultipassFbo();

    OpenGlMultipassFbo(const OpenGlMultipassFbo&) = delete;
    OpenGlMultipassFbo& operator=(const OpenGlMultipassFbo&) = delete;

    // Safe from Message / UI thread (headless or GL active)
    void setSource(std::string_view userGlsl);
    void updateAudioAndParams(
        const core::VisualTelemetryFrame& tele,
        const std::array<float, 60>& params,
        float mouseX, float mouseY, bool mouseDown,
        double beat, double bpm, bool playing);
    void setZonesAndKeys(
        const std::array<std::array<float, 4>, 32>& zoneRects,
        const std::array<std::array<float, 4>, 32>& zoneStates,
        int zoneCount,
        const std::array<int, 4>& keyBits);
    void setKeepDrawingOnResize(bool keep) noexcept { keepDrawingOnResize_ = keep; }
    void setSampleRate(float sr) noexcept { sampleRate_.store(std::max(8000.0f, sr), std::memory_order_relaxed); }
    void setChannelImage(int channelIdx, const juce::Image& image);
    void resetBuffers();

    [[nodiscard]] bool isInitialized() const noexcept { return glReady_.load(std::memory_order_acquire); }
    [[nodiscard]] bool hasValidProgram() const noexcept { return hasValidProgram_.load(std::memory_order_acquire); }
    [[nodiscard]] bool hasBufferA() const noexcept { return usesBufferA_.load(std::memory_order_acquire); }
    [[nodiscard]] bool hasBufferB() const noexcept { return usesBufferB_.load(std::memory_order_acquire); }
    [[nodiscard]] uint64_t frameCount() const noexcept { return frameCounter_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::vector<core::scene::GlslCompileDiagnostic> lastDiagnostics() const;

    // Strictly invoked on OpenGL render thread inside active OpenGLContext
    void initialize(juce::OpenGLContext& ctx);
    void renderFrame(juce::OpenGLContext& ctx, int viewportW, int viewportH);
    void release(juce::OpenGLContext& ctx);

private:
    struct PingPongPair {
        unsigned int fbo[2] = {0, 0};
        unsigned int tex[2] = {0, 0};
        int readIdx = 0;
        int width = 0;
        int height = 0;
    };

    struct FrameSnapshot {
        core::VisualTelemetryFrame tele{};
        std::array<float, 60> params{};
        float mouseX = 0.0f, mouseY = 0.0f;
        bool mouseDown = false;
        double beat = 0.0, bpm = 120.0;
        bool playing = false;
        std::array<std::array<float, 4>, 32> zoneRects{};
        std::array<std::array<float, 4>, 32> zoneStates{};
        int zoneCount = 0;
        std::array<int, 4> keyBits{};
    };

    void ensureFboSize(PingPongPair& pair, int w, int h);
    void destroyFboPair(PingPongPair& pair);
    void compile(juce::OpenGLContext& ctx, const std::string& source);
    void drawPass(
        juce::OpenGLContext& ctx,
        juce::OpenGLShaderProgram& prog,
        int w, int h,
        unsigned int texA, unsigned int texB,
        const FrameSnapshot& snap);

    mutable std::mutex stateMutex_;
    std::string userSource_;
    bool sourceDirty_ = false;
    bool resetRequested_ = false;
    core::scene::TranspiledMultipassProgram transpiled_;
    std::vector<core::scene::GlslCompileDiagnostic> lastDiagnostics_;

    core::VisualTelemetryFrame latestTele_{};
    std::array<float, 60> latestParams_{};
    std::vector<uint8_t> waveStaging_;
    float mouseX_ = 0.0f, mouseY_ = 0.0f;
    bool mouseDown_ = false;
    double beat_ = 0.0, bpm_ = 120.0;
    bool playing_ = false;
    bool keepDrawingOnResize_ = true;
    std::array<std::array<float, 4>, 32> zoneRects_{};
    std::array<std::array<float, 4>, 32> zoneStates_{};
    int zoneCount_ = 0;
    std::array<int, 4> keyBits_{};

    std::atomic<bool> glReady_{false};
    std::atomic<bool> hasValidProgram_{false};
    std::atomic<bool> usesBufferA_{false};
    std::atomic<bool> usesBufferB_{false};
    std::atomic<uint64_t> frameCounter_{0};
    std::atomic<float> sampleRate_{48000.0f};

    std::array<juce::Image, 2> channelImg_{};
    std::array<bool, 2> channelDirty_{false, false};
    unsigned int channelTex_[2] = {0, 0};

    unsigned int quadVao_ = 0;
    unsigned int quadVbo_ = 0;
    unsigned int waveTex_ = 0;
    unsigned int blackTex_ = 0;
    PingPongPair bufA_{};
    PingPongPair bufB_{};
    std::unique_ptr<juce::OpenGLShaderProgram> progA_;
    std::unique_ptr<juce::OpenGLShaderProgram> progB_;
    std::unique_ptr<juce::OpenGLShaderProgram> progImage_;
    std::unique_ptr<juce::OpenGLShaderProgram> progBlit_;
};

} // namespace plugit::runtime
