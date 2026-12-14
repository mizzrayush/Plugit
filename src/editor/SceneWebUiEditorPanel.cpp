#include "plugit/editor/SceneWebUiEditorPanel.h"
#include "plugit/runtime/WebViewSceneHost.h"

namespace plugit::editor {

namespace {

void configureDarkCodeEditor(juce::CodeEditorComponent& ed)
{
    ed.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.2f, juce::Font::plain));
    ed.setColour(juce::CodeEditorComponent::backgroundColourId, juce::Colour(0xff0b1117u));
    ed.setColour(juce::CodeEditorComponent::defaultTextColourId, juce::Colour(0xffe6edf3u));
    ed.setColour(juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour(0xff101720u));
    ed.setColour(juce::CodeEditorComponent::lineNumberTextId, juce::Colour(0xff6e7681u));
    ed.setColour(juce::CaretComponent::caretColourId, juce::Colour(0xff38bdf8u));
    ed.setTabSize(2, true);

    juce::CodeEditorComponent::ColourScheme cs;
    cs.set("Error",             juce::Colour(0xffff7b72u));
    cs.set("Comment",           juce::Colour(0xff8b949eu));
    cs.set("Keyword",           juce::Colour(0xffff7b72u));
    cs.set("Operator",          juce::Colour(0xffc9d1d9u));
    cs.set("Identifier",        juce::Colour(0xffe6edf3u));
    cs.set("Integer",           juce::Colour(0xffa5d6ffu));
    cs.set("Float",             juce::Colour(0xffa5d6ffu));
    cs.set("String",            juce::Colour(0xff7ee787u));
    cs.set("Bracket",           juce::Colour(0xffd2a8ffu));
    cs.set("Punctuation",       juce::Colour(0xffc9d1d9u));
    cs.set("Preprocessor Text", juce::Colour(0xffffa657u));
    ed.setColourScheme(cs);
}

} // namespace

SceneWebUiEditorPanel::SceneWebUiEditorPanel(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    headerLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff22d3eeu));
    addAndMakeVisible(headerLbl_);

    const bool sdkOk = runtime::WebViewSceneHost::isWebView2SdkCompiled();
    sdkStatusLbl_.setText(sdkOk ? "WebView2 SDK Ready" : "Fallback Mode", juce::dontSendNotification);
    sdkStatusLbl_.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    sdkStatusLbl_.setJustificationType(juce::Justification::centredRight);
    sdkStatusLbl_.setColour(juce::Label::textColourId,
                            juce::Colour(sdkOk ? 0xff34d399u : 0xfffbbf24u));
    addAndMakeVisible(sdkStatusLbl_);

    useWebViewToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffe6edf3u));
    useWebViewToggle_.onClick = [this]() {
        if (!syncing_)
            applyToScene();
    };
    addAndMakeVisible(useWebViewToggle_);

    const auto& templates = starterTemplates();
    for (size_t i = 0; i < templates.size(); ++i)
        templateCombo_.addItem(templates[i].name, static_cast<int>(i) + 1);
    templateCombo_.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(templateCombo_);

    auto styleBtn = [this](juce::TextButton& b, uint32_t bg = 0xff1f2733u, uint32_t fg = 0xffe6edf3u) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
        addAndMakeVisible(b);
    };
    styleBtn(loadTemplateBtn_, 0xff182634u, 0xff38bdf8u);
    loadTemplateBtn_.onClick = [this]() {
        const int idx = templateCombo_.getSelectedId() - 1;
        const auto& ts = starterTemplates();
        if (idx >= 0 && static_cast<size_t>(idx) < ts.size())
            applyTemplateById(ts[static_cast<size_t>(idx)].id);
    };

    styleBtn(htmlTabBtn_);
    styleBtn(cssTabBtn_);
    styleBtn(jsTabBtn_);
    htmlTabBtn_.onClick = [this]() { setActiveTab(0); };
    cssTabBtn_.onClick  = [this]() { setActiveTab(1); };
    jsTabBtn_.onClick   = [this]() { setActiveTab(2); };

    styleBtn(applyReloadBtn_, 0xff103d52u, 0xff22d3eeu);
    applyReloadBtn_.onClick = [this]() { applyToScene(); };

    statusLbl_.setFont(juce::FontOptions(10.5f, juce::Font::plain));
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
    addAndMakeVisible(statusLbl_);

    htmlEditor_ = std::make_unique<juce::CodeEditorComponent>(htmlDoc_, &tokeniser_);
    cssEditor_  = std::make_unique<juce::CodeEditorComponent>(cssDoc_,  &tokeniser_);
    jsEditor_   = std::make_unique<juce::CodeEditorComponent>(jsDoc_,   &tokeniser_);
    configureDarkCodeEditor(*htmlEditor_);
    configureDarkCodeEditor(*cssEditor_);
    configureDarkCodeEditor(*jsEditor_);
    addChildComponent(*htmlEditor_);
    addChildComponent(*cssEditor_);
    addChildComponent(*jsEditor_);

    setActiveTab(0);
    refreshFromScene();
}

void SceneWebUiEditorPanel::setActiveTab(int tabIdx)
{
    activeTab_ = std::clamp(tabIdx, 0, 2);
    auto mark = [&](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(active ? 0xff103d52u : 0xff1e242eu));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(active ? 0xff22d3eeu : 0xff9ca3afu));
    };
    mark(htmlTabBtn_, activeTab_ == 0);
    mark(cssTabBtn_,  activeTab_ == 1);
    mark(jsTabBtn_,   activeTab_ == 2);
    if (htmlEditor_) htmlEditor_->setVisible(activeTab_ == 0);
    if (cssEditor_)  cssEditor_->setVisible(activeTab_ == 1);
    if (jsEditor_)   jsEditor_->setVisible(activeTab_ == 2);
}

void SceneWebUiEditorPanel::refreshFromScene()
{
    syncing_ = true;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        useWebViewToggle_.setToggleState(sc.useWebViewUi, juce::dontSendNotification);
        if (htmlDoc_.getAllContent().toStdString() != sc.webUiHtml)
            htmlDoc_.replaceAllContent(sc.webUiHtml);
        if (cssDoc_.getAllContent().toStdString() != sc.webUiCss)
            cssDoc_.replaceAllContent(sc.webUiCss);
        if (jsDoc_.getAllContent().toStdString() != sc.webUiJs)
            jsDoc_.replaceAllContent(sc.webUiJs);
    }
    syncing_ = false;
}

void SceneWebUiEditorPanel::applyToScene()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Edit WebView2 Scene UI");
        auto& sc = doc.scene();
        sc.useWebViewUi = useWebViewToggle_.getToggleState();
        sc.webUiHtml = htmlDoc_.getAllContent().toStdString();
        sc.webUiCss  = cssDoc_.getAllContent().toStdString();
        sc.webUiJs   = jsDoc_.getAllContent().toStdString();
    }
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
    statusLbl_.setText(useWebViewToggle_.getToggleState() ? "WebView2 Active" : "Native Canvas Active",
                       juce::dontSendNotification);
    if (onWebUiChanged)
        onWebUiChanged();
}

bool SceneWebUiEditorPanel::applyTemplateById(std::string_view id)
{
    const auto* tpl = findTemplate(id);
    if (!tpl)
        return false;
    syncing_ = true;
    useWebViewToggle_.setToggleState(true, juce::dontSendNotification);
    htmlDoc_.replaceAllContent(tpl->html);
    cssDoc_.replaceAllContent(tpl->css);
    jsDoc_.replaceAllContent(tpl->js);
    syncing_ = false;
    applyToScene();
    statusLbl_.setText("Loaded: " + juce::String(tpl->name), juce::dontSendNotification);
    return true;
}

void SceneWebUiEditorPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff141920u));
}

void SceneWebUiEditorPanel::resized()
{
    auto area = getLocalBounds().reduced(10, 8);
    auto top = area.removeFromTop(22);
    headerLbl_.setBounds(top.removeFromLeft(190));
    sdkStatusLbl_.setBounds(top);
    area.removeFromTop(6);

    useWebViewToggle_.setBounds(area.removeFromTop(24));
    area.removeFromTop(6);

    auto tplRow = area.removeFromTop(24);
    loadTemplateBtn_.setBounds(tplRow.removeFromRight(104));
    tplRow.removeFromRight(6);
    templateCombo_.setBounds(tplRow);
    area.removeFromTop(8);

    auto tabRow = area.removeFromTop(24);
    const int tw = std::max(54, (tabRow.getWidth() - 8) / 3);
    htmlTabBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(4);
    cssTabBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(4);
    jsTabBtn_.setBounds(tabRow);
    area.removeFromTop(6);

    auto footer = area.removeFromBottom(26);
    applyReloadBtn_.setBounds(footer.removeFromLeft(116));
    footer.removeFromLeft(8);
    statusLbl_.setBounds(footer);
    area.removeFromBottom(6);

    if (htmlEditor_) htmlEditor_->setBounds(area);
    if (cssEditor_)  cssEditor_->setBounds(area);
    if (jsEditor_)   jsEditor_->setBounds(area);
}

} // namespace plugit::editor
