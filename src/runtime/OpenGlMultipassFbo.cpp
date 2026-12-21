#include "plugit/runtime/OpenGlMultipassFbo.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ShaderCache.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace plugit::runtime {
namespace {

unsigned int createRgba16fTex(int w, int h)
{
    unsigned int tex = 0;
    juce::gl::glGenTextures(1, &tex);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, tex);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA16F,
                           w, h, 0, juce::gl::GL_RGBA, juce::gl::GL_FLOAT, nullptr);
    return tex;
}

} // namespace

OpenGlMultipassFbo::OpenGlMultipassFbo()
{
    waveStaging_.assign(core::scene::GlslShaderTranspiler::kWaveTexByteSize, 0u);
    latestParams_.fill(0.5f);
}

OpenGlMultipassFbo::~OpenGlMultipassFbo() = default;

void OpenGlMultipassFbo::setSource(std::string_view userGlsl)
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (userSource_ == userGlsl && !transpiled_.passes.empty())
        return;
    userSource_ = std::string(userGlsl);
    sourceDirty_ = true;

    const auto parsed = core::scene::GlslShaderTranspiler::transpile(userSource_);
    usesBufferA_.store(parsed.usesBufferA, std::memory_order_release);
    usesBufferB_.store(parsed.usesBufferB, std::memory_order_release);
    if (!parsed.valid) {
        lastDiagnostics_ = parsed.diagnostics;
        hasValidProgram_.store(false, std::memory_order_release);
    }
}

void OpenGlMultipassFbo::updateAudioAndParams(
    const core::VisualTelemetryFrame& tele,
    const std::array<float, 60>& params,
    float mouseX, float mouseY, bool mouseDown,
    double beat, double bpm, bool playing)
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    latestTele_ = tele;
    latestParams_ = params;
    mouseX_ = mouseX;
    mouseY_ = mouseY;
    mouseDown_ = mouseDown;
    beat_ = beat;
    bpm_ = bpm;
    playing_ = playing;
}

void OpenGlMultipassFbo::setZonesAndKeys(
    const std::array<std::array<float, 4>, 32>& zoneRects,
    const std::array<std::array<float, 4>, 32>& zoneStates,
    int zoneCount,
    const std::array<int, 4>& keyBits)
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    zoneRects_ = zoneRects;
    zoneStates_ = zoneStates;
    zoneCount_ = std::clamp(zoneCount, 0, 32);
    keyBits_ = keyBits;
}

void OpenGlMultipassFbo::setChannelImage(int channelIdx, const juce::Image& image)
{
    if (channelIdx < 0 || channelIdx > 1) return;
    std::lock_guard<std::mutex> lock(stateMutex_);
    channelImg_[static_cast<size_t>(channelIdx)] = image;
    channelDirty_[static_cast<size_t>(channelIdx)] = true;
}

void OpenGlMultipassFbo::resetBuffers()
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    resetRequested_ = true;
    frameCounter_.store(0, std::memory_order_relaxed);
}

std::vector<core::scene::GlslCompileDiagnostic> OpenGlMultipassFbo::lastDiagnostics() const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    return lastDiagnostics_;
}

void OpenGlMultipassFbo::initialize(juce::OpenGLContext& ctx)
{
    if (glReady_.load(std::memory_order_acquire))
        return;

    static constexpr const char* kBlitVert =
        "#version 330 core\n"
        "layout(location=0) in vec2 aPos;\n"
        "out vec2 vUv;\n"
        "void main() { vUv = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
    static constexpr const char* kBlitFrag =
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 fragColor;\n"
        "uniform sampler2D uBlitTex;\n"
        "void main() { fragColor = texture(uBlitTex, vUv); }\n";
    progBlit_ = std::make_unique<juce::OpenGLShaderProgram>(ctx);
    if (!progBlit_->addVertexShader(kBlitVert) || !progBlit_->addFragmentShader(kBlitFrag) || !progBlit_->link())
        progBlit_.reset();

    static constexpr float kQuad[8] = { -1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f };
    if (juce::gl::glGenVertexArrays != nullptr)
        juce::gl::glGenVertexArrays(1, &quadVao_);
    if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(quadVao_);

    juce::gl::glGenBuffers(1, &quadVbo_);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, quadVbo_);
    juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, juce::gl::GL_STATIC_DRAW);

    juce::gl::glGenTextures(1, &waveTex_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, waveTex_);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexImage2D(
        juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8,
        core::scene::GlslShaderTranspiler::kWaveTexWidth,
        core::scene::GlslShaderTranspiler::kWaveTexHeight,
        0, juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, waveStaging_.data());

    const uint32_t kZero[4] = {0xff000000u, 0xff000000u, 0xff000000u, 0xff000000u};
    juce::gl::glGenTextures(1, &blackTex_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, blackTex_);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8, 2, 2, 0,
                           juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, kZero);

    std::lock_guard<std::mutex> lock(stateMutex_);
    sourceDirty_ = !userSource_.empty();
    glReady_.store(true, std::memory_order_release);
}

void OpenGlMultipassFbo::release(juce::OpenGLContext&)
{
    progA_.reset();
    progB_.reset();
    progImage_.reset();
    progBlit_.reset();
    destroyFboPair(bufA_);
    destroyFboPair(bufB_);
    if (waveTex_ != 0) { juce::gl::glDeleteTextures(1, &waveTex_); waveTex_ = 0; }
    if (blackTex_ != 0) { juce::gl::glDeleteTextures(1, &blackTex_); blackTex_ = 0; }
    for (int ci = 0; ci < 2; ++ci) {
        if (channelTex_[ci] != 0) { juce::gl::glDeleteTextures(1, &channelTex_[ci]); channelTex_[ci] = 0; }
    }
    if (quadVbo_ != 0) { juce::gl::glDeleteBuffers(1, &quadVbo_); quadVbo_ = 0; }
    if (quadVao_ != 0 && juce::gl::glDeleteVertexArrays != nullptr) {
        juce::gl::glDeleteVertexArrays(1, &quadVao_);
        quadVao_ = 0;
    }
    glReady_.store(false, std::memory_order_release);
}

void OpenGlMultipassFbo::ensureFboSize(PingPongPair& pair, int w, int h)
{
    if (pair.width == w && pair.height == h && pair.fbo[0] != 0)
        return;
    const int oldW = pair.width;
    const int oldH = pair.height;
    const int oldRead = pair.readIdx;
    unsigned int oldFbo[2] = {pair.fbo[0], pair.fbo[1]};
    unsigned int oldTex[2] = {pair.tex[0], pair.tex[1]};

    pair.fbo[0] = pair.fbo[1] = 0;
    pair.tex[0] = pair.tex[1] = 0;
    pair.width = w;
    pair.height = h;
    pair.readIdx = 0;
    juce::gl::glGenFramebuffers(2, pair.fbo);
    for (int i = 0; i < 2; ++i) {
        pair.tex[i] = createRgba16fTex(w, h);
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, pair.fbo[i]);
        juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER, juce::gl::GL_COLOR_ATTACHMENT0,
                                          juce::gl::GL_TEXTURE_2D, pair.tex[i], 0);
        juce::gl::glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        juce::gl::glClear(juce::gl::GL_COLOR_BUFFER_BIT);
    }

    if (keepDrawingOnResize_ && oldFbo[oldRead] != 0 && oldW > 0 && oldH > 0
        && juce::gl::glBlitFramebuffer != nullptr)
    {
        juce::gl::glBindFramebuffer(juce::gl::GL_READ_FRAMEBUFFER, oldFbo[oldRead]);
        juce::gl::glBindFramebuffer(juce::gl::GL_DRAW_FRAMEBUFFER, pair.fbo[0]);
        juce::gl::glBlitFramebuffer(0, 0, oldW, oldH, 0, 0, w, h,
                                    juce::gl::GL_COLOR_BUFFER_BIT, juce::gl::GL_LINEAR);
    }
    if (oldFbo[0] != 0 || oldFbo[1] != 0)
        juce::gl::glDeleteFramebuffers(2, oldFbo);
    if (oldTex[0] != 0 || oldTex[1] != 0)
        juce::gl::glDeleteTextures(2, oldTex);
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
}

void OpenGlMultipassFbo::destroyFboPair(PingPongPair& pair)
{
    if (pair.fbo[0] != 0 || pair.fbo[1] != 0) {
        juce::gl::glDeleteFramebuffers(2, pair.fbo);
        pair.fbo[0] = pair.fbo[1] = 0;
    }
    if (pair.tex[0] != 0 || pair.tex[1] != 0) {
        juce::gl::glDeleteTextures(2, pair.tex);
        pair.tex[0] = pair.tex[1] = 0;
    }
    pair.width = 0;
    pair.height = 0;
}

void OpenGlMultipassFbo::compile(juce::OpenGLContext& ctx, const std::string& source)
{
    std::string safetyErr;
    if (!SceneGpuRenderer::validateFragmentShaderSafety(source, safetyErr)) {
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastDiagnostics_.clear();
            lastDiagnostics_.push_back({"Image", 1u, 1u, true, safetyErr});
        }
        hasValidProgram_.store(false, std::memory_order_release);
        return;
    }

    auto transpiled = core::scene::GlslShaderTranspiler::transpile(source);
    usesBufferA_.store(transpiled.usesBufferA, std::memory_order_release);
    usesBufferB_.store(transpiled.usesBufferB, std::memory_order_release);

    if (!transpiled.valid) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        transpiled_ = std::move(transpiled);
        lastDiagnostics_ = transpiled_.diagnostics;
        hasValidProgram_.store(false, std::memory_order_release);
        return;
    }

    std::vector<core::scene::GlslCompileDiagnostic> localDiags;
    auto safeGlStr = [](GLenum name) -> std::string {
        const auto* s = juce::gl::glGetString(name);
        return s ? reinterpret_cast<const char*>(s) : "unknown";
    };
    const ShaderCache diskCache;
    const std::string glVendor = safeGlStr(juce::gl::GL_VENDOR);
    const std::string glRenderer = safeGlStr(juce::gl::GL_RENDERER);
    const std::string glVersion = safeGlStr(juce::gl::GL_VERSION);

    auto compileOne = [&](const core::scene::TranspiledPassGlsl& pass) -> std::unique_ptr<juce::OpenGLShaderProgram> {
        auto prog = std::make_unique<juce::OpenGLShaderProgram>(ctx);
        const std::string cacheKey = ShaderCache::computeKey(
            pass.vertexGlsl, pass.fragmentGlsl, glVendor, glRenderer, glVersion);

        bool loadedFromBinary = false;
        {
            uint32_t binFmt = 0;
            std::vector<uint8_t> binBytes;
            if (diskCache.tryLoad(cacheKey, binFmt, binBytes) && !binBytes.empty()) {
                const auto pid = prog->getProgramID();
                if (pid != 0 && juce::gl::glProgramBinary != nullptr) {
                    juce::gl::glProgramBinary(pid, static_cast<GLenum>(binFmt),
                                              binBytes.data(), static_cast<GLsizei>(binBytes.size()));
                    GLint linkOk = 0;
                    ctx.extensions.glGetProgramiv(pid, juce::gl::GL_LINK_STATUS, &linkOk);
                    loadedFromBinary = (linkOk == juce::gl::GL_TRUE);
                }
            }
        }

        if (!loadedFromBinary) {
            if (!prog->addVertexShader(pass.vertexGlsl) || !prog->addFragmentShader(pass.fragmentGlsl) || !prog->link()) {
                auto mapped = core::scene::GlslShaderTranspiler::parseDriverErrorLog(pass, prog->getLastError().toStdString());
                if (mapped.empty()) {
                    mapped.push_back({pass.passName, pass.userStartLine1Based, 1u, true, prog->getLastError().toStdString()});
                }
                localDiags.insert(localDiags.end(), mapped.begin(), mapped.end());
                return nullptr;
            }
            const auto pid = prog->getProgramID();
            if (pid != 0 && juce::gl::glGetProgramBinary != nullptr) {
                GLint binLen = 0;
                ctx.extensions.glGetProgramiv(pid, juce::gl::GL_PROGRAM_BINARY_LENGTH, &binLen);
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
        return prog;
    };

    std::unique_ptr<juce::OpenGLShaderProgram> nextA, nextB, nextImg;
    bool allOk = true;
    for (const auto& p : transpiled.passes) {
        auto compiled = compileOne(p);
        if (!compiled) { allOk = false; continue; }
        if (p.passName == "A") nextA = std::move(compiled);
        else if (p.passName == "B") nextB = std::move(compiled);
        else nextImg = std::move(compiled);
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        transpiled_ = std::move(transpiled);
        lastDiagnostics_ = std::move(localDiags);
    }

    if (allOk && (nextImg || nextA)) {
        progA_ = std::move(nextA);
        progB_ = std::move(nextB);
        progImage_ = std::move(nextImg);
        hasValidProgram_.store(true, std::memory_order_release);
    } else {
        hasValidProgram_.store(false, std::memory_order_release);
    }
}

void OpenGlMultipassFbo::drawPass(
    juce::OpenGLContext&,
    juce::OpenGLShaderProgram& prog,
    int w, int h,
    unsigned int texA, unsigned int texB,
    const FrameSnapshot& snap)
{
    prog.use();
    prog.setUniform("iResolution", static_cast<float>(w), static_cast<float>(h), 1.0f);
    prog.setUniform("iTime", static_cast<float>(snap.tele.elapsedSeconds));
    prog.setUniform("iTimeDelta", 1.0f / 60.0f);
    prog.setUniform("iFrameRate", 60.0f);
    prog.setUniform("iFrame", static_cast<int>(frameCounter_.load(std::memory_order_relaxed)));
    prog.setUniform("iMouse", snap.mouseX * static_cast<float>(w), snap.mouseY * static_cast<float>(h),
                    snap.mouseDown ? snap.mouseX * static_cast<float>(w) : -1.0f,
                    snap.mouseDown ? snap.mouseY * static_cast<float>(h) : -1.0f);
    prog.setUniform("iBeat", static_cast<float>(snap.beat));
    prog.setUniform("iBpm", static_cast<float>(snap.bpm));
    prog.setUniform("iBar", static_cast<float>(snap.beat / 4.0));
    prog.setUniform("iBarPhase", static_cast<float>(std::fmod(snap.beat / 4.0, 1.0)));
    prog.setUniform("iPlaying", snap.playing ? 1.0f : 0.0f);
    prog.setUniform("iSampleRate", sampleRate_.load(std::memory_order_relaxed));
    prog.setUniform("iAudioRms", 0.5f * (snap.tele.rmsL + snap.tele.rmsR));
    prog.setUniform("iAudioPeak", std::max(snap.tele.peakL, snap.tele.peakR));

    if (const int loc = prog.getUniformIDFromName("iParam"); loc >= 0) {
        juce::gl::glUniform1fv(loc, 60, snap.params.data());
    }
    if (const int loc = prog.getUniformIDFromName("iZoneRect"); loc >= 0) {
        juce::gl::glUniform4fv(loc, 32, &snap.zoneRects[0][0]);
    }
    if (const int loc = prog.getUniformIDFromName("iZoneState"); loc >= 0) {
        juce::gl::glUniform4fv(loc, 32, &snap.zoneStates[0][0]);
    }
    prog.setUniform("iZoneCount", snap.zoneCount);
    if (const int loc = prog.getUniformIDFromName("iKeyBits"); loc >= 0) {
        juce::gl::glUniform4iv(loc, 1, snap.keyBits.data());
    }

    auto bindTexUnit = [](int unit, unsigned int texId, juce::OpenGLShaderProgram& p, const char* name) {
        juce::gl::glActiveTexture(static_cast<GLenum>(juce::gl::GL_TEXTURE0 + unit));
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, texId);
        p.setUniform(name, unit);
    };
    const unsigned int ch0 = (channelTex_[0] != 0) ? channelTex_[0] : waveTex_;
    const unsigned int ch1 = (channelTex_[1] != 0) ? channelTex_[1] : (texA != 0 ? texA : waveTex_);
    bindTexUnit(0, ch0 != 0 ? ch0 : blackTex_, prog, "iChannel0");
    bindTexUnit(1, ch1 != 0 ? ch1 : blackTex_, prog, "iChannel1");
    bindTexUnit(2, waveTex_,  prog, "iWave");
    bindTexUnit(3, texA != 0 ? texA : blackTex_, prog, "iBufferA");
    bindTexUnit(4, texB != 0 ? texB : blackTex_, prog, "iBufferB");

    if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(quadVao_);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, quadVbo_);
    juce::gl::glEnableVertexAttribArray(0);
    juce::gl::glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    juce::gl::glDrawArrays(juce::gl::GL_TRIANGLE_STRIP, 0, 4);
    juce::gl::glDisableVertexAttribArray(0);
}

void OpenGlMultipassFbo::renderFrame(juce::OpenGLContext& ctx, int viewportW, int viewportH)
{
    if (!glReady_.load(std::memory_order_acquire))
        return;

    const int w = std::max(16, viewportW);
    const int h = std::max(16, viewportH);

    bool needCompile = false;
    bool needReset = false;
    std::string localSource;
    std::array<bool, 2> localChDirty{false, false};
    std::array<juce::Image, 2> localChImg{};
    FrameSnapshot snap{};
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (sourceDirty_) {
            needCompile = true;
            sourceDirty_ = false;
            localSource = userSource_;
        }
        if (resetRequested_) {
            needReset = true;
            resetRequested_ = false;
        }
        for (int ci = 0; ci < 2; ++ci) {
            const size_t idx = static_cast<size_t>(ci);
            if (channelDirty_[idx]) {
                localChDirty[idx] = true;
                channelDirty_[idx] = false;
                localChImg[idx] = channelImg_[idx];
            }
        }
        snap.tele = latestTele_;
        snap.params = latestParams_;
        snap.mouseX = mouseX_;
        snap.mouseY = mouseY_;
        snap.mouseDown = mouseDown_;
        snap.beat = beat_;
        snap.bpm = bpm_;
        snap.playing = playing_;
        snap.zoneRects = zoneRects_;
        snap.zoneStates = zoneStates_;
        snap.zoneCount = zoneCount_;
        snap.keyBits = keyBits_;
    }

    if (needCompile)
        compile(ctx, localSource);

    if (needReset) {
        destroyFboPair(bufA_);
        destroyFboPair(bufB_);
    }

    if (!hasValidProgram_.load(std::memory_order_acquire))
        return;

    for (int ci = 0; ci < 2; ++ci) {
        const size_t idx = static_cast<size_t>(ci);
        if (!localChDirty[idx]) continue;
        const auto& img = localChImg[idx];
        if (img.isNull() || img.getWidth() <= 0 || img.getHeight() <= 0) {
            if (channelTex_[ci] != 0) {
                juce::gl::glDeleteTextures(1, &channelTex_[ci]);
                channelTex_[ci] = 0;
            }
            continue;
        }
        auto rgbaImg = img.convertedToFormat(juce::Image::ARGB);
        const int iw = rgbaImg.getWidth(), ih = rgbaImg.getHeight();
        std::vector<uint8_t> rgba(static_cast<size_t>(iw * ih) * 4u, 255u);
        juce::Image::BitmapData bd(rgbaImg, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < ih; ++y) {
            for (int x = 0; x < iw; ++x) {
                const auto c = bd.getPixelColour(x, ih - 1 - y);
                const size_t o = (static_cast<size_t>(y * iw + x)) * 4u;
                rgba[o + 0] = c.getRed();
                rgba[o + 1] = c.getGreen();
                rgba[o + 2] = c.getBlue();
                rgba[o + 3] = c.getAlpha();
            }
        }
        if (channelTex_[ci] == 0) juce::gl::glGenTextures(1, &channelTex_[ci]);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, channelTex_[ci]);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
        juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8, iw, ih, 0,
                               juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, rgba.data());
    }

    // Upload 4096x2 iWave telemetry texture
    core::scene::GlslShaderTranspiler::packWaveTexture4096x2(snap.tele, waveStaging_);
    juce::gl::glActiveTexture(juce::gl::GL_TEXTURE2);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, waveTex_);
    juce::gl::glTexSubImage2D(
        juce::gl::GL_TEXTURE_2D, 0, 0, 0,
        core::scene::GlslShaderTranspiler::kWaveTexWidth,
        core::scene::GlslShaderTranspiler::kWaveTexHeight,
        juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, waveStaging_.data());

    juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
    juce::gl::glViewport(0, 0, w, h);

    if (progA_) {
        ensureFboSize(bufA_, w, h);
        const int writeIdx = 1 - bufA_.readIdx;
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, bufA_.fbo[writeIdx]);
        drawPass(ctx, *progA_, w, h, bufA_.tex[bufA_.readIdx], bufB_.tex[bufB_.readIdx], snap);
        bufA_.readIdx = writeIdx;
    }

    if (progB_) {
        ensureFboSize(bufB_, w, h);
        const int writeIdx = 1 - bufB_.readIdx;
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, bufB_.fbo[writeIdx]);
        drawPass(ctx, *progB_, w, h, bufA_.tex[bufA_.readIdx], bufB_.tex[bufB_.readIdx], snap);
        bufB_.readIdx = writeIdx;
    }

    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, ctx.getFrameBufferID());
    juce::gl::glViewport(0, 0, w, h);
    if (progImage_) {
        drawPass(ctx, *progImage_, w, h, bufA_.tex[bufA_.readIdx], bufB_.tex[bufB_.readIdx], snap);
    } else if (progA_ && progBlit_) {
        // Blit already-rendered Buffer A result to screen without re-executing progA_ (prevents 2x step)
        progBlit_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, bufA_.tex[bufA_.readIdx]);
        progBlit_->setUniform("uBlitTex", 0);
        if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
            juce::gl::glBindVertexArray(quadVao_);
        juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, quadVbo_);
        juce::gl::glEnableVertexAttribArray(0);
        juce::gl::glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
        juce::gl::glDrawArrays(juce::gl::GL_TRIANGLE_STRIP, 0, 4);
        juce::gl::glDisableVertexAttribArray(0);
    }

    frameCounter_.fetch_add(1, std::memory_order_relaxed);

    // Leave clean GL state for subsequent overlay compositing
    juce::gl::glUseProgram(0);
    if (juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(0);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, 0);
    juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, 0);
    juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
    juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
    juce::gl::glDisable(juce::gl::GL_CULL_FACE);
    juce::gl::glDisable(juce::gl::GL_BLEND);
    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);
}

} // namespace plugit::runtime
