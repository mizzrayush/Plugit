#include "plugit/editor/MaterialBrowserDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace plugit::editor {
namespace {

using namespace plugit::core::scene;

const char* presetDisplayName(PbrMaterialPreset p) noexcept
{
    static constexpr const char* kNames[17] = {
        "Gold", "Silver", "Chrome", "Copper", "Brass", "Iron",
        "Plastic", "Rubber", "Glass", "Ceramic", "Wood", "Marble",
        "Bricks", "Tiles", "Concrete", "Neon", "Lamp"
    };
    const int idx = std::clamp(static_cast<int>(p), 0, 16);
    return kNames[idx];
}

MaterialBrowserDialog::Category categoryForPreset(PbrMaterialPreset p) noexcept
{
    switch (p) {
    case PbrMaterialPreset::Gold:
    case PbrMaterialPreset::Silver:
    case PbrMaterialPreset::Chrome:
    case PbrMaterialPreset::Copper:
    case PbrMaterialPreset::Brass:
    case PbrMaterialPreset::Iron:
        return MaterialBrowserDialog::Category::Metals;
    case PbrMaterialPreset::Plastic:
    case PbrMaterialPreset::Rubber:
    case PbrMaterialPreset::Glass:
    case PbrMaterialPreset::Ceramic:
        return MaterialBrowserDialog::Category::Dielectrics;
    case PbrMaterialPreset::Wood:
    case PbrMaterialPreset::Marble:
    case PbrMaterialPreset::Bricks:
    case PbrMaterialPreset::Tiles:
    case PbrMaterialPreset::Concrete:
        return MaterialBrowserDialog::Category::Architectural;
    case PbrMaterialPreset::Neon:
    case PbrMaterialPreset::Lamp:
    default:
        return MaterialBrowserDialog::Category::Emissive;
    }
}

std::string toLowerCopy(std::string_view s)
{
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

} // namespace

class MaterialBrowserDialog::SpherePreviewPane final : public juce::Component {
public:
    explicit SpherePreviewPane(MaterialBrowserDialog& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        g.setColour(juce::Colour(0xff0b1117));
        g.fillRoundedRectangle(b, 8.0f);

        if (owner_.showBackdrop_) {
            juce::Colour cTop(0xff1b263b), cBot(0xff0b1018);
            if (owner_.envPreset_ == BuiltinHdrPreset::SunsetHorizon) { cTop = juce::Colour(0xff7c2d12); cBot = juce::Colour(0xff1e1b4b); }
            else if (owner_.envPreset_ == BuiltinHdrPreset::MidnightNeon) { cTop = juce::Colour(0xff0f172a); cBot = juce::Colour(0xff3b0764); }
            else if (owner_.envPreset_ == BuiltinHdrPreset::AlpineOvercast) { cTop = juce::Colour(0xff475569); cBot = juce::Colour(0xff1e293b); }
            juce::ColourGradient grad(cTop.withAlpha(0.75f), b.getX(), b.getY(), cBot, b.getX(), b.getBottom(), false);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(b.reduced(1.5f), 7.0f);
        }

        const int s = std::clamp(std::min(getWidth(), getHeight()) - 14, 64, 196);
        const auto img = owner_.processor_.liveSceneRuntime().renderMaterialSpherePreview(
            owner_.editedMat_, std::nullopt, s, owner_.sphereYawDeg_ + owner_.envRotationDeg_, owner_.envIntensity_);
        if (img.isValid()) {
            const float dx = b.getCentreX() - s * 0.5f;
            const float dy = b.getCentreY() - s * 0.5f;
            g.drawImage(img, dx, dy, static_cast<float>(s), static_cast<float>(s), 0, 0, s, s);
        }

        g.setColour(juce::Colours::white.withAlpha(0.7f));
        g.setFont(11.0f);
        g.drawText(juce::String(presetDisplayName(owner_.editedMat_.preset)) + "  (Drag to Orbit)",
                   b.reduced(8.0f).removeFromBottom(16.0f), juce::Justification::centredLeft);

        g.setColour(juce::Colour(0xff2b384c));
        g.drawRoundedRectangle(b.reduced(0.5f), 8.0f, 1.0f);
    }

    void mouseDown(const juce::MouseEvent& e) override { lastDragX_ = e.position.x; }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const float dx = e.position.x - lastDragX_;
        lastDragX_ = e.position.x;
        owner_.sphereYawDeg_ += dx * 1.1f;
        repaint();
    }

private:
    MaterialBrowserDialog& owner_;
    float lastDragX_ = 0.0f;
};

class MaterialBrowserDialog::PresetGridPane final : public juce::Component {
public:
    explicit PresetGridPane(MaterialBrowserDialog& owner) : owner_(owner) {}

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff0b1016));
        const int cols = std::max(2, getWidth() / 128);
        const int cardW = (getWidth() - 12 - (cols - 1) * 8) / cols;
        constexpr int cardH = 104;

        for (size_t i = 0; i < owner_.filteredPresets_.size(); ++i) {
            const int col = static_cast<int>(i) % cols;
            const int row = static_cast<int>(i) / cols;
            const juce::Rectangle<float> card(
                static_cast<float>(6 + col * (cardW + 8)),
                static_cast<float>(6 + row * (cardH + 8)),
                static_cast<float>(cardW),
                static_cast<float>(cardH));
            const auto p = owner_.filteredPresets_[i];
            const bool sel = (p == owner_.editedMat_.preset);

            g.setColour(sel ? juce::Colour(0xff14293d) : juce::Colour(0xff121923));
            g.fillRoundedRectangle(card, 7.0f);
            g.setColour(sel ? juce::Colour(theme::kAccentCyan) : juce::Colour(0xff273447));
            g.drawRoundedRectangle(card, 7.0f, sel ? 1.8f : 1.0f);

            const auto& thumb = owner_.thumbnailForPreset(p);
            if (thumb.isValid()) {
                const float tw = 56.0f;
                g.drawImage(thumb, card.getCentreX() - tw * 0.5f, card.getY() + 8.0f, tw, tw,
                            0, 0, thumb.getWidth(), thumb.getHeight());
            }
            const auto desc = calibratedPbrPreset(p);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            g.drawText(presetDisplayName(p), card.withTop(card.getBottom() - 34.0f).withHeight(16.0f), juce::Justification::centred);
            g.setColour(juce::Colour(0xff94a3b8));
            g.setFont(10.0f);
            g.drawText(juce::String::formatted("M:%.1f R:%.2f", desc.metallic, desc.roughness),
                       card.withTop(card.getBottom() - 18.0f).withHeight(14.0f), juce::Justification::centred);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const int cols = std::max(2, getWidth() / 128);
        const int cardW = (getWidth() - 12 - (cols - 1) * 8) / cols;
        constexpr int cardH = 104;
        for (size_t i = 0; i < owner_.filteredPresets_.size(); ++i) {
            const int col = static_cast<int>(i) % cols;
            const int row = static_cast<int>(i) / cols;
            const juce::Rectangle<float> card(
                static_cast<float>(6 + col * (cardW + 8)),
                static_cast<float>(6 + row * (cardH + 8)),
                static_cast<float>(cardW),
                static_cast<float>(cardH));
            if (card.contains(e.position)) {
                owner_.selectPreset(owner_.filteredPresets_[i]);
                return;
            }
        }
    }

    void updateDesiredSize(int vw)
    {
        const int w = std::max(260, vw);
        const int cols = std::max(2, w / 128);
        const int rows = std::max(1, (static_cast<int>(owner_.filteredPresets_.size()) + cols - 1) / cols);
        setSize(w, std::max(240, 12 + rows * 112));
    }

private:
    MaterialBrowserDialog& owner_;
};

MaterialBrowserDialog::MaterialBrowserDialog(
    runtime::PlugitAudioProcessor& processor,
    uint64_t targetNodeId,
    std::function<void()> onApplied)
    : processor_(processor)
    , targetNodeId_(targetNodeId)
    , onApplied_(std::move(onApplied))
{
    editedMat_ = calibratedPbrPreset(PbrMaterialPreset::Chrome);
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (targetNodeId_ != 0) {
            if (const auto* n = processor_.patchDocument().findNode(targetNodeId_)) {
                if (auto it = n->params.find("preset"); it != n->params.end())
                    editedMat_ = calibratedPbrPreset(static_cast<PbrMaterialPreset>(std::clamp(static_cast<int>(it->second), 0, 16)));
                if (auto it = n->params.find("metallic"); it != n->params.end()) editedMat_.metallic = it->second;
                if (auto it = n->params.find("roughness"); it != n->params.end()) editedMat_.roughness = it->second;
                if (auto it = n->params.find("emission"); it != n->params.end()) editedMat_.emissionIntensity = it->second;
                if (auto it = n->params.find("clearcoat"); it != n->params.end()) editedMat_.clearcoat = it->second;
                if (auto it = n->params.find("transmission"); it != n->params.end()) editedMat_.transmission = it->second;
                if (auto it = n->params.find("ior"); it != n->params.end()) editedMat_.ior = it->second;
            }
        }
        for (const auto& n : processor_.patchDocument().nodes()) {
            if (n.typeId == "scene3d.env_map" && (targetNodeId_ == 0 || n.id == targetNodeId_)) {
                if (auto it = n.params.find("exposure"); it != n.params.end()) envIntensity_ = it->second;
                if (auto it = n.params.find("turn"); it != n.params.end()) envRotationDeg_ = it->second + 180.0f;
                if (auto it = n.params.find("blur"); it != n.params.end()) envBlur_ = it->second;
                if (auto it = n.params.find("preset"); it != n.params.end())
                    envPreset_ = static_cast<BuiltinHdrPreset>(std::clamp(static_cast<int>(std::round(it->second)), 0, 3));
                if (auto it = n.params.find("showBackdrop"); it != n.params.end()) showBackdrop_ = (it->second >= 0.5f);
                if (n.processor && !n.processor->getProgramSource().empty())
                    customHdrPath_ = std::string(n.processor->getProgramSource());
                break;
            }
        }
    }

    spherePane_ = std::make_unique<SpherePreviewPane>(*this);
    addAndMakeVisible(*spherePane_);

    envPresetBox_.addItem("Studio Softbox", 1);
    envPresetBox_.addItem("Sunset Horizon", 2);
    envPresetBox_.addItem("Midnight Neon", 3);
    envPresetBox_.addItem("Alpine Overcast", 4);
    envPresetBox_.setSelectedId(1, juce::dontSendNotification);
    envPresetBox_.onChange = [this]() {
        envPreset_ = static_cast<BuiltinHdrPreset>(std::clamp(envPresetBox_.getSelectedId() - 1, 0, 3));
        spherePane_->repaint();
    };
    addAndMakeVisible(envPresetBox_);

    loadHdrBtn_.onClick = [this]() {
        juce::Component::SafePointer<MaterialBrowserDialog> safeThis(this);
        fileChooser_ = std::make_unique<juce::FileChooser>("Select Radiance .hdr Environment Map", juce::File(), "*.hdr");
        auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
        fileChooser_->launchAsync(flags, [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (f.existsAsFile()) {
                safeThis->customHdrPath_ = f.getFullPathName().toStdString();
                safeThis->spherePane_->repaint();
            }
        });
    };
    addAndMakeVisible(loadHdrBtn_);

    backdropBtn_.setToggleState(showBackdrop_, juce::dontSendNotification);
    backdropBtn_.onClick = [this]() { showBackdrop_ = backdropBtn_.getToggleState(); spherePane_->repaint(); };
    addAndMakeVisible(backdropBtn_);

    struct SliderSpec { const char* name; double lo, hi, step, val; };
    static constexpr SliderSpec kSpecs[9] = {
        {"Env Rot",     0.0, 360.0, 1.0,  0.0},
        {"Env Int",     0.1,   4.0, 0.05, 1.0},
        {"Env Blur",    0.0,   1.0, 0.02, 0.15},
        {"Metallic",    0.0,   1.0, 0.01, 1.0},
        {"Roughness",   0.02,  1.0, 0.01, 0.15},
        {"Clearcoat",   0.0,   1.0, 0.01, 0.0},
        {"Transmis",    0.0,   1.0, 0.01, 0.0},
        {"IOR",         1.0,   2.5, 0.01, 1.5},
        {"Emission",    0.0,  10.0, 0.1,  0.0},
    };
    for (int i = 0; i < 9; ++i) {
        auto& ls = sliders_[static_cast<size_t>(i)];
        ls.label.setText(kSpecs[i].name, juce::dontSendNotification);
        ls.label.setFont(11.0f);
        ls.label.setColour(juce::Label::textColourId, juce::Colour(0xffcbd5e1));
        addAndMakeVisible(ls.label);

        ls.slider.setSliderStyle(juce::Slider::LinearHorizontal);
        ls.slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 46, 18);
        ls.slider.setRange(kSpecs[i].lo, kSpecs[i].hi, kSpecs[i].step);
        ls.slider.setValue(kSpecs[i].val, juce::dontSendNotification);
        ls.slider.onValueChange = [this]() { updateMaterialFromSliders(); };
        addAndMakeVisible(ls.slider);
    }

    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    applyBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    applyBtn_.onClick = [this]() { applyToTargetNode(); };
    addAndMakeVisible(applyBtn_);

    savePresetBtn_.onClick = [this]() {
        juce::Component::SafePointer<MaterialBrowserDialog> safeThis(this);
        fileChooser_ = std::make_unique<juce::FileChooser>("Save Custom Material Preset", juce::File(), "*.plugmat");
        auto flags = juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting;
        fileChooser_->launchAsync(flags, [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (f != juce::File())
                (void)safeThis->saveCustomPresetToFile(f.hasFileExtension(".plugmat") ? f : f.withFileExtension("plugmat"));
        });
    };
    addAndMakeVisible(savePresetBtn_);

    searchBox_.setTextToShowWhenEmpty("Search 17 PBR presets...", juce::Colour(0xff64748b));
    searchBox_.onTextChange = [this]() { rebuildFilteredList(); };
    addAndMakeVisible(searchBox_);

    for (size_t i = 0; i < catButtons_.size(); ++i) {
        catButtons_[i].setClickingTogglesState(false);
        catButtons_[i].onClick = [this, i]() { setCategoryFilter(static_cast<Category>(i)); };
        addAndMakeVisible(catButtons_[i]);
    }

    gridContent_ = std::make_unique<PresetGridPane>(*this);
    cardViewport_.setViewedComponent(gridContent_.get(), false);
    cardViewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(cardViewport_);

    syncSlidersFromMaterial();
    rebuildFilteredList();
    setSize(940, 620);
}

MaterialBrowserDialog::~MaterialBrowserDialog() = default;

void MaterialBrowserDialog::launch(
    runtime::PlugitAudioProcessor& processor,
    uint64_t targetNodeId,
    juce::Component* relativeTo,
    std::function<void()> onApplied)
{
    juce::DialogWindow::LaunchOptions opts;
    opts.dialogTitle = "PBR Material & HDR Environment IBL Browser";
    opts.dialogBackgroundColour = juce::Colour(0xff0d131a);
    opts.content.setOwned(new MaterialBrowserDialog(processor, targetNodeId, std::move(onApplied)));
    opts.componentToCentreAround = relativeTo;
    opts.resizable = true;
    opts.useNativeTitleBar = true;
    opts.launchAsync();
}

const juce::Image& MaterialBrowserDialog::thumbnailForPreset(PbrMaterialPreset p)
{
    const size_t idx = static_cast<size_t>(std::clamp(static_cast<int>(p), 0, 16));
    if (!sphereThumbs_[idx].isValid())
        sphereThumbs_[idx] = processor_.liveSceneRuntime().renderMaterialSpherePreview(
            calibratedPbrPreset(p), std::nullopt, 64, 35.0f, 1.0f);
    return sphereThumbs_[idx];
}

void MaterialBrowserDialog::selectPreset(PbrMaterialPreset preset)
{
    editedMat_ = calibratedPbrPreset(preset);
    syncSlidersFromMaterial();
    if (spherePane_) spherePane_->repaint();
    if (gridContent_) gridContent_->repaint();
}

void MaterialBrowserDialog::setCategoryFilter(Category cat)
{
    activeCat_ = cat;
    rebuildFilteredList();
}

void MaterialBrowserDialog::setSearchText(const std::string& query)
{
    searchBox_.setText(query, juce::dontSendNotification);
    rebuildFilteredList();
}

void MaterialBrowserDialog::setEnvControls(BuiltinHdrPreset hdrPreset, bool showBackdrop, float rotDeg, float intensity, float blur)
{
    envPreset_ = hdrPreset;
    showBackdrop_ = showBackdrop;
    envRotationDeg_ = rotDeg;
    envIntensity_ = intensity;
    envBlur_ = blur;
    envPresetBox_.setSelectedId(static_cast<int>(hdrPreset) + 1, juce::dontSendNotification);
    backdropBtn_.setToggleState(showBackdrop, juce::dontSendNotification);
    sliders_[0].slider.setValue(rotDeg, juce::dontSendNotification);
    sliders_[1].slider.setValue(intensity, juce::dontSendNotification);
    sliders_[2].slider.setValue(blur, juce::dontSendNotification);
    if (spherePane_) spherePane_->repaint();
}

void MaterialBrowserDialog::syncSlidersFromMaterial()
{
    sliders_[3].slider.setValue(editedMat_.metallic, juce::dontSendNotification);
    sliders_[4].slider.setValue(editedMat_.roughness, juce::dontSendNotification);
    sliders_[5].slider.setValue(editedMat_.clearcoat, juce::dontSendNotification);
    sliders_[6].slider.setValue(editedMat_.transmission, juce::dontSendNotification);
    sliders_[7].slider.setValue(editedMat_.ior, juce::dontSendNotification);
    sliders_[8].slider.setValue(editedMat_.emissionIntensity, juce::dontSendNotification);
}

void MaterialBrowserDialog::updateMaterialFromSliders()
{
    envRotationDeg_ = static_cast<float>(sliders_[0].slider.getValue());
    envIntensity_   = static_cast<float>(sliders_[1].slider.getValue());
    envBlur_        = static_cast<float>(sliders_[2].slider.getValue());
    editedMat_.metallic          = static_cast<float>(sliders_[3].slider.getValue());
    editedMat_.roughness         = static_cast<float>(sliders_[4].slider.getValue());
    editedMat_.clearcoat         = static_cast<float>(sliders_[5].slider.getValue());
    editedMat_.transmission      = static_cast<float>(sliders_[6].slider.getValue());
    editedMat_.ior               = static_cast<float>(sliders_[7].slider.getValue());
    editedMat_.emissionIntensity = static_cast<float>(sliders_[8].slider.getValue());
    if (spherePane_) spherePane_->repaint();
}

void MaterialBrowserDialog::rebuildFilteredList()
{
    filteredPresets_.clear();
    const std::string q = toLowerCopy(searchBox_.getText().toStdString());
    for (int i = 0; i < 17; ++i) {
        const auto p = static_cast<PbrMaterialPreset>(i);
        if (activeCat_ != Category::All && categoryForPreset(p) != activeCat_)
            continue;
        if (!q.empty() && toLowerCopy(presetDisplayName(p)).find(q) == std::string::npos)
            continue;
        filteredPresets_.push_back(p);
    }
    if (gridContent_) {
        gridContent_->updateDesiredSize(std::max(260, cardViewport_.getWidth() - 12));
        gridContent_->repaint();
    }
}

void MaterialBrowserDialog::applyToTargetNode()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Apply Material & HDR IBL");
        if (targetNodeId_ != 0) {
            if (auto* target = doc.findNode(targetNodeId_)) {
                if (target->typeId == "scene3d.material") {
                    doc.setNodeParam(target->id, "preset", static_cast<float>(editedMat_.preset), false);
                    doc.setNodeParam(target->id, "metallic", editedMat_.metallic, false);
                    doc.setNodeParam(target->id, "roughness", editedMat_.roughness, false);
                    doc.setNodeParam(target->id, "emission", editedMat_.emissionIntensity, false);
                    doc.setNodeParam(target->id, "clearcoat", editedMat_.clearcoat, false);
                    doc.setNodeParam(target->id, "transmission", editedMat_.transmission, false);
                    doc.setNodeParam(target->id, "ior", editedMat_.ior, false);
                } else if (target->typeId == "scene3d.env_map") {
                    doc.setNodeParam(target->id, "exposure", envIntensity_, false);
                    doc.setNodeParam(target->id, "turn", envRotationDeg_ - 180.0f, false);
                    doc.setNodeParam(target->id, "blur", envBlur_, false);
                    doc.setNodeParam(target->id, "preset", static_cast<float>(static_cast<int>(envPreset_)), false);
                    doc.setNodeParam(target->id, "showBackdrop", showBackdrop_ ? 1.0f : 0.0f, false);
                    if (!customHdrPath_.empty() && target->processor)
                        target->processor->setProgramSource(customHdrPath_);
                }
            }
        }
        // Also update any scene3d.env_map in patch if found
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene3d.env_map") {
                doc.setNodeParam(n.id, "exposure", envIntensity_, false);
                doc.setNodeParam(n.id, "turn", envRotationDeg_ - 180.0f, false);
                doc.setNodeParam(n.id, "blur", envBlur_, false);
                doc.setNodeParam(n.id, "preset", static_cast<float>(static_cast<int>(envPreset_)), false);
                doc.setNodeParam(n.id, "showBackdrop", showBackdrop_ ? 1.0f : 0.0f, false);
                if (!customHdrPath_.empty()) {
                    if (auto* mn = doc.findNode(n.id); mn && mn->processor)
                        mn->processor->setProgramSource(customHdrPath_);
                }
            }
        }
    }
    if (onApplied_) onApplied_();
}

bool MaterialBrowserDialog::saveCustomPresetToFile(const juce::File& file) const
{
    nlohmann::json j = {
        {"preset", static_cast<int>(editedMat_.preset)},
        {"metallic", editedMat_.metallic},
        {"roughness", editedMat_.roughness},
        {"clearcoat", editedMat_.clearcoat},
        {"transmission", editedMat_.transmission},
        {"ior", editedMat_.ior},
        {"emission", editedMat_.emissionIntensity},
        {"envPreset", static_cast<int>(envPreset_)},
        {"showBackdrop", showBackdrop_},
        {"envRotationDeg", envRotationDeg_},
        {"envIntensity", envIntensity_},
        {"envBlur", envBlur_},
        {"customHdrPath", customHdrPath_}
    };
    return file.replaceWithText(j.dump(2));
}

bool MaterialBrowserDialog::loadCustomPresetFromFile(const juce::File& file)
{
    if (!file.existsAsFile()) return false;
    try {
        const auto j = nlohmann::json::parse(file.loadFileAsString().toStdString());
        if (j.contains("preset"))
            editedMat_ = calibratedPbrPreset(static_cast<PbrMaterialPreset>(std::clamp(j["preset"].get<int>(), 0, 16)));
        if (j.contains("metallic")) editedMat_.metallic = j["metallic"].get<float>();
        if (j.contains("roughness")) editedMat_.roughness = j["roughness"].get<float>();
        if (j.contains("clearcoat")) editedMat_.clearcoat = j["clearcoat"].get<float>();
        if (j.contains("transmission")) editedMat_.transmission = j["transmission"].get<float>();
        if (j.contains("ior")) editedMat_.ior = j["ior"].get<float>();
        if (j.contains("emission")) editedMat_.emissionIntensity = j["emission"].get<float>();
        if (j.contains("envPreset"))
            envPreset_ = static_cast<BuiltinHdrPreset>(std::clamp(j["envPreset"].get<int>(), 0, 3));
        if (j.contains("showBackdrop")) showBackdrop_ = j["showBackdrop"].get<bool>();
        if (j.contains("envRotationDeg")) envRotationDeg_ = j["envRotationDeg"].get<float>();
        if (j.contains("envIntensity")) envIntensity_ = j["envIntensity"].get<float>();
        if (j.contains("envBlur")) envBlur_ = j["envBlur"].get<float>();
        if (j.contains("customHdrPath")) customHdrPath_ = j["customHdrPath"].get<std::string>();

        setEnvControls(envPreset_, showBackdrop_, envRotationDeg_, envIntensity_, envBlur_);
        syncSlidersFromMaterial();
        if (spherePane_) spherePane_->repaint();
        if (gridContent_) gridContent_->repaint();
        return true;
    } catch (...) {
        return false;
    }
}

void MaterialBrowserDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0d131a));
}

void MaterialBrowserDialog::resized()
{
    auto area = getLocalBounds().reduced(10);
    const int leftW = (area.getWidth() >= 860) ? 336 : 284;
    auto left = area.removeFromLeft(leftW);
    area.removeFromLeft(10);

    const int sphereH = std::max(140, std::min(196, left.getHeight() - 336));
    spherePane_->setBounds(left.removeFromTop(sphereH));
    left.removeFromTop(6);

    auto hdrRow = left.removeFromTop(24);
    loadHdrBtn_.setBounds(hdrRow.removeFromRight(92));
    hdrRow.removeFromRight(6);
    envPresetBox_.setBounds(hdrRow);
    left.removeFromTop(4);

    backdropBtn_.setBounds(left.removeFromTop(22));
    left.removeFromTop(4);

    auto bottomRow = left.removeFromBottom(28);
    savePresetBtn_.setBounds(bottomRow.removeFromRight(106));
    bottomRow.removeFromRight(6);
    applyBtn_.setBounds(bottomRow);
    left.removeFromBottom(6);

    const int rowH = std::max(20, left.getHeight() / 9);
    for (int i = 0; i < 9; ++i) {
        auto r = left.removeFromTop(rowH);
        sliders_[static_cast<size_t>(i)].label.setBounds(r.removeFromLeft(74));
        sliders_[static_cast<size_t>(i)].slider.setBounds(r);
    }

    auto rightTop = area.removeFromTop(28);
    const int sw = std::min(190, std::max(110, area.getWidth() / 3));
    searchBox_.setBounds(rightTop.removeFromLeft(sw));
    rightTop.removeFromLeft(6);
    const int btnW = std::max(44, (rightTop.getWidth() - 12) / 5);
    for (size_t i = 0; i < catButtons_.size(); ++i) {
        catButtons_[i].setBounds(rightTop.removeFromLeft(btnW));
        if (i + 1 < catButtons_.size()) rightTop.removeFromLeft(3);
    }
    area.removeFromTop(8);
    cardViewport_.setBounds(area);
    if (gridContent_)
        gridContent_->updateDesiredSize(std::max(260, area.getWidth() - 16));
}

bool MaterialBrowserDialog::verifyNonOverlappingLayout() const noexcept
{
    std::vector<const juce::Component*> comps = {
        spherePane_.get(), &envPresetBox_, &loadHdrBtn_, &backdropBtn_, &applyBtn_, &savePresetBtn_,
        &searchBox_, &cardViewport_
    };
    for (const auto& ls : sliders_) {
        comps.push_back(&ls.label);
        comps.push_back(&ls.slider);
    }
    for (const auto& cb : catButtons_) comps.push_back(&cb);

    for (size_t i = 0; i < comps.size(); ++i) {
        if (!comps[i] || comps[i]->getWidth() <= 0 || comps[i]->getHeight() <= 0)
            return false;
        for (size_t j = i + 1; j < comps.size(); ++j) {
            if (comps[i]->getBounds().intersects(comps[j]->getBounds()))
                return false;
        }
    }
    return true;
}

} // namespace plugit::editor
