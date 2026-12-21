#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ShaderCache.h"
#include "plugit/runtime/ShaderPresets.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace plugit::runtime {

namespace {

bool isIdentChar(char c) noexcept
{
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool matchKeywordAt(std::string_view s, size_t pos, std::string_view kw) noexcept
{
    if (pos + kw.size() > s.size())
        return false;
    if (pos > 0 && isIdentChar(s[pos - 1]))
        return false;
    if (pos + kw.size() < s.size() && isIdentChar(s[pos + kw.size()]))
        return false;
    return s.substr(pos, kw.size()) == kw;
}

std::string stripGlslCommentsAndDirectives(std::string_view src)
{
    std::string out;
    out.reserve(src.size());
    bool atLineStart = true;
    for (size_t i = 0; i < src.size();) {
        const char c = src[i];
        const char next = (i + 1 < src.size()) ? src[i + 1] : '\0';
        if (c == '/' && next == '/') {
            while (i < src.size() && src[i] != '\n')
                ++i;
            continue;
        }
        if (c == '/' && next == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n')
                    out.push_back('\n');
                ++i;
            }
            if (i + 1 < src.size())
                i += 2;
            else
                i = src.size();
            out.push_back(' ');
            continue;
        }
        if (atLineStart && (c == ' ' || c == '\t')) {
            out.push_back(c);
            ++i;
            continue;
        }
        if (atLineStart && c == '#') {
            while (i < src.size()) {
                if (src[i] == '\\' && i + 1 < src.size() && src[i + 1] == '\n') {
                    i += 2;
                    continue;
                }
                if (src[i] == '\n')
                    break;
                ++i;
            }
            continue;
        }
        out.push_back(c);
        atLineStart = (c == '\n');
        ++i;
    }
    return out;
}

bool checkForHeaderSafety(std::string_view cond, double& outBoundEstimate, std::string& outReason)
{
    outBoundEstimate = 16.0;
    size_t nonWs = 0;
    while (nonWs < cond.size() && std::isspace(static_cast<unsigned char>(cond[nonWs])))
        ++nonWs;
    if (nonWs >= cond.size()) {
        outReason = "Unbounded for(;;) loop disallowed in custom fragment shader";
        return false;
    }

    double maxBound = 0.0;
    bool sawNumericBound = false;
    // Check numeric literals appearing in comparison bounds inside the condition clause.
    for (size_t i = 0; i < cond.size(); ++i) {
        const char c = cond[i];
        const bool isCmp = (c == '<' || c == '>')
            || (c == '!' && i + 1 < cond.size() && cond[i + 1] == '=');
        if (!isCmp)
            continue;
        size_t j = i + 1;
        if (j < cond.size() && cond[j] == '=')
            ++j;
        while (j < cond.size() && std::isspace(static_cast<unsigned char>(cond[j])))
            ++j;
        if (j < cond.size() && (cond[j] == '+' || cond[j] == '-'))
            ++j;
        if (j < cond.size() && (std::isdigit(static_cast<unsigned char>(cond[j])) || cond[j] == '.')) {
            size_t end = j;
            while (end < cond.size() && (std::isdigit(static_cast<unsigned char>(cond[end]))
                   || cond[end] == '.' || cond[end] == 'e' || cond[end] == 'E'
                   || ((cond[end] == '+' || cond[end] == '-') && end > j
                       && (cond[end - 1] == 'e' || cond[end - 1] == 'E'))))
                ++end;
            const std::string numStr(cond.substr(j, end - j));
            const double val = std::strtod(numStr.c_str(), nullptr);
            if (val > 128.0) {
                outReason = "Loop iteration count exceeds 128 safety limit in custom fragment shader";
                return false;
            }
            if (val > 0.0) {
                sawNumericBound = true;
                maxBound = std::max(maxBound, val);
            }
        }
    }
    outBoundEstimate = sawNumericBound ? std::max(1.0, maxBound) : 16.0;
    return true;
}

} // namespace

bool SceneGpuRenderer::validateFragmentShaderSafety(std::string_view glsl, std::string& outReason)
{
    outReason.clear();
    if (glsl.size() > 65536u) {
        outReason = "Fragment shader exceeds 64 KB safety limit";
        return false;
    }

    const std::string cleaned = stripGlslCommentsAndDirectives(glsl);
    std::vector<std::pair<int, double>> activeForLoops;
    int braceDepth = 0;

    for (size_t i = 0; i < cleaned.size(); ++i) {
        const char c = cleaned[i];
        if (c == '{') {
            ++braceDepth;
            continue;
        }
        if (c == '}') {
            if (braceDepth > 0)
                --braceDepth;
            while (!activeForLoops.empty() && activeForLoops.back().first > braceDepth)
                activeForLoops.pop_back();
            continue;
        }
        if (!isIdentChar(c))
            continue;

        if (matchKeywordAt(cleaned, i, "while") || matchKeywordAt(cleaned, i, "do")) {
            outReason = "Unbounded while/do loop disallowed in custom fragment shader";
            return false;
        }
        if (matchKeywordAt(cleaned, i, "for")) {
            size_t p = i + 3;
            while (p < cleaned.size() && std::isspace(static_cast<unsigned char>(cleaned[p])))
                ++p;
            if (p >= cleaned.size() || cleaned[p] != '(') {
                outReason = "Unbounded for(;;) loop disallowed in custom fragment shader";
                return false;
            }
            // Match balanced parentheses for the for(...) header
            int pDepth = 1;
            size_t q = p + 1;
            int semis = 0;
            size_t semi1 = std::string::npos;
            size_t semi2 = std::string::npos;
            while (q < cleaned.size() && pDepth > 0) {
                if (cleaned[q] == '(') ++pDepth;
                else if (cleaned[q] == ')') --pDepth;
                else if (cleaned[q] == ';' && pDepth == 1) {
                    if (semis == 0) semi1 = q;
                    else if (semis == 1) semi2 = q;
                    ++semis;
                }
                ++q;
            }
            if (pDepth != 0 || semi1 == std::string::npos || semi2 == std::string::npos) {
                outReason = "Unbounded for(;;) loop disallowed in custom fragment shader";
                return false;
            }
            const std::string_view cond(cleaned.data() + semi1 + 1, semi2 - (semi1 + 1));
            double boundEst = 16.0;
            if (!checkForHeaderSafety(cond, boundEst, outReason))
                return false;

            const int nextNesting = static_cast<int>(activeForLoops.size()) + 1;
            if (nextNesting > 3) {
                outReason = "Excessive nested loops (>3) in custom fragment shader";
                return false;
            }
            double nestedProduct = boundEst;
            for (const auto& parentLoop : activeForLoops)
                nestedProduct *= parentLoop.second;
            if (nestedProduct > 192.0) {
                outReason = "Nested loop product exceeds 192 safety limit in custom fragment shader";
                return false;
            }
            // Peek ahead for '{' so we pop this loop when its body closes.
            size_t body = q;
            while (body < cleaned.size() && std::isspace(static_cast<unsigned char>(cleaned[body])))
                ++body;
            if (body < cleaned.size() && cleaned[body] == '{')
                activeForLoops.emplace_back(braceDepth + 1, boundEst);
            i = q - 1;
        }
    }
    return true;
}

SceneGpuRenderer::SceneGpuRenderer(PlugitAudioProcessor& processor)
    : processor_(processor)
{
    glContext_.setOpenGLVersionRequired(juce::OpenGLContext::openGL3_2);
    glContext_.setRenderer(this);
    glContext_.setContinuousRepainting(false);
    // Keep component painting strictly disabled so JUCE's OpenGL thread NEVER acquires
    // MessageManagerLock (prevents Windows/DAW close deadlocks in Ableton Live).
    glContext_.setComponentPaintingEnabled(false);
}

SceneGpuRenderer::~SceneGpuRenderer()
{
    detach();
}

void SceneGpuRenderer::updateViewportSize(int width, int height, float scale) noexcept
{
    viewportW_.store(std::max(1, width), std::memory_order_relaxed);
    viewportH_.store(std::max(1, height), std::memory_order_relaxed);
    renderScale_.store(std::clamp(scale, 0.5f, 4.0f), std::memory_order_relaxed);
}

void SceneGpuRenderer::attachIfReady(juce::Component& target)
{
    if (attached_ || !target.isShowing() || target.getPeer() == nullptr)
        return;
    const float scale = static_cast<float>(target.getPeer()->getPlatformScaleFactor());
    updateViewportSize(target.getWidth(), target.getHeight(), scale);
    shuttingDown_.store(false, std::memory_order_release);
    glContext_.attachTo(target);
    attached_ = true;
}

void SceneGpuRenderer::detach()
{
    shuttingDown_.store(true, std::memory_order_release);
    if (attached_) {
        glContext_.detach();
        attached_ = false;
    }
    overlayUploadedOnce_.store(false, std::memory_order_release);
    failedInsetKeys_.clear();
    activeProgramIsCustom_ = false;
    slowCustomFrameStreak_ = 0;
}

void SceneGpuRenderer::uploadUiOverlay(const juce::Image& image)
{
    if (!image.isValid() || image.getWidth() <= 0 || image.getHeight() <= 0)
        return;

    const int w = image.getWidth();
    const int h = image.getHeight();
    const size_t needed = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    if (overlayCpuScratch_.size() != needed)
        overlayCpuScratch_.resize(needed);
    {
        const juce::Image::BitmapData bd(image, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < h; ++y) {
            const int srcY = h - 1 - y; // Flip top-down JUCE image to bottom-up OpenGL UV
            const auto* srcLine = bd.getLinePointer(srcY);
            uint8_t* dst = overlayCpuScratch_.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
            for (int x = 0; x < w; ++x) {
                const auto* px = reinterpret_cast<const juce::PixelARGB*>(srcLine + x * bd.pixelStride);
                dst[x * 4 + 0] = px->getRed();
                dst[x * 4 + 1] = px->getGreen();
                dst[x * 4 + 2] = px->getBlue();
                dst[x * 4 + 3] = px->getAlpha();
            }
        }
    }
    std::lock_guard<std::mutex> lock(overlayMutex_);
    overlayStagingRgba_.swap(overlayCpuScratch_);
    overlayStagingW_ = w;
    overlayStagingH_ = h;
    overlayDirty_ = true;
    overlayUploadedOnce_.store(true, std::memory_order_release);
}

bool SceneGpuRenderer::hasOverlayPixelsForTest() const
{
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(overlayMutex_));
    const size_t expected = static_cast<size_t>(overlayStagingW_) * static_cast<size_t>(overlayStagingH_) * 4u;
    return overlayStagingW_ > 0 && overlayStagingH_ > 0
        && (overlayStagingRgba_.size() == expected || overlayUploadedOnce_.load(std::memory_order_acquire));
}

const char* SceneGpuRenderer::defaultShaderIdForSkin(model::SceneSkinPreset skin) noexcept
{
    switch (skin) {
    case model::SceneSkinPreset::Rhythm808Analog: return "808_heat";
    case model::SceneSkinPreset::NacrePearl:      return "nacre_pearl";
    case model::SceneSkinPreset::GlassLight:      return "frost_crystal_glass";
    case model::SceneSkinPreset::RadioDeepNavy:   return "aurora_ribbon";
    case model::SceneSkinPreset::ObsidianCyan:
    default:                                      return "obsidian_grid";
    }
}

void SceneGpuRenderer::updateParamUniforms(const std::array<float, 8>& paramValues) noexcept
{
    for (size_t i = 0; i < 8; ++i)
        paramUniforms_[i].store(paramValues[i], std::memory_order_relaxed);
}

void SceneGpuRenderer::updateShaderConfig(
    const std::string& presetId, const std::string& customGlsl,
    uint32_t accentArgb, float xyX, float xyY,
    model::SceneSkinPreset skin)
{
    accentArgb_.store(accentArgb, std::memory_order_relaxed);
    xyX_.store(xyX, std::memory_order_relaxed);
    xyY_.store(xyY, std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock(shaderMutex_);
    if (desiredPresetId_ != presetId || desiredCustomGlsl_ != customGlsl || desiredSkin_ != skin) {
        desiredPresetId_ = presetId;
        desiredCustomGlsl_ = customGlsl;
        desiredSkin_ = skin;
        shaderDirty_ = true;
        customShaderCircuitBroken_ = false;
        circuitBrokenShaderKey_.clear();

        const bool isMp = (presetId == "custom")
            && (customGlsl.find("mainImage") != std::string::npos
                || customGlsl.find("#pass") != std::string::npos
                || customGlsl.find("@buffer") != std::string::npos
                || customGlsl.find("iWave") != std::string::npos
                || customGlsl.find("iBufferA") != std::string::npos);
        useMultipass_.store(isMp, std::memory_order_release);
        if (isMp)
            multipassFbo_.setSource(customGlsl);
    }
}

void SceneGpuRenderer::updateTelemetry(const core::VisualTelemetryFrame& frame, bool triggerGlRepaint)
{
    rms_.store(0.5f * (frame.rmsL + frame.rmsR), std::memory_order_relaxed);
    peak_.store(std::max(frame.peakL, frame.peakR), std::memory_order_relaxed);
    timeSec_.store(static_cast<float>(frame.elapsedSeconds), std::memory_order_relaxed);
    for (size_t i = 0; i < 32; ++i)
        spec_[i].store(0.5f * (frame.spectrumBins[i * 2] + frame.spectrumBins[i * 2 + 1]), std::memory_order_relaxed);
    if (useMultipass_.load(std::memory_order_acquire)) {
        std::array<float, 60> params{};
        for (size_t i = 0; i < 60; ++i) {
            const float v = processor_.getSlotNormalizedValue(static_cast<int32_t>(i));
            params[i] = (v >= 0.0f) ? v : 0.5f;
        }
        float mx = 0.5f, my = 0.5f;
        bool mDown = false;
        if (auto bank = processor_.spatialAudioEngine().inputBank()) {
            mx = bank->mouseX();
            my = bank->mouseY();
            mDown = (bank->mouseDown() >= 0.5f);
        }
        multipassFbo_.setSampleRate(static_cast<float>(processor_.currentSampleRateHz()));
        multipassFbo_.updateAudioAndParams(
            frame, params, mx, my, mDown,
            processor_.liveBeat(), processor_.liveBpm(), processor_.livePlaying());

        const auto& zones = processor_.liveSceneRuntime().zones().zones();
        std::array<std::array<float, 4>, 32> zRects{};
        std::array<std::array<float, 4>, 32> zStates{};
        const int zCount = static_cast<int>(std::min<size_t>(zones.size(), 32u));
        for (int zi = 0; zi < zCount; ++zi) {
            const auto& z = zones[static_cast<size_t>(zi)];
            zRects[static_cast<size_t>(zi)] = {z.x, z.y, z.w, z.h};
            zStates[static_cast<size_t>(zi)] = {z.normValue, z.hovered ? 1.0f : 0.0f, z.pressed ? 1.0f : 0.0f, z.normValueY};
        }
        std::array<int, 4> kBits{};
        if (auto bank = processor_.spatialAudioEngine().inputBank()) {
            for (int code = 0; code < 128; ++code) {
                if (bank->isKeyDown(static_cast<uint8_t>(code)))
                    kBits[static_cast<size_t>(code >> 5)] |= (1 << (code & 31));
            }
        }
        multipassFbo_.setZonesAndKeys(zRects, zStates, zCount, kBits);
    }
    if (attached_ && triggerGlRepaint)
        glContext_.triggerRepaint();
}

std::string SceneGpuRenderer::lastCompileError() const
{
    std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(shaderMutex_));
    return lastError_;
}

std::vector<core::scene::GlslCompileDiagnostic> SceneGpuRenderer::lastMultipassDiagnostics() const
{
    return multipassFbo_.lastDiagnostics();
}

void SceneGpuRenderer::updateGpuInsets(std::vector<GpuInsetDescriptor> insets)
{
    std::lock_guard<std::mutex> lock(insetMutex_);
    gpuInsets_ = std::move(insets);
}

size_t SceneGpuRenderer::activeGpuInsetCountForTest() const
{
    std::lock_guard<std::mutex> lock(insetMutex_);
    return gpuInsets_.size();
}

std::vector<GpuInsetDescriptor> SceneGpuRenderer::gpuInsetsForTest() const
{
    std::lock_guard<std::mutex> lock(insetMutex_);
    return gpuInsets_;
}

void SceneGpuRenderer::newOpenGLContextCreated()
{
    glContext_.setSwapInterval(1);

    static constexpr float kQuadVerts[8] = { -1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f };
    if (juce::gl::glGenVertexArrays != nullptr)
        juce::gl::glGenVertexArrays(1, &quadVao_);
    if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(quadVao_);

    glContext_.extensions.glGenBuffers(1, &vbo_);
    glContext_.extensions.glBindBuffer(juce::gl::GL_ARRAY_BUFFER, vbo_);
    glContext_.extensions.glBufferData(juce::gl::GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, juce::gl::GL_STATIC_DRAW);
    glContext_.extensions.glEnableVertexAttribArray(0);
    glContext_.extensions.glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    glContext_.extensions.glDisableVertexAttribArray(0);

    if (juce::gl::glGenVertexArrays != nullptr)
        juce::gl::glGenVertexArrays(1, &overlayVao_);
    if (overlayVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(overlayVao_);
    glContext_.extensions.glGenBuffers(1, &overlayVbo_);
    glContext_.extensions.glBindBuffer(juce::gl::GL_ARRAY_BUFFER, overlayVbo_);
    glContext_.extensions.glBufferData(juce::gl::GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, juce::gl::GL_STATIC_DRAW);
    glContext_.extensions.glEnableVertexAttribArray(0);
    glContext_.extensions.glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    if (juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(0);

    static constexpr const char* kOverlayVert =
        "#version 330 core\n"
        "layout(location=0) in vec2 aPos;\n"
        "out vec2 vUv;\n"
        "void main() { vUv = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
    static constexpr const char* kOverlayFrag =
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 fragColor;\n"
        "uniform sampler2D uOverlayTex;\n"
        "void main() { fragColor = texture(uOverlayTex, vUv); }\n";
    overlayProg_ = std::make_unique<juce::OpenGLShaderProgram>(glContext_);
    if (!overlayProg_->addVertexShader(kOverlayVert) || !overlayProg_->addFragmentShader(kOverlayFrag) || !overlayProg_->link())
        overlayProg_.reset();

    juce::gl::glGenTextures(1, &overlayTex_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, overlayTex_);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
    overlayTexW_ = overlayTexH_ = 0;
    {
        std::lock_guard<std::mutex> lock(overlayMutex_);
        if (!overlayStagingRgba_.empty() && overlayStagingW_ > 0 && overlayStagingH_ > 0)
            overlayDirty_ = true;
    }

    multipassFbo_.initialize(glContext_);
    gl3dEngine_.initialize(glContext_);
    std::lock_guard<std::mutex> lock(shaderMutex_);
    shaderDirty_ = true;
}

void SceneGpuRenderer::openGLContextClosing()
{
    insetPrograms_.clear();
    failedInsetKeys_.clear();
    activeProgramIsCustom_ = false;
    slowCustomFrameStreak_ = 0;
    overlayUploadedOnce_.store(false, std::memory_order_release);
    gl3dEngine_.release(glContext_);
    multipassFbo_.release(glContext_);
    posAttr_.reset();
    uRes_.reset(); uTime_.reset(); uRms_.reset(); uPeak_.reset(); uAccent_.reset(); uXy_.reset(); uSpec_.reset();
    for (auto& up : uParams_) up.reset();
    program_.reset();
    overlayProg_.reset();
    if (vbo_ != 0) { glContext_.extensions.glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (quadVao_ != 0 && juce::gl::glDeleteVertexArrays != nullptr) {
        juce::gl::glDeleteVertexArrays(1, &quadVao_);
        quadVao_ = 0;
    }
    if (overlayVbo_ != 0) { glContext_.extensions.glDeleteBuffers(1, &overlayVbo_); overlayVbo_ = 0; }
    if (overlayVao_ != 0 && juce::gl::glDeleteVertexArrays != nullptr) {
        juce::gl::glDeleteVertexArrays(1, &overlayVao_);
        overlayVao_ = 0;
    }
    if (overlayTex_ != 0) { juce::gl::glDeleteTextures(1, &overlayTex_); overlayTex_ = 0; }
    overlayTexW_ = overlayTexH_ = 0;
}

void SceneGpuRenderer::rebuildShader(
    const std::string& presetId,
    const std::string& customGlsl,
    model::SceneSkinPreset skin,
    bool forceFallbackDefault)
{
    auto pickSkinDefaultFrag = [skin]() -> std::string {
        if (const auto* def = ShaderPresets::find(defaultShaderIdForSkin(skin)))
            return def->fragmentSource;
        return ShaderPresets::catalog().front().fragmentSource;
    };

    std::string fragSrc;
    std::string safetyErr;
    bool tryingCustom = false;
    const bool useGlassFrost = (skin == model::SceneSkinPreset::GlassLight)
        && (presetId.empty() || presetId == "minimal_matte"
            || (presetId == "custom" && customGlsl.empty()));
    if (forceFallbackDefault) {
        fragSrc = pickSkinDefaultFrag();
    } else if (presetId == "custom" && !customGlsl.empty()) {
        if (validateFragmentShaderSafety(customGlsl, safetyErr)) {
            fragSrc = customGlsl;
            tryingCustom = true;
        } else {
            fragSrc = pickSkinDefaultFrag();
        }
    } else if (useGlassFrost) {
        if (const auto* frost = ShaderPresets::find("frost_crystal_glass"))
            fragSrc = frost->fragmentSource;
        else
            fragSrc = ShaderPresets::catalog().front().fragmentSource;
    } else if (presetId != "custom") {
        if (const auto* p = ShaderPresets::find(presetId))
            fragSrc = p->fragmentSource;
        else
            fragSrc = pickSkinDefaultFrag();
    } else {
        fragSrc = pickSkinDefaultFrag();
    }

    const std::string vertSrc = ShaderPresets::sharedVertexShader();
    auto safeGlStr = [](GLenum name) -> std::string {
        const auto* s = juce::gl::glGetString(name);
        return s ? reinterpret_cast<const char*>(s) : "unknown";
    };
    const std::string glVendor = safeGlStr(juce::gl::GL_VENDOR);
    const std::string glRenderer = safeGlStr(juce::gl::GL_RENDERER);
    const std::string glVersion = safeGlStr(juce::gl::GL_VERSION);
    const ShaderCache diskCache;

    auto compileCandidate = [&](const std::string& fSrc, std::string& outCompileErr) -> std::unique_ptr<juce::OpenGLShaderProgram> {
        const std::string cacheKey = ShaderCache::computeKey(vertSrc, fSrc, glVendor, glRenderer, glVersion);
        auto p = std::make_unique<juce::OpenGLShaderProgram>(glContext_);
        bool loadedFromBinary = false;
        {
            uint32_t binFmt = 0;
            std::vector<uint8_t> binBytes;
            if (diskCache.tryLoad(cacheKey, binFmt, binBytes) && !binBytes.empty()) {
                const auto pid = p->getProgramID();
                if (pid != 0 && juce::gl::glProgramBinary != nullptr) {
                    juce::gl::glProgramBinary(pid, static_cast<GLenum>(binFmt),
                                              binBytes.data(), static_cast<GLsizei>(binBytes.size()));
                    GLint linkOk = 0;
                    glContext_.extensions.glGetProgramiv(pid, juce::gl::GL_LINK_STATUS, &linkOk);
                    loadedFromBinary = (linkOk == juce::gl::GL_TRUE);
                }
            }
        }
        if (!loadedFromBinary) {
            if (!p->addVertexShader(vertSrc) || !p->addFragmentShader(fSrc) || !p->link()) {
                outCompileErr = p->getLastError().toStdString();
                return nullptr;
            }
            const auto pid = p->getProgramID();
            if (pid != 0 && juce::gl::glGetProgramBinary != nullptr) {
                GLint binLen = 0;
                glContext_.extensions.glGetProgramiv(pid, juce::gl::GL_PROGRAM_BINARY_LENGTH, &binLen);
                if (binLen > 0 && binLen < 16 * 1024 * 1024) {
                    std::vector<uint8_t> binBytes(static_cast<size_t>(binLen));
                    GLsizei outLen = 0;
                    GLenum outFmt = 0;
                    juce::gl::glGetProgramBinary(pid, binLen, &outLen, &outFmt, binBytes.data());
                    if (outLen > 0)
                        diskCache.store(cacheKey, static_cast<uint32_t>(outFmt), binBytes.data(), static_cast<size_t>(outLen));
                }
            }
        }
        return p;
    };

    std::string compileErr;
    auto prog = compileCandidate(fragSrc, compileErr);
    bool fellBackToDefault = false;
    if (!prog && tryingCustom) {
        std::string fbErr;
        prog = compileCandidate(pickSkinDefaultFrag(), fbErr);
        fellBackToDefault = (prog != nullptr);
    }
    if (!prog) {
        std::lock_guard<std::mutex> lock(shaderMutex_);
        lastError_ = safetyErr.empty() ? compileErr : (safetyErr + " | " + compileErr);
        activeProgramIsCustom_ = false;
        slowCustomFrameStreak_ = 0;
        return;
    }

    {
        std::lock_guard<std::mutex> lock(shaderMutex_);
        if (!forceFallbackDefault)
            lastError_ = !safetyErr.empty() ? safetyErr : compileErr;
    }
    activeProgramIsCustom_ = tryingCustom && !fellBackToDefault;
    slowCustomFrameStreak_ = 0;
    posAttr_.reset();
    uRes_.reset(); uTime_.reset(); uRms_.reset(); uPeak_.reset(); uAccent_.reset(); uXy_.reset(); uSpec_.reset();
    for (auto& up : uParams_) up.reset();
    program_ = std::move(prog);
    posAttr_ = std::make_unique<juce::OpenGLShaderProgram::Attribute>(*program_, "position");
    uRes_    = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_resolution");
    uTime_   = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_time");
    uRms_    = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_rms");
    uPeak_   = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_peak");
    uAccent_ = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_accent");
    uXy_     = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_xy");
    uSpec_   = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, "u_spectrum");
    static constexpr const char* kParamNames[8] = {
        "u_param0", "u_param1", "u_param2", "u_param3",
        "u_param4", "u_param5", "u_param6", "u_param7"
    };
    for (size_t i = 0; i < 8; ++i)
        uParams_[i] = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*program_, kParamNames[i]);
}

bool SceneGpuRenderer::renderPresetShader(int w, int h)
{
    bool needRebuild = false;
    bool circuitBroken = false;
    std::string localPresetId;
    std::string localCustomGlsl;
    model::SceneSkinPreset localSkin = model::SceneSkinPreset::ObsidianCyan;
    {
        std::lock_guard<std::mutex> lock(shaderMutex_);
        if (shaderDirty_) {
            needRebuild = true;
            shaderDirty_ = false;
            localPresetId = desiredPresetId_;
            localCustomGlsl = desiredCustomGlsl_;
            localSkin = desiredSkin_;
            circuitBroken = customShaderCircuitBroken_;
            failedInsetKeys_.clear();
        }
    }
    if (needRebuild)
        rebuildShader(localPresetId, localCustomGlsl, localSkin, circuitBroken);

    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, glContext_.getFrameBufferID());
    juce::gl::glViewport(0, 0, w, h);
    juce::OpenGLHelpers::clear(juce::Colour(0xff0b1016));
    if (!program_ || !posAttr_ || vbo_ == 0)
        return needRebuild;

    program_->use();
    if (uRes_)  uRes_->set(static_cast<float>(w), static_cast<float>(h));
    if (uTime_) uTime_->set(timeSec_.load(std::memory_order_relaxed));
    if (uRms_)  uRms_->set(rms_.load(std::memory_order_relaxed));
    if (uPeak_) uPeak_->set(peak_.load(std::memory_order_relaxed));
    if (uXy_)   uXy_->set(xyX_.load(std::memory_order_relaxed), xyY_.load(std::memory_order_relaxed));
    if (uAccent_) {
        const juce::Colour ac(accentArgb_.load(std::memory_order_relaxed));
        uAccent_->set(ac.getFloatRed(), ac.getFloatGreen(), ac.getFloatBlue());
    }
    if (uSpec_) {
        float bins[32]{};
        for (size_t i = 0; i < 32; ++i) bins[i] = spec_[i].load(std::memory_order_relaxed);
        uSpec_->set(bins, 32);
    }
    for (size_t i = 0; i < 8; ++i) {
        if (uParams_[i])
            uParams_[i]->set(paramUniforms_[i].load(std::memory_order_relaxed));
    }

    if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(quadVao_);
    glContext_.extensions.glBindBuffer(juce::gl::GL_ARRAY_BUFFER, vbo_);
    glContext_.extensions.glVertexAttribPointer(posAttr_->attributeID, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    glContext_.extensions.glEnableVertexAttribArray(posAttr_->attributeID);
    juce::gl::glDrawArrays(juce::gl::GL_TRIANGLE_STRIP, 0, 4);
    glContext_.extensions.glDisableVertexAttribArray(posAttr_->attributeID);
    if (juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(0);
    juce::gl::glUseProgram(0);
    return needRebuild;
}

void SceneGpuRenderer::compositeUiOverlay(int w, int h)
{
    if (!overlayProg_ || overlayTex_ == 0)
        return;

    int upW = 0, upH = 0;
    bool hasUpload = false;
    {
        std::lock_guard<std::mutex> lock(overlayMutex_);
        if (overlayDirty_ && !overlayStagingRgba_.empty()) {
            overlayUploadScratch_.swap(overlayStagingRgba_);
            upW = overlayStagingW_;
            upH = overlayStagingH_;
            overlayDirty_ = false;
            hasUpload = true;
        }
    }

    juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, overlayTex_);
    if (hasUpload && upW > 0 && upH > 0 && !overlayUploadScratch_.empty()) {
        juce::gl::glPixelStorei(juce::gl::GL_UNPACK_ALIGNMENT, 1);
        if (upW != overlayTexW_ || upH != overlayTexH_) {
            juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8, upW, upH, 0,
                                   juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, overlayUploadScratch_.data());
            overlayTexW_ = upW;
            overlayTexH_ = upH;
        } else {
            juce::gl::glTexSubImage2D(juce::gl::GL_TEXTURE_2D, 0, 0, 0, upW, upH,
                                      juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, overlayUploadScratch_.data());
        }
    }

    if (overlayTexW_ <= 0 || overlayTexH_ <= 0) {
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
        return;
    }

    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, glContext_.getFrameBufferID());
    juce::gl::glViewport(0, 0, w, h);
    juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
    juce::gl::glDisable(juce::gl::GL_CULL_FACE);
    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);
    juce::gl::glEnable(juce::gl::GL_BLEND);
    juce::gl::glBlendFunc(juce::gl::GL_ONE, juce::gl::GL_ONE_MINUS_SRC_ALPHA);

    overlayProg_->use();
    overlayProg_->setUniform("uOverlayTex", 0);
    if (overlayVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(overlayVao_);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, overlayVbo_);
    glContext_.extensions.glEnableVertexAttribArray(0);
    glContext_.extensions.glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    juce::gl::glDrawArrays(juce::gl::GL_TRIANGLE_STRIP, 0, 4);
    glContext_.extensions.glDisableVertexAttribArray(0);
    if (juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(0);
    juce::gl::glDisable(juce::gl::GL_BLEND);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
    juce::gl::glUseProgram(0);
}

SceneGpuRenderer::CachedInsetProgram* SceneGpuRenderer::resolveInsetProgram(
    const GpuInsetDescriptor& ins,
    model::SceneSkinPreset fallbackSkin)
{
    std::string fragSrc;
    std::string safetyErr;
    if (!ins.customGlsl.empty()) {
        if (validateFragmentShaderSafety(ins.customGlsl, safetyErr)) {
            fragSrc = ins.customGlsl;
        } else {
            std::lock_guard<std::mutex> lock(shaderMutex_);
            lastError_ = safetyErr;
        }
    } else if (!ins.presetId.empty() && ins.presetId != "custom") {
        if (const auto* p = ShaderPresets::find(ins.presetId))
            fragSrc = p->fragmentSource;
    }
    if (fragSrc.empty()) {
        if (const auto* def = ShaderPresets::find(defaultShaderIdForSkin(fallbackSkin)))
            fragSrc = def->fragmentSource;
        else
            fragSrc = ShaderPresets::catalog().front().fragmentSource;
    }

    auto safeGlStr = [](GLenum name) -> std::string {
        const auto* s = juce::gl::glGetString(name);
        return s ? reinterpret_cast<const char*>(s) : "unknown";
    };
    const std::string glVendor = safeGlStr(juce::gl::GL_VENDOR);
    const std::string glRenderer = safeGlStr(juce::gl::GL_RENDERER);
    const std::string glVersion = safeGlStr(juce::gl::GL_VERSION);
    const std::string vertSrc = ShaderPresets::sharedVertexShader();
    std::string key = ShaderCache::computeKey(vertSrc, fragSrc, glVendor, glRenderer, glVersion);

    if (failedInsetKeys_.contains(key)) {
        const auto* def = ShaderPresets::find(defaultShaderIdForSkin(fallbackSkin));
        fragSrc = def ? def->fragmentSource : ShaderPresets::catalog().front().fragmentSource;
        key = ShaderCache::computeKey(vertSrc, fragSrc, glVendor, glRenderer, glVersion);
    }

    if (const auto it = insetPrograms_.find(key); it != insetPrograms_.end())
        return it->second.get();

    auto prog = std::make_unique<juce::OpenGLShaderProgram>(glContext_);
    const ShaderCache diskCache;
    bool loadedFromBinary = false;
    {
        uint32_t binFmt = 0;
        std::vector<uint8_t> binBytes;
        if (diskCache.tryLoad(key, binFmt, binBytes) && !binBytes.empty()) {
            const auto pid = prog->getProgramID();
            if (pid != 0 && juce::gl::glProgramBinary != nullptr) {
                juce::gl::glProgramBinary(pid, static_cast<GLenum>(binFmt),
                                          binBytes.data(), static_cast<GLsizei>(binBytes.size()));
                GLint linkOk = 0;
                glContext_.extensions.glGetProgramiv(pid, juce::gl::GL_LINK_STATUS, &linkOk);
                loadedFromBinary = (linkOk == juce::gl::GL_TRUE);
            }
        }
    }
    if (!loadedFromBinary) {
        if (!prog->addVertexShader(vertSrc) || !prog->addFragmentShader(fragSrc) || !prog->link()) {
            const std::string compileErr = prog->getLastError().toStdString();
            failedInsetKeys_.insert(key);
            {
                std::lock_guard<std::mutex> lock(shaderMutex_);
                lastError_ = safetyErr.empty() ? compileErr : (safetyErr + " | " + compileErr);
            }
            if (!ins.customGlsl.empty()) {
                GpuInsetDescriptor fallbackIns = ins;
                fallbackIns.customGlsl.clear();
                fallbackIns.presetId = defaultShaderIdForSkin(fallbackSkin);
                return resolveInsetProgram(fallbackIns, fallbackSkin);
            }
            return nullptr;
        }
        const auto pid = prog->getProgramID();
        if (pid != 0 && juce::gl::glGetProgramBinary != nullptr) {
            GLint binLen = 0;
            glContext_.extensions.glGetProgramiv(pid, juce::gl::GL_PROGRAM_BINARY_LENGTH, &binLen);
            if (binLen > 0 && binLen < 16 * 1024 * 1024) {
                std::vector<uint8_t> binBytes(static_cast<size_t>(binLen));
                GLsizei outLen = 0;
                GLenum outFmt = 0;
                juce::gl::glGetProgramBinary(pid, binLen, &outLen, &outFmt, binBytes.data());
                if (outLen > 0)
                    diskCache.store(key, static_cast<uint32_t>(outFmt), binBytes.data(), static_cast<size_t>(outLen));
            }
        }
    }

    auto entry = std::make_unique<CachedInsetProgram>();
    entry->prog = std::move(prog);
    entry->posAttr = std::make_unique<juce::OpenGLShaderProgram::Attribute>(*entry->prog, "position");
    entry->uRes    = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_resolution");
    entry->uTime   = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_time");
    entry->uRms    = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_rms");
    entry->uPeak   = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_peak");
    entry->uAccent = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_accent");
    entry->uXy     = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_xy");
    entry->uMouse  = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_mouse");
    entry->uSpec   = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, "u_spectrum");
    static constexpr const char* kParamNames[8] = {
        "u_param0", "u_param1", "u_param2", "u_param3",
        "u_param4", "u_param5", "u_param6", "u_param7"
    };
    for (size_t i = 0; i < 8; ++i)
        entry->uParams[i] = std::make_unique<juce::OpenGLShaderProgram::Uniform>(*entry->prog, kParamNames[i]);

    if (insetPrograms_.size() >= 16)
        insetPrograms_.clear();
    auto* rawPtr = entry.get();
    insetPrograms_[key] = std::move(entry);
    return rawPtr;
}

void SceneGpuRenderer::renderGpuInsets(
    const std::vector<GpuInsetDescriptor>& insets,
    int fullW,
    int fullH,
    model::SceneSkinPreset fallbackSkin)
{
    if (insets.empty() || fullW <= 0 || fullH <= 0)
        return;

    float specBins[32]{};
    for (size_t i = 0; i < 32; ++i)
        specBins[i] = spec_[i].load(std::memory_order_relaxed);
    const float tSec = timeSec_.load(std::memory_order_relaxed);
    const float rmsV = rms_.load(std::memory_order_relaxed);
    const float peakV = peak_.load(std::memory_order_relaxed);

    for (const auto& ins : insets) {
        const int gx = std::clamp(static_cast<int>(std::floor(ins.normX * static_cast<float>(fullW))), 0, fullW);
        const int gw = std::clamp(static_cast<int>(std::ceil(ins.normW * static_cast<float>(fullW))), 0, fullW - gx);
        const int topPx = static_cast<int>(std::floor(ins.normY * static_cast<float>(fullH)));
        const int gh = std::clamp(static_cast<int>(std::ceil(ins.normH * static_cast<float>(fullH))), 0, fullH);
        const int gy = std::clamp(fullH - (topPx + gh), 0, fullH);
        const int clampedGh = std::min(gh, fullH - gy);
        if (gw < 2 || clampedGh < 2)
            continue;

        if (ins.kind == GpuInsetKind::Scene3D) {
            if (gl3dEngine_.isInitialized() && processor_.liveSceneRuntime().has3DContent()
                && processor_.liveSceneRuntime().copy3DRenderSnapshot(glSnapshot_))
            {
                gl3dEngine_.renderPacketToRect(glContext_, glSnapshot_.packet, gx, gy, gw, clampedGh);
            }
            continue;
        }
        if (ins.kind == GpuInsetKind::ScriptView3D) {
            if (gl3dEngine_.isInitialized() && ins.script3DPacket.has_value()
                && !ins.script3DPacket->objects.empty())
            {
                gl3dEngine_.renderPacketToRect(glContext_, *ins.script3DPacket, gx, gy, gw, clampedGh);
            }
            continue;
        }

        CachedInsetProgram* cp = resolveInsetProgram(ins, fallbackSkin);
        if (!cp || !cp->prog || !cp->posAttr || vbo_ == 0)
            continue;

        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, glContext_.getFrameBufferID());
        juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
        juce::gl::glDisable(juce::gl::GL_CULL_FACE);
        juce::gl::glDisable(juce::gl::GL_BLEND);
        juce::gl::glEnable(juce::gl::GL_SCISSOR_TEST);
        juce::gl::glScissor(gx, gy, gw, clampedGh);
        juce::gl::glViewport(gx, gy, gw, clampedGh);

        cp->prog->use();
        if (cp->uRes)  cp->uRes->set(static_cast<float>(gw), static_cast<float>(clampedGh));
        if (cp->uTime) cp->uTime->set(tSec);
        if (cp->uRms)  cp->uRms->set(rmsV);
        if (cp->uPeak) cp->uPeak->set(peakV);
        if (cp->uXy)   cp->uXy->set(ins.mouseNormX, ins.mouseNormY);
        if (cp->uMouse) {
            cp->uMouse->set(
                ins.mouseNormX * static_cast<float>(gw),
                (1.0f - ins.mouseNormY) * static_cast<float>(clampedGh),
                ins.mouseDown ? 1.0f : 0.0f,
                ins.mouseHover ? 1.0f : 0.0f);
        }
        if (cp->uAccent) {
            const juce::Colour ac(ins.accentArgb);
            cp->uAccent->set(ac.getFloatRed(), ac.getFloatGreen(), ac.getFloatBlue());
        }
        if (cp->uSpec)
            cp->uSpec->set(specBins, 32);
        for (size_t i = 0; i < 8; ++i) {
            if (cp->uParams[i])
                cp->uParams[i]->set(paramUniforms_[i].load(std::memory_order_relaxed));
        }

        if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
            juce::gl::glBindVertexArray(quadVao_);
        glContext_.extensions.glBindBuffer(juce::gl::GL_ARRAY_BUFFER, vbo_);
        glContext_.extensions.glVertexAttribPointer(cp->posAttr->attributeID, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
        glContext_.extensions.glEnableVertexAttribArray(cp->posAttr->attributeID);
        juce::gl::glDrawArrays(juce::gl::GL_TRIANGLE_STRIP, 0, 4);
        glContext_.extensions.glDisableVertexAttribArray(cp->posAttr->attributeID);
        if (juce::gl::glBindVertexArray != nullptr)
            juce::gl::glBindVertexArray(0);
    }

    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);
    juce::gl::glViewport(0, 0, fullW, fullH);
    juce::gl::glUseProgram(0);
}

void SceneGpuRenderer::renderOpenGL()
{
    if (shuttingDown_.load(std::memory_order_acquire))
        return;

    const float scale = static_cast<float>(glContext_.getRenderingScale());
    const int w = std::max(1, static_cast<int>(std::lround(static_cast<float>(viewportW_.load(std::memory_order_relaxed)) * scale)));
    const int h = std::max(1, static_cast<int>(std::lround(static_cast<float>(viewportH_.load(std::memory_order_relaxed)) * scale)));

    std::vector<GpuInsetDescriptor> localInsets;
    {
        std::lock_guard<std::mutex> lock(insetMutex_);
        localInsets = gpuInsets_;
    }
    const bool hasScene3DInset = std::any_of(localInsets.begin(), localInsets.end(), [](const GpuInsetDescriptor& d) {
        return d.kind == GpuInsetKind::Scene3D;
    });

    bool drewBackdrop = false;
    bool justRebuilt = false;
    const auto glT0 = std::chrono::steady_clock::now();
    if (!hasScene3DInset && processor_.liveSceneRuntime().has3DContent() && gl3dEngine_.isInitialized()) {
        if (processor_.liveSceneRuntime().copy3DRenderSnapshot(glSnapshot_)) {
            gl3dEngine_.renderPacket(glContext_, glSnapshot_.packet, w, h);
            drewBackdrop = true;
        }
    }
    if (!drewBackdrop && useMultipass_.load(std::memory_order_acquire) && multipassFbo_.isInitialized()) {
        multipassFbo_.renderFrame(glContext_, w, h);
        if (multipassFbo_.hasValidProgram())
            drewBackdrop = true;
    }
    if (!drewBackdrop)
        justRebuilt = renderPresetShader(w, h);

    model::SceneSkinPreset localSkin = model::SceneSkinPreset::ObsidianCyan;
    {
        std::lock_guard<std::mutex> lock(shaderMutex_);
        localSkin = desiredSkin_;
    }

    if (!localInsets.empty())
        renderGpuInsets(localInsets, w, h, localSkin);

    const double drawMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - glT0).count();
    if (!justRebuilt && (activeProgramIsCustom_ || useMultipass_.load(std::memory_order_acquire))) {
        if (drawMs > 100.0) {
            if (++slowCustomFrameStreak_ >= 2) {
                slowCustomFrameStreak_ = 0;
                activeProgramIsCustom_ = false;
                useMultipass_.store(false, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lock(shaderMutex_);
                    customShaderCircuitBroken_ = true;
                    circuitBrokenShaderKey_ = desiredCustomGlsl_;
                    lastError_ = "Custom shader disabled (exceeded 100 ms/frame GPU budget — fell back to safe preset)";
                }
                rebuildShader(defaultShaderIdForSkin(localSkin), {}, localSkin, true);
            }
        } else {
            slowCustomFrameStreak_ = 0;
        }
    }

    compositeUiOverlay(w, h);
}

void SceneGpuRenderer::paintSoftwareShaderBackdrop(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneModel& scene,
    const core::VisualTelemetryFrame& tele,
    float phaseSec)
{
    const bool isGlassFrost = (scene.shaderPresetId == "frost_crystal_glass")
        || (scene.skin == model::SceneSkinPreset::GlassLight
            && (scene.shaderPresetId.empty() || scene.shaderPresetId == "minimal_matte"
                || (scene.shaderPresetId == "custom" && scene.customFragmentShader.empty())));

    uint32_t bgHex = scene.backgroundColor;
    uint32_t accHex = scene.accentColor;
    if (scene.layoutStyle == "boxed_rack" && scene.backgroundColor == 0xff12151cu) {
        switch (scene.skin) {
        case model::SceneSkinPreset::Rhythm808Analog: bgHex = 0xff1e201du; accHex = 0xffe07b42u; break;
        case model::SceneSkinPreset::NacrePearl:      bgHex = 0xff354544u; accHex = 0xffa7d5cbu; break;
        case model::SceneSkinPreset::GlassLight:      bgHex = isGlassFrost ? 0xffdce7ebu : 0xff0d131du; accHex = 0xff0d9488u; break;
        case model::SceneSkinPreset::RadioDeepNavy:   bgHex = 0xff0a1724u; accHex = 0xff38bdf8u; break;
        case model::SceneSkinPreset::ObsidianCyan:    break;
        }
    }

    const juce::Colour bg(bgHex);
    const juce::Colour acc(accHex);
    const float rms = std::clamp(0.5f * (tele.rmsL + tele.rmsR), 0.0f, 1.0f);

    if (scene.shaderPresetId == "aurora_ribbons") {
        juce::ColourGradient auroraBg(
            bg, bounds.getX(), bounds.getY(),
            bg.interpolatedWith(juce::Colour(0xfff5d7c8u), 0.62f), bounds.getRight(), bounds.getBottom(), false);
        auroraBg.addColour(0.5f, bg.interpolatedWith(acc, 0.25f));
        g.setGradientFill(auroraBg);
        g.fillRect(bounds);

        if (scene.gpuShaderEnabled) {
            for (int rIdx = 0; rIdx < 7; ++rIdx) {
                const float f = static_cast<float>(rIdx) / 6.0f;
                const float amp = bounds.getHeight() * (0.10f + 0.03f * f + rms * 0.06f);
                juce::Path rib;
                const float xStart = bounds.getWidth() * 0.14f;
                const float xEnd = bounds.getWidth() * 0.86f;
                for (int s = 0; s <= 48; ++s) {
                    const float t = static_cast<float>(s) / 48.0f;
                    const float env = std::sin(t * 3.14159265f);
                    const float px = bounds.getX() + xStart + t * (xEnd - xStart);
                    const float py = bounds.getCentreY() - 10.0f
                        + std::sin(t * 5.2f + f * 0.9f + phaseSec * 0.65f) * amp * env
                        + std::cos(t * 8.5f - f * 1.1f) * 14.0f * env;
                    if (s == 0) rib.startNewSubPath(px, py);
                    else rib.lineTo(px, py);
                }
                const auto rc = acc.interpolatedWith(juce::Colour(0xff67c3f3u), f);
                g.setColour(rc.withAlpha(0.11f + 0.04f * (1.0f - f)));
                g.strokePath(rib, juce::PathStrokeType(16.0f - f * 8.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour(juce::Colours::white.withAlpha(0.28f));
                g.strokePath(rib, juce::PathStrokeType(1.1f));
            }
        }
        return;
    }

    if (scene.shaderPresetId == "stillwater_caustics") {
        juce::ColourGradient waterBg(
            bg.darker(0.25f), bounds.getCentreX(), bounds.getY(),
            bg.interpolatedWith(acc, 0.16f), bounds.getCentreX(), bounds.getBottom(), false);
        g.setGradientFill(waterBg);
        g.fillRect(bounds);
        if (scene.gpuShaderEnabled) {
            for (int ri = 0; ri < 4; ++ri) {
                const float t = std::fmod(phaseSec * 0.28f + static_cast<float>(ri) * 0.31f, 1.0f);
                const float cx = bounds.getX() + bounds.getWidth() * (0.22f + 0.56f * std::fmod(static_cast<float>(ri) * 0.37f, 1.0f));
                const float cy = bounds.getY() + bounds.getHeight() * (0.28f + 0.34f * std::fmod(static_cast<float>(ri) * 0.61f, 1.0f));
                const float rad = (24.0f + t * 145.0f) * (1.0f + rms * 0.35f);
                g.setColour(acc.withAlpha((1.0f - t) * 0.24f));
                g.drawEllipse(cx - rad, cy - rad * 0.42f, rad * 2.0f, rad * 0.84f, 1.4f);
            }
        }
        return;
    }

    if (scene.shaderPresetId == "pixel_starfield") {
        g.setColour(bg);
        g.fillRect(bounds);
        if (scene.gpuShaderEnabled) {
            for (int s = 0; s < 36; ++s) {
                const float fx = std::fmod(static_cast<float>(s * 173 + 29), 997.0f) / 997.0f;
                const float fy = std::fmod(static_cast<float>(s * 317 + 71), 991.0f) / 991.0f;
                const float tw = 0.25f + 0.55f * (0.5f + 0.5f * std::sin(phaseSec * 2.4f + static_cast<float>(s)));
                g.setColour(((s % 3 == 0) ? acc : juce::Colours::white).withAlpha(tw));
                g.fillRect(std::floor(bounds.getX() + fx * bounds.getWidth()),
                           std::floor(bounds.getY() + fy * bounds.getHeight()), 2.0f, 2.0f);
            }
        }
        return;
    }

    if (isGlassFrost) {
        juce::ColourGradient frostGrad(juce::Colour(0xfff2f7f9), bounds.getCentreX(), bounds.getY() + bounds.getHeight() * 0.35f,
                                       juce::Colour(0xffd6e3e8), bounds.getX(), bounds.getBottom(), true);
        g.setGradientFill(frostGrad);
        g.fillRect(bounds);
    } else {
        juce::ColourGradient grad(bg.brighter(0.06f), bounds.getCentreX(), bounds.getY(),
                                  bg.darker(0.28f), bounds.getCentreX(), bounds.getBottom(), true);
        g.setGradientFill(grad);
        g.fillRect(bounds);
    }

    if (!scene.gpuShaderEnabled)
        return;

    // Atmospheric audio-reactive shader aura / ribbon overlay matching shader preset cleanly
    const float pulseR = std::min(bounds.getWidth(), bounds.getHeight()) * (0.28f + rms * 0.25f);
    juce::ColourGradient aura(acc.withAlpha(0.11f + rms * 0.14f), bounds.getCentreX(), bounds.getCentreY(),
                              acc.withAlpha(0.0f), bounds.getCentreX() + pulseR, bounds.getCentreY() + pulseR, true);
    g.setGradientFill(aura);
    g.fillEllipse(bounds.getCentreX() - pulseR, bounds.getCentreY() - pulseR, pulseR * 2.0f, pulseR * 2.0f);

    if (scene.shaderPresetId == "obsidian_grid" || scene.shaderPresetId == "cyber_hex_mesh" || scene.shaderPresetId == "synthwave_sun_grid") {
        g.setColour(acc.withAlpha(0.08f + rms * 0.08f));
        const float step = 36.0f;
        for (float gx = bounds.getX() + step; gx < bounds.getRight(); gx += step)
            g.drawVerticalLine(static_cast<int>(gx), bounds.getY(), bounds.getBottom());
        for (float gy = bounds.getY() + step; gy < bounds.getBottom(); gy += step)
            g.drawHorizontalLine(static_cast<int>(gy), bounds.getX(), bounds.getRight());
    } else if (scene.shaderPresetId == "aurora_ribbon" || scene.shaderPresetId == "spectrum_horizon"
               || scene.shaderPresetId == "oscilloscope_tunnel" || scene.shaderPresetId == "harmonic_lissajous") {
        juce::Path rib;
        for (int i = 0; i <= 40; ++i) {
            const float t = static_cast<float>(i) / 40.0f;
            const float sp = tele.spectrumBins[static_cast<size_t>(t * 63.0f)];
            const float px = bounds.getX() + t * bounds.getWidth();
            const float py = bounds.getCentreY() + std::sin(t * 7.0f + phaseSec) * 36.0f - sp * 45.0f;
            if (i == 0) rib.startNewSubPath(px, py);
            else rib.lineTo(px, py);
        }
        g.setColour(acc.withAlpha(0.28f));
        g.strokePath(rib, juce::PathStrokeType(2.2f));
    } else if (scene.shaderPresetId == "nebula_starfield" || scene.shaderPresetId == "radio_cosmos") {
        g.setColour(juce::Colours::white.withAlpha(0.32f));
        for (int s = 0; s < 24; ++s) {
            const float fx = std::fmod(static_cast<float>(s * 173 + 29), 997.0f) / 997.0f;
            const float fy = std::fmod(static_cast<float>(s * 317 + 71), 991.0f) / 991.0f;
            g.fillEllipse(bounds.getX() + fx * bounds.getWidth(), bounds.getY() + fy * bounds.getHeight(), 2.0f, 2.0f);
        }
    }
    // Top chassis bevel glint
    g.setColour(juce::Colour(0x16ffffff));
    g.drawHorizontalLine(static_cast<int>(bounds.getY()) + 1, bounds.getX(), bounds.getRight());
}

} // namespace plugit::runtime
