#include "plugit/editor/SceneShaderIdeDialog.h"
#include "plugit/core/scene/GlslShaderTranspiler.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/runtime/OpenGl3DPbrShaders.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include "plugit/runtime/ShaderPresets.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace plugit::editor {
namespace {

class KeywordTokeniserBase : public juce::CodeTokeniser {
public:
    KeywordTokeniserBase(std::vector<const char*> kw, std::vector<const char*> bi, juce::String lineComment = "//")
        : keywords_(std::move(kw)), builtins_(std::move(bi)), commentPrefix_(std::move(lineComment))
    {}

    int readNextToken(juce::CodeDocument::Iterator& source) override
    {
        source.skipWhitespace();
        const auto first = source.peekNextChar();
        if (first == 0) return 0;
        if (first == '#') {
            while (!source.isEOF() && source.peekNextChar() != '\n') source.skip();
            return 4; // Preprocessor
        }
        if (first == '/' && commentPrefix_ == "//") {
            source.skip();
            if (source.peekNextChar() == '/') {
                while (!source.isEOF() && source.peekNextChar() != '\n') source.skip();
                return 3; // Comment
            }
            if (source.peekNextChar() == '*') {
                source.skip();
                while (!source.isEOF()) {
                    if (source.nextChar() == '*' && source.peekNextChar() == '/') { source.skip(); break; }
                }
                return 3;
            }
            return 0;
        }
        if (first == '"' || first == '\'' || first == '`') {
            const auto q = source.nextChar();
            while (!source.isEOF()) {
                const auto ch = source.nextChar();
                if (ch == '\\' && !source.isEOF()) { source.skip(); continue; }
                if (ch == q) break;
            }
            return 5; // String
        }
        if (juce::CharacterFunctions::isDigit(first)) {
            while (!source.isEOF() && (juce::CharacterFunctions::isLetterOrDigit(source.peekNextChar()) || source.peekNextChar() == '.'))
                source.skip();
            return 6; // Number
        }
        if (juce::CharacterFunctions::isLetter(first) || first == '_') {
            juce::String word;
            while (!source.isEOF() && (juce::CharacterFunctions::isLetterOrDigit(source.peekNextChar()) || source.peekNextChar() == '_'))
                word += juce::String::charToString(source.nextChar());
            for (const char* k : keywords_) if (word == k) return 1;
            for (const char* b : builtins_) if (word == b) return 2;
            return 0;
        }
        source.skip();
        return 0;
    }

    juce::CodeEditorComponent::ColourScheme getDefaultColourScheme() override
    {
        juce::CodeEditorComponent::ColourScheme cs;
        cs.set("Default",      juce::Colour(0xffe6edf3));
        cs.set("Keyword",      juce::Colour(0xffff7b72));
        cs.set("Builtin",      juce::Colour(0xff22d3ee));
        cs.set("Comment",      juce::Colour(0xff6e7681));
        cs.set("Preprocessor", juce::Colour(0xffd2a8ff));
        cs.set("String",       juce::Colour(0xffa5d6ff));
        cs.set("Number",       juce::Colour(0xff79c0ff));
        return cs;
    }

private:
    std::vector<const char*> keywords_;
    std::vector<const char*> builtins_;
    juce::String commentPrefix_;
};

std::unique_ptr<juce::CodeTokeniser> makeIdeTokeniser(SceneShaderIdeDialog::IdeMode mode)
{
    if (mode == SceneShaderIdeDialog::IdeMode::GlslMultipass) {
        return std::make_unique<KeywordTokeniserBase>(
            std::vector<const char*>{"void", "float", "vec2", "vec3", "vec4", "mat2", "mat3", "mat4", "int",
                                     "bool", "uniform", "in", "out", "inout", "const", "if", "else", "for", "while", "return", "struct"},
            std::vector<const char*>{"mainImage", "fragCoord", "fragColor", "iResolution", "iTime", "iWave", "iBufferA",
                                     "iBufferB", "iParam", "waveL", "waveR", "fftAt", "readA", "readB", "texelAt",
                                     "sin", "cos", "mix", "clamp", "smoothstep", "length", "normalize", "dot", "texture"});
    }
    return std::make_unique<KeywordTokeniserBase>(
        std::vector<const char*>{"const", "let", "var", "function", "return", "if", "else", "for", "while",
                                 "switch", "case", "break", "continue", "true", "false", "null", "undefined", "new", "typeof"},
        std::vector<const char*>{"canvas", "scene", "c", "out", "param", "css", "print", "console", "time",
                                 "state", "save", "audio", "mouse", "key", "rect", "circle", "star", "text",
                                 "tilemap", "setTile", "autotile", "view3d", "animate", "bind", "on", "group"});
}

} // namespace

class SceneShaderIdeDialog::LivePreviewPane final : public juce::Component {
public:
    explicit LivePreviewPane(SceneShaderIdeDialog& owner)
        : owner_(owner)
    {
        if (owner_.mode_ == IdeMode::GlslMultipass)
            gpuPreview_ = std::make_unique<runtime::SceneGpuRenderer>(owner_.processor_);
    }

    ~LivePreviewPane() override
    {
        if (gpuPreview_)
            gpuPreview_->detach();
    }

    void resized() override
    {
        if (gpuPreview_) {
            gpuPreview_->updateViewportSize(getWidth(), getHeight(), 1.0f);
            if (isShowing() && getPeer() != nullptr && getWidth() > 0 && getHeight() > 0)
                gpuPreview_->attachIfReady(*this);
        }
    }

    void visibilityChanged() override
    {
        if (!gpuPreview_) return;
        if (!isShowing() || getPeer() == nullptr)
            gpuPreview_->detach();
        else if (getWidth() > 0 && getHeight() > 0) {
            gpuPreview_->updateViewportSize(getWidth(), getHeight(), 1.0f);
            gpuPreview_->attachIfReady(*this);
        }
    }

    void parentHierarchyChanged() override { visibilityChanged(); }

    void paint(juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        g.setColour(juce::Colour(0xff0b1117));
        g.fillRoundedRectangle(b, 6.0f);

        core::VisualTelemetryFrame tele{};
        owner_.processor_.readVisualTelemetry(tele);
        if ((tele.rmsL + tele.rmsR) < 1.0e-4f) {
            tele.rmsL = 0.25f + 0.15f * std::sin(owner_.previewPhaseSec_ * 2.7f);
            tele.rmsR = tele.rmsL;
            tele.peakL = std::min(1.0f, tele.rmsL * 1.4f);
            tele.peakR = tele.peakL;
        }
        tele.elapsedSeconds = owner_.previewPhaseSec_;

        if (owner_.mode_ == IdeMode::QuickJsScript && owner_.previewScriptWorker_) {
            if (!owner_.previewScriptWorker_->isBusy()) {
                auto& eng = owner_.previewScriptWorker_->engine();
                eng.stepAnimations(1.0f / 30.0f, tele.rmsL, 0.5f, 0.5f);
                const auto& c1 = eng.canvas(1);
                if (!c1.elements.empty()) {
                    runtime::ScriptCanvasRenderer::paintCanvas(g, b.reduced(2.0f), c1, &tele, true);
                } else {
                    g.setColour(juce::Colour(0xff64748b));
                    g.setFont(11.5f);
                    g.drawText("Run script to preview Canvas 1", b, juce::Justification::centred);
                }
            }
        } else {
            model::SceneModel sc;
            {
                std::lock_guard<std::mutex> lock(owner_.processor_.modelMutex());
                sc = owner_.processor_.patchDocument().scene();
            }
            sc.customFragmentShader = owner_.codeText();
            if (gpuPreview_) {
                gpuPreview_->updateShaderConfig("custom_glsl", sc.customFragmentShader,
                                                sc.accentColor, 0.5f, 0.5f, sc.skin);
                gpuPreview_->updateTelemetry(tele);
            }
            if (!gpuPreview_ || !gpuPreview_->isContextActive()) {
                runtime::SceneGpuRenderer::paintSoftwareShaderBackdrop(g, b.reduced(2.0f), sc, tele, owner_.previewPhaseSec_);
            }

            auto slotOrHalf = [&](int32_t s) {
                const float v = owner_.processor_.getSlotNormalizedValue(s);
                return (v >= 0.0f) ? v : 0.5f;
            };
            const auto strip = b.reduced(4.0f).removeFromBottom(20.0f);
            g.setColour(juce::Colour(0xb8090e16));
            g.fillRoundedRectangle(strip, 4.0f);
            g.setColour(juce::Colour(0xff94a3b8));
            g.setFont(9.5f);
            const auto info = juce::String::formatted(
                "t=%.1fs beat=%.2f bpm=%.0f | P0=%.2f P1=%.2f",
                owner_.previewPhaseSec_,
                owner_.processor_.liveBeat(),
                owner_.processor_.liveBpm(),
                slotOrHalf(0),
                slotOrHalf(1));
            g.drawText(info, strip.reduced(5.0f, 0.0f), juce::Justification::centredLeft, true);
        }

        g.setColour(juce::Colour(0xff2b384c));
        g.drawRoundedRectangle(b.reduced(0.5f), 6.0f, 1.0f);
    }

private:
    SceneShaderIdeDialog& owner_;
    std::unique_ptr<runtime::SceneGpuRenderer> gpuPreview_;
};

SceneShaderIdeDialog::SceneShaderIdeDialog(
    runtime::PlugitAudioProcessor& processor,
    uint64_t targetNodeId,
    IdeMode mode,
    std::function<void()> onApplied)
    : processor_(processor)
    , targetNodeId_(targetNodeId)
    , mode_(mode)
    , onApplied_(std::move(onApplied))
{
    tokeniser_ = makeIdeTokeniser(mode_);
    codeEditor_ = std::make_unique<juce::CodeEditorComponent>(codeDoc_, tokeniser_.get());
    codeEditor_->setColour(juce::CodeEditorComponent::backgroundColourId, juce::Colour(0xff0b1117));
    codeEditor_->setColour(juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour(0xff101822));
    codeEditor_->setColour(juce::CodeEditorComponent::lineNumberTextId, juce::Colour(0xff6e7681));
    codeEditor_->setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    addAndMakeVisible(*codeEditor_);

    if (mode_ == IdeMode::QuickJsScript)
        previewScriptWorker_ = std::make_unique<core::scene::SceneScriptWorker>(1000);

    previewPane_ = std::make_unique<LivePreviewPane>(*this);
    addAndMakeVisible(*previewPane_);

    modeBadge_.setText(mode_ == IdeMode::GlslMultipass ? "GLSL 330" : "QuickJS ES2023", juce::dontSendNotification);
    modeBadge_.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    modeBadge_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
    modeBadge_.setColour(juce::Label::backgroundColourId, juce::Colour(0xff132234));
    modeBadge_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(modeBadge_);

    populatePresetsAndVariables();

    presetBox_.onChange = [this]() {
        const int idx = presetBox_.getSelectedId() - 1;
        if (idx >= 0) loadPresetByIndex(idx);
    };
    addAndMakeVisible(presetBox_);

    passAllBtn_.onClick = [this]() { setFilterPass(0); };
    passABtn_.onClick   = [this]() { setFilterPass(1); };
    passBBtn_.onClick   = [this]() { setFilterPass(2); };
    passImgBtn_.onClick = [this]() { setFilterPass(3); };
    addAndMakeVisible(passAllBtn_);
    addAndMakeVisible(passABtn_);
    addAndMakeVisible(passBBtn_);
    addAndMakeVisible(passImgBtn_);
    passAllBtn_.setVisible(mode_ == IdeMode::GlslMultipass);
    passABtn_.setVisible(mode_ == IdeMode::GlslMultipass);
    passBBtn_.setVisible(mode_ == IdeMode::GlslMultipass);
    passImgBtn_.setVisible(mode_ == IdeMode::GlslMultipass);

    varsToggleBtn_.setToggleState(true, juce::dontSendNotification);
    varsToggleBtn_.onClick = [this]() { setVariablesDrawerVisible(varsToggleBtn_.getToggleState()); };
    addAndMakeVisible(varsToggleBtn_);

    runBtn_.onClick = [this]() { runOrValidateNow(); };
    addAndMakeVisible(runBtn_);

    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    applyBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    applyBtn_.onClick = [this]() { applyChanges(); };
    addAndMakeVisible(applyBtn_);

    diagnosticLabel_.setFont(12.0f);
    diagnosticLabel_.setColour(juce::Label::backgroundColourId, juce::Colour(0xff101822));
    addAndMakeVisible(diagnosticLabel_);

    consoleOutput_.setMultiLine(true, true);
    consoleOutput_.setReadOnly(true);
    consoleOutput_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 11.5f, juce::Font::plain));
    consoleOutput_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff090e14));
    consoleOutput_.setColour(juce::TextEditor::textColourId, juce::Colour(0xff94a3b8));
    addAndMakeVisible(consoleOutput_);

    variablesList_.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff0f1620));
    variablesList_.setRowHeight(32);
    addAndMakeVisible(variablesList_);
    variablesList_.updateContent();

    // Load source from target node if present
    std::string initialSrc;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (targetNodeId_ != 0) {
            if (const auto* n = processor_.patchDocument().findNode(targetNodeId_)) {
                if (n->processor && !n->processor->getProgramSource().empty())
                    initialSrc = std::string(n->processor->getProgramSource());
                else if (n->state.is_object() && n->state.contains("code") && n->state["code"].is_string())
                    initialSrc = n->state["code"].get<std::string>();
            }
        }
        if (initialSrc.empty() && mode_ == IdeMode::GlslMultipass && !processor_.patchDocument().scene().customFragmentShader.empty())
            initialSrc = processor_.patchDocument().scene().customFragmentShader;
    }
    if (initialSrc.empty() && !presets_.empty())
        initialSrc = presets_.front().second;

    codeDoc_.replaceAllContent(initialSrc);
    runOrValidateNow();

    setSize(980, 640);
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimerHz(30);
}

SceneShaderIdeDialog::~SceneShaderIdeDialog()
{
    stopTimer();
}

void SceneShaderIdeDialog::launch(
    runtime::PlugitAudioProcessor& processor,
    uint64_t targetNodeId,
    IdeMode mode,
    juce::Component* relativeTo,
    std::function<void()> onApplied)
{
    juce::DialogWindow::LaunchOptions opts;
    opts.dialogTitle = (mode == IdeMode::GlslMultipass) ? "Scene Shader Code IDE (GLSL 330)" : "Scene Script IDE (QuickJS ES2023)";
    opts.dialogBackgroundColour = juce::Colour(0xff0d131a);
    opts.content.setOwned(new SceneShaderIdeDialog(processor, targetNodeId, mode, std::move(onApplied)));
    opts.componentToCentreAround = relativeTo;
    opts.resizable = true;
    opts.useNativeTitleBar = true;
    opts.launchAsync();
}

void SceneShaderIdeDialog::populatePresetsAndVariables()
{
    presets_.clear();
    variables_.clear();
    presetBox_.clear(juce::dontSendNotification);

    if (mode_ == IdeMode::GlslMultipass) {
        for (const auto& gp : runtime::ShaderPresets::catalog())
            presets_.push_back({gp.name, gp.fragmentSource});

        variables_ = {
            {"iResolution", "iResolution.xy", "vec2 viewport size px"},
            {"iTime",       "iTime",          "float seconds elapsed"},
            {"iWave",       "texture(iWave, vec2(uv.x, 0.25)).x", "4096x2 audio texture"},
            {"waveL(x)",    "waveL(uv.x)",    "Audio L sample -1..1"},
            {"waveR(x)",    "waveR(uv.x)",    "Audio R sample -1..1"},
            {"fftAt(x)",    "fftAt(uv.x)",    "Spectrum bin 0..1"},
            {"iBufferA",    "readA(uv)",      "Feedback Buffer A rgba"},
            {"iBufferB",    "readB(uv)",      "Feedback Buffer B rgba"},
            {"iParam[0]",   "iParam[0]",      "Scene param P1..P60"},
            {"// @buffer A","// @buffer A\nvoid mainImage(out vec4 fragColor, in vec2 fragCoord) {\n    vec2 uv = fragCoord / iResolution.xy;\n    fragColor = vec4(uv, 0.5, 1.0);\n}\n", "Multipass section"},
        };
    } else {
        presets_ = {
            {"Reactive Rings", "const c = canvas(1);\nc.size(640, 360);\nc.bg(\"#09101a\");\nconst ring = c.circle(320, 180, 72, \"ring0\");\nc.bind(ring, \"radius\", \"rms\", 40, 120);\nring.on(\"click\", () => { out(1, 1.0); print(\"Ring clicked!\"); });\nout(1, audio.rms);\n"},
            {"Audio Tilemap", "const c = canvas(1);\nc.size(640, 360);\nconst tm = c.tilemap(40, 30, 12, 8, 28);\nfor (let x = 0; x < 12; ++x) tm.setTile(x, 7, 1);\ntm.autotile();\nprint(\"Tilemap built\");\n"},
            {"Interactive Buttons", "const c = canvas(1);\nc.size(640, 360);\nconst b = c.rect({ x: 30, y: 30, w: \"calc(50%w - 30)\", h: 52, tag: \"trig\", fill: \"#22d3ee\" });\nb.on(\"click\", () => { state.hits = (state.hits || 0) + 1; out(1, state.hits); });\n"},
            {"Game HUD Overlay", "const c = canvas(1);\nc.size(640, 360);\nc.rect({ x: 12, y: 12, w: 180, h: 36, fill: \"#0f172a\" });\nc.text(22, 18, \"SCORE: \" + (save.game().slot(1).score || 0), 18, \"scoreLbl\");\n"},
        };
        variables_ = {
            {"canvas(1)",   "const c = canvas(1);\nc.size(640, 360);\n", "Select canvas 1..8"},
            {"c.rect(...)", "c.rect({ x: 20, y: 20, w: \"calc(50%w - 20)\", h: 48, tag: \"box\", fill: \"#22d3ee\" })", "CSS rect element"},
            {"c.circle()",  "c.circle(160, 120, 36, \"orb\")", "Circle (cx, cy, r, tag)"},
            {"c.star(...)", "c.star(220, 120, 42, 5, 0.45, \"star0\")", "Star polygon"},
            {"c.tilemap()", "const tm = c.tilemap(20, 20, 12, 8, 24);\ntm.setTile(0, 7, 1);\ntm.autotile();\n", "Auto-tiled 2D grid"},
            {"c.view3d()",  "c.view3d(340, 20, 260, 180, \"v3d\")", "3D viewport rect"},
            {"out(1, v)",   "out(1, 0.5)", "Write CV output 1..60"},
            {"param(1)",    "param(1)", "Read input param 1..60"},
            {"state",       "state.counter = (state.counter || 0) + 1;", "Persistent JS store"},
            {"save.game()", "save.game().slot(1).score = 100;", "Game save slot 1..16"},
            {"audio",       "audio.rms", "{rms, peak, time, beat, bpm}"},
            {"mouse / key", "if (key.down(\"Space\") || mouse.down) { out(1, 1); }", "Input poll helpers"},
        };
    }

    for (int i = 0; i < static_cast<int>(presets_.size()); ++i)
        presetBox_.addItem(presets_[static_cast<size_t>(i)].first, i + 1);
    if (!presets_.empty())
        presetBox_.setSelectedId(1, juce::dontSendNotification);
}

void SceneShaderIdeDialog::setCodeText(const std::string& src)
{
    codeDoc_.replaceAllContent(src);
}

void SceneShaderIdeDialog::loadPresetByIndex(int zeroBasedIdx)
{
    if (zeroBasedIdx < 0 || static_cast<size_t>(zeroBasedIdx) >= presets_.size()) return;
    codeDoc_.replaceAllContent(presets_[static_cast<size_t>(zeroBasedIdx)].second);
    runOrValidateNow();
}

void SceneShaderIdeDialog::setFilterPass(int passIdx)
{
    activePassFilter_ = std::clamp(passIdx, 0, 3);
    updatePassJumpFilter(activePassFilter_);
}

void SceneShaderIdeDialog::updatePassJumpFilter(int passIdx)
{
    if (mode_ != IdeMode::GlslMultipass || !codeEditor_) return;
    static constexpr const char* kMarkers[] = {"", "@buffer A", "@buffer B", "@image"};
    if (passIdx <= 0 || passIdx >= 4) return;
    const auto text = codeDoc_.getAllContent();
    int pos = text.indexOf(kMarkers[passIdx]);
    if (pos < 0 && passIdx == 1) pos = text.indexOf("#pass A");
    if (pos < 0 && passIdx == 2) pos = text.indexOf("#pass B");
    if (pos < 0 && passIdx == 3) pos = text.indexOf("#pass Image");
    if (pos >= 0) {
        const juce::CodeDocument::Position p(codeDoc_, pos);
        codeEditor_->scrollToLine(std::max(0, p.getLineNumber() - 1));
    }
}

void SceneShaderIdeDialog::setVariablesDrawerVisible(bool visible)
{
    showVarsDrawer_ = visible;
    varsToggleBtn_.setToggleState(visible, juce::dontSendNotification);
    previewPane_->setVisible(visible);
    variablesList_.setVisible(visible);
    resized();
    repaint();
}

void SceneShaderIdeDialog::insertVariableSnippet(int rowIdx)
{
    if (rowIdx < 0 || static_cast<size_t>(rowIdx) >= variables_.size() || !codeEditor_) return;
    codeEditor_->insertTextAtCaret(variables_[static_cast<size_t>(rowIdx)].snippet);
}

void SceneShaderIdeDialog::runOrValidateNow()
{
    const std::string src = codeText();
    if (mode_ == IdeMode::GlslMultipass) {
        const auto prog = core::scene::GlslShaderTranspiler::transpile(src);
        std::string syntaxErr;
        bool valid = prog.valid && !prog.passes.empty();
        if (valid) {
            for (const auto& pass : prog.passes) {
                if (!runtime::OpenGl3DPbrShaders::validateGlsl330Syntax(pass.fragmentGlsl, syntaxErr)) {
                    const auto diags = core::scene::GlslShaderTranspiler::parseDriverErrorLog(pass, syntaxErr);
                    syntaxErr = diags.empty() ? syntaxErr : ("L" + std::to_string(diags.front().line1Based) + ": " + diags.front().message);
                    valid = false;
                    break;
                }
            }
        } else if (!prog.diagnostics.empty()) {
            syntaxErr = "L" + std::to_string(prog.diagnostics.front().line1Based) + ": " + prog.diagnostics.front().message;
        }
        hasError_ = !valid;
        if (valid) {
            diagnosticLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
            const auto summary = juce::String::formatted("OK: %d pass(es)%s%s%s",
                static_cast<int>(prog.passes.size()),
                prog.usesBufferA ? " [BufA]" : "",
                prog.usesBufferB ? " [BufB]" : "",
                prog.usesWave ? " [iWave]" : "");
            diagnosticLabel_.setText(summary, juce::dontSendNotification);
            consoleOutput_.setText("GLSL 330 transpiled cleanly (" + juce::String(prog.passes.back().fragmentGlsl.size()) + " bytes).");
        } else {
            diagnosticLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171));
            diagnosticLabel_.setText("Error: " + juce::String(syntaxErr), juce::dontSendNotification);
            consoleOutput_.setText("GLSL Diagnostic:\n" + juce::String(syntaxErr));
        }
    } else if (previewScriptWorker_) {
        previewScriptWorker_->submitScript(src, previewPhaseSec_, 1500);
        (void)previewScriptWorker_->waitUntilIdle(1800);
        const std::string err = previewScriptWorker_->lastError();
        const std::string logs = previewScriptWorker_->lastPrintLog();
        hasError_ = !err.empty() || previewScriptWorker_->timedOut();
        if (!hasError_) {
            diagnosticLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
            diagnosticLabel_.setText(
                juce::String::formatted("OK: %zu elements | out1=%.2f",
                    previewScriptWorker_->engine().canvas(1).elements.size(),
                    previewScriptWorker_->readOutput(1)),
                juce::dontSendNotification);
            consoleOutput_.setText(logs.empty() ? "(QuickJS executed cleanly with no console output)" : juce::String(logs));
        } else {
            diagnosticLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171));
            diagnosticLabel_.setText("JS Error: " + juce::String(err), juce::dontSendNotification);
            consoleOutput_.setText(juce::String(err) + (logs.empty() ? "" : "\n" + juce::String(logs)));
        }
    }
    previewPane_->repaint();
}

bool SceneShaderIdeDialog::applyChanges()
{
    runOrValidateNow();
    if (hasError_) return false;
    const std::string src = codeText();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint(mode_ == IdeMode::GlslMultipass ? "Edit Scene Shader" : "Edit Scene Script");
        if (targetNodeId_ != 0) {
            if (auto* n = doc.findNode(targetNodeId_)) {
                if (n->processor)
                    n->processor->setProgramSource(src);
                n->state["code"] = src;
            }
        }
        if (mode_ == IdeMode::GlslMultipass) {
            doc.scene().customFragmentShader = src;
            doc.scene().shaderPresetId = "custom";
            doc.scene().gpuShaderEnabled = true;
        }
    }
    if (onApplied_) onApplied_();
    return true;
}

bool SceneShaderIdeDialog::keyPressed(const juce::KeyPress& key)
{
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == juce::KeyPress::returnKey || key.getKeyCode() == '\n')) {
        runOrValidateNow();
        return true;
    }
    return false;
}

void SceneShaderIdeDialog::timerCallback()
{
    previewPhaseSec_ += 1.0f / 30.0f;
    if (previewPane_ && showVarsDrawer_)
        previewPane_->repaint();
}

int SceneShaderIdeDialog::getNumRows()
{
    return static_cast<int>(variables_.size());
}

void SceneShaderIdeDialog::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || static_cast<size_t>(rowNumber) >= variables_.size()) return;
    const auto& v = variables_[static_cast<size_t>(rowNumber)];
    g.fillAll(rowIsSelected ? juce::Colour(0xff18283c) : juce::Colour(0xff0f1620));
    g.setColour(juce::Colour(theme::kAccentCyan));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(v.label, 8, 2, width - 16, 15, juce::Justification::centredLeft, true);
    g.setColour(juce::Colour(0xff94a3b8));
    g.setFont(10.5f);
    g.drawText(v.hint, 8, 16, width - 16, height - 18, juce::Justification::centredLeft, true);
}

void SceneShaderIdeDialog::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    insertVariableSnippet(row);
}

void SceneShaderIdeDialog::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    insertVariableSnippet(row);
}

void SceneShaderIdeDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0d131a));
}

void SceneShaderIdeDialog::resized()
{
    auto area = getLocalBounds().reduced(10);
    auto top = area.removeFromTop(30);
    const bool narrow = (area.getWidth() < 820);
    modeBadge_.setBounds(top.removeFromLeft(narrow ? 94 : 114));
    top.removeFromLeft(6);
    presetBox_.setBounds(top.removeFromLeft(narrow ? 148 : 175));
    top.removeFromLeft(6);

    applyBtn_.setBounds(top.removeFromRight(narrow ? 66 : 76));
    top.removeFromRight(6);
    runBtn_.setBounds(top.removeFromRight(narrow ? 106 : 120));
    top.removeFromRight(6);
    varsToggleBtn_.setBounds(top.removeFromRight(narrow ? 78 : 90));
    top.removeFromRight(6);

    if (mode_ == IdeMode::GlslMultipass) {
        juce::Rectangle<int> passRow = (top.getWidth() >= 182)
            ? top
            : [&]() { area.removeFromTop(4); return area.removeFromTop(26); }();
        const int bw = std::min(52, std::max(40, (passRow.getWidth() - 9) / 4));
        passAllBtn_.setBounds(passRow.removeFromLeft(bw));
        passRow.removeFromLeft(3);
        passABtn_.setBounds(passRow.removeFromLeft(bw));
        passRow.removeFromLeft(3);
        passBBtn_.setBounds(passRow.removeFromLeft(bw));
        passRow.removeFromLeft(3);
        passImgBtn_.setBounds(passRow.removeFromLeft(bw));
    } else {
        passAllBtn_.setBounds({});
        passABtn_.setBounds({});
        passBBtn_.setBounds({});
        passImgBtn_.setBounds({});
    }

    area.removeFromTop(6);
    diagnosticLabel_.setBounds(area.removeFromTop(24));
    area.removeFromTop(6);

    if (showVarsDrawer_) {
        auto rightPane = area.removeFromRight(std::min(276, std::max(200, area.getWidth() / 3)));
        area.removeFromRight(8);
        previewPane_->setBounds(rightPane.removeFromTop(166));
        rightPane.removeFromTop(6);
        variablesList_.setBounds(rightPane);
    }

    consoleOutput_.setBounds(area.removeFromBottom(82));
    area.removeFromBottom(6);
    if (codeEditor_)
        codeEditor_->setBounds(area);
}

bool SceneShaderIdeDialog::verifyNonOverlappingLayout() const noexcept
{
    std::vector<const juce::Component*> comps = {
        &modeBadge_, &presetBox_, &varsToggleBtn_, &runBtn_, &applyBtn_,
        &diagnosticLabel_, &consoleOutput_, codeEditor_.get()
    };
    if (mode_ == IdeMode::GlslMultipass && passAllBtn_.getWidth() > 0) {
        comps.push_back(&passAllBtn_);
        comps.push_back(&passABtn_);
        comps.push_back(&passBBtn_);
        comps.push_back(&passImgBtn_);
    }
    if (showVarsDrawer_) {
        comps.push_back(previewPane_.get());
        comps.push_back(&variablesList_);
    }
    for (size_t i = 0; i < comps.size(); ++i) {
        if (!comps[i] || !comps[i]->isVisible() || comps[i]->getWidth() <= 0 || comps[i]->getHeight() <= 0)
            return false;
        for (size_t j = i + 1; j < comps.size(); ++j) {
            if (comps[i]->getBounds().intersects(comps[j]->getBounds()))
                return false;
        }
    }
    return true;
}

} // namespace plugit::editor
