#include "plugit/editor/SceneLookStudioPanel.h"
#include "plugit/runtime/ShaderPresets.h"
#include <algorithm>

namespace plugit::editor {

void SceneLookStudioPanel::notifyMutated(bool refreshSelf)
{
    if (refreshSelf)
        refreshFromScene();
    if (onLookChanged)
        onLookChanged();
}

void SceneLookStudioPanel::populateParamChoices()
{
    paramRefs_.clear();
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = processor_.patchDocument();

    auto collectFromDoc = [&](const model::PatchDocument& d, const std::string& pfx) {
        for (const auto& n : d.nodes()) {
            if (!n.processor) continue;
            for (const auto& pd : n.processor->getParameters()) {
                if (!pd.id) continue;
                ParamRef pr;
                pr.nodeId = n.id;
                pr.paramName = pd.id;
                pr.minVal = pd.minValue;
                pr.maxVal = std::max(pd.minValue + 1.0e-4f, pd.maxValue);
                pr.skew = pd.skew > 0.0f ? pd.skew : 1.0f;
                pr.displayLabel = pfx + (n.label.empty() ? n.typeId : n.label) + " / " + (pd.displayName ? pd.displayName : pd.id);
                paramRefs_.push_back(std::move(pr));
            }
        }
    };
    collectFromDoc(doc, "");
    for (const auto& n : doc.nodes()) {
        if (n.subgraph)
            collectFromDoc(*n.subgraph, "[" + (n.label.empty() ? n.typeId : n.label) + "] ");
    }

    for (auto& cb : uParamCombos_) {
        cb.clear(juce::dontSendNotification);
        cb.addItem("(Unbound)", 1);
        for (size_t i = 0; i < paramRefs_.size(); ++i)
            cb.addItem(paramRefs_[i].displayLabel, static_cast<int>(i) + 2);
    }
}

void SceneLookStudioPanel::updateColorSwatchButtons()
{
    uint32_t cols[5]{};
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        cols[0] = sc.backgroundColor;
        cols[1] = sc.plateColor;
        cols[2] = sc.accentColor;
        cols[3] = sc.textColor;
        cols[4] = sc.dockColor;
    }
    for (int i = 0; i < 5; ++i) {
        const juce::Colour c(cols[i]);
        const juce::Colour fg = c.getPerceivedBrightness() > 0.55f ? juce::Colours::black : juce::Colours::white;
        colorSwatchBtns_[static_cast<size_t>(i)].setColour(juce::TextButton::buttonColourId, c);
        colorSwatchBtns_[static_cast<size_t>(i)].setColour(juce::TextButton::textColourOffId, fg);
    }
}

void SceneLookStudioPanel::openColorPickerForToken(int tokenIdx, juce::Button& anchor)
{
    uint32_t curCol = 0xff111827u;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Edit Look Color Token");
        const auto& sc = doc.scene();
        if (tokenIdx == 0) curCol = sc.backgroundColor;
        else if (tokenIdx == 1) curCol = sc.plateColor;
        else if (tokenIdx == 2) curCol = sc.accentColor;
        else if (tokenIdx == 3) curCol = sc.textColor;
        else if (tokenIdx == 4) curCol = sc.dockColor;
    }

    auto selector = std::make_unique<juce::ColourSelector>(
        juce::ColourSelector::showColourAtTop | juce::ColourSelector::showSliders | juce::ColourSelector::showColourspace);
    selector->setSize(270, 250);
    selector->setCurrentColour(juce::Colour(curCol), juce::dontSendNotification);
    if (activeSelector_)
        activeSelector_->removeChangeListener(&colorRelay_);
    activeSelector_ = selector.get();

    juce::Component::SafePointer<SceneLookStudioPanel> safeThis(this);
    colorRelay_.onChanged = [safeThis, tokenIdx](juce::Colour col) {
        if (!safeThis) return;
        const uint32_t argb = col.getARGB();
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& sc = safeThis->processor_.patchDocument().scene();
            if (tokenIdx == 0) sc.backgroundColor = argb;
            else if (tokenIdx == 1) sc.plateColor = argb;
            else if (tokenIdx == 2) { sc.accentColor = argb; sc.knobsColor = argb; }
            else if (tokenIdx == 3) sc.textColor = argb;
            else if (tokenIdx == 4) sc.dockColor = argb;
        }
        safeThis->updateColorSwatchButtons();
        safeThis->notifyMutated(false);
    };
    selector->addChangeListener(&colorRelay_);
    juce::CallOutBox::launchAsynchronously(std::move(selector), anchor.getScreenBounds(), nullptr);
}

void SceneLookStudioPanel::writeUniformBinding(uint32_t uniformIdx, int selectedComboId)
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Bind GLSL Shader Uniform");
        auto& binds = doc.scene().shaderUniformBindings;
        binds.erase(
            std::remove_if(binds.begin(), binds.end(), [uniformIdx](const model::ShaderUniformBinding& b) {
                return b.uniformIndex == uniformIdx;
            }),
            binds.end());
        const int idx = selectedComboId - 2;
        if (idx >= 0 && static_cast<size_t>(idx) < paramRefs_.size()) {
            const auto& pr = paramRefs_[static_cast<size_t>(idx)];
            binds.push_back(model::ShaderUniformBinding{
                uniformIdx, pr.nodeId, pr.paramName, pr.minVal, pr.maxVal, pr.skew});
        }
    }
    notifyMutated(false);
}

bool SceneLookStudioPanel::applyLookById(const std::string& id)
{
    for (const auto& entry : looks_) {
        if (entry.id == id) {
            bool ok = false;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                ok = model::LookLibraryStore::applyLookEntryToDocument(processor_.patchDocument(), entry, true);
            }
            if (ok) {
                activeLookId_ = entry.id;
                statusToastLbl_.setText("Applied: " + juce::String(entry.name), juce::dontSendNotification);
                notifyMutated(true);
            }
            return ok;
        }
    }
    return false;
}

bool SceneLookStudioPanel::saveCurrentLookPack(const std::string& name, const std::string& category, const std::string& desc)
{
    const std::string cleanName = name.empty() ? "Custom Look" : name;
    const std::string cleanCat = category.empty() ? "User" : category;
    bool ok = false;
    std::filesystem::path savedPath;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        ok = model::LookLibraryStore::saveUserLook(
            userLooksDir_, cleanName, cleanCat, desc.empty() ? "Saved in Scene Look Studio" : desc,
            processor_.patchDocument(), &savedPath);
    }
    if (ok) {
        refreshLookCards();
        statusToastLbl_.setText("Saved .pluglook: " + juce::String(cleanName), juce::dontSendNotification);
    }
    return ok;
}

bool SceneLookStudioPanel::importFontFile(const juce::File& fontFile)
{
    if (!fontFile.existsAsFile())
        return false;
    juce::MemoryBlock mb;
    if (!fontFile.loadFileAsData(mb) || mb.getSize() < 12)
        return false;
    const std::string b64 = juce::Base64::toBase64(mb.getData(), mb.getSize()).toStdString();
    const std::string fontStem = fontFile.getFileNameWithoutExtension().toStdString();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Import Custom Font (.ttf/.otf)");
        doc.scene().customFontDataBase64 = b64;
        doc.scene().customFontName = fontStem;
        doc.scene().fontName = "PlugitCustom";
    }
    statusToastLbl_.setText("Font: " + juce::String(fontStem), juce::dontSendNotification);
    notifyMutated(true);
    return true;
}

bool SceneLookStudioPanel::embedBackgroundImageFile(const juce::File& imageFile)
{
    if (!imageFile.existsAsFile())
        return false;
    juce::MemoryBlock mb;
    if (!imageFile.loadFileAsData(mb) || mb.getSize() < 8)
        return false;
    const std::string imgB64 = juce::Base64::toBase64(mb.getData(), mb.getSize()).toStdString();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Embed Background Image");
        doc.scene().backgroundImageDataBase64 = imgB64;
        doc.scene().backgroundImagePath.clear();
    }
    statusToastLbl_.setText("Embedded: " + imageFile.getFileName(), juce::dontSendNotification);
    notifyMutated(true);
    return true;
}

bool SceneLookStudioPanel::compileAndApplyGlslFromEditor()
{
    const auto src = glslDoc_.getAllContent().toStdString();
    const auto res = runtime::ShaderPresets::validateFragmentSource(src);
    if (!res.valid) {
        shaderStatusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171u));
        shaderStatusLbl_.setText("Err: " + juce::String(res.errorMessage), juce::dontSendNotification);
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Apply Live GLSL Shader");
        doc.scene().customFragmentShader = src;
        doc.scene().shaderPresetId = "custom";
        doc.scene().gpuShaderEnabled = true;
    }
    shaderStatusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
    shaderStatusLbl_.setText("GLSL Live Applied", juce::dontSendNotification);
    notifyMutated(true);
    return true;
}

void SceneLookStudioPanel::wireCallbacks()
{
    saveLookPackBtn_.onClick = [this]() {
        saveCurrentLookPack(
            lookNameEdit_.getText().trim().toStdString(),
            lookCategoryCombo_.getText().toStdString());
    };

    loadLookFileBtn_.onClick = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Load .pluglook v2 Bundle", juce::File(userLooksDir_.string()), "*.pluglook");
        juce::Component::SafePointer<SceneLookStudioPanel> safeThis(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (!f.existsAsFile()) return;
                const auto j = nlohmann::json::parse(f.loadFileAsString().toStdString(), nullptr, false);
                if (!j.is_object()) return;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    safeThis->processor_.patchDocument().applyLookBundleJson(j, true);
                }
                safeThis->notifyMutated(true);
            });
    };

    exportLookFileBtn_.onClick = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Export .pluglook v2 Bundle", juce::File(userLooksDir_.string()), "*.pluglook");
        juce::Component::SafePointer<SceneLookStudioPanel> safeThis(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (f == juce::File{}) return;
                nlohmann::json j;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    j = safeThis->processor_.patchDocument().exportLookBundleJson();
                }
                f.replaceWithText(j.dump(2));
            });
    };

    auto bindComboStr = [this](juce::ComboBox& cb, auto fn) {
        cb.onChange = [this, &cb, fn]() {
            if (syncing_) return;
            const std::string val = cb.getText().toStdString();
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& doc = processor_.patchDocument();
                doc.commitHistoryCheckpoint("Edit Look Token");
                fn(doc.scene(), val);
            }
            notifyMutated(false);
        };
    };
    bindComboStr(layoutStyleCombo_,   [](model::SceneModel& s, const std::string& v) { s.layoutStyle = v; });
    bindComboStr(headerStyleCombo_,   [](model::SceneModel& s, const std::string& v) { s.headerStyle = v; });
    bindComboStr(dockPosCombo_,       [](model::SceneModel& s, const std::string& v) { s.dockPosition = v; });
    bindComboStr(fontCombo_,          [](model::SceneModel& s, const std::string& v) { s.fontName = v; });
    bindComboStr(knobStyleCombo_,     [](model::SceneModel& s, const std::string& v) { s.knobStyle = v; });
    bindComboStr(sliderStyleCombo_,   [](model::SceneModel& s, const std::string& v) { s.sliderStyle = v; });
    bindComboStr(toggleStyleCombo_,   [](model::SceneModel& s, const std::string& v) { s.toggleStyle = v; });
    bindComboStr(keyboardStyleCombo_, [](model::SceneModel& s, const std::string& v) { s.keyboardStyle = v; });
    bindComboStr(meterStyleCombo_,    [](model::SceneModel& s, const std::string& v) { s.meterStyle = v; });

    auto bindToggle = [this](juce::ToggleButton& tb, auto fn) {
        tb.onClick = [this, &tb, fn]() {
            if (syncing_) return;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& doc = processor_.patchDocument();
                doc.commitHistoryCheckpoint("Toggle Look Flag");
                fn(doc.scene(), tb.getToggleState());
            }
            notifyMutated(false);
        };
    };
    bindToggle(showPlatesToggle_,  [](model::SceneModel& s, bool v) { s.showSectionPlates = v; });
    bindToggle(uppercaseToggle_,   [](model::SceneModel& s, bool v) { s.uppercaseLabels = v; });
    bindToggle(woodCheeksToggle_,   [](model::SceneModel& s, bool v) { s.hasWoodCheeks = v; });
    bindToggle(gpuShaderToggle_,    [](model::SceneModel& s, bool v) { s.gpuShaderEnabled = v; });
    bindToggle(cornerScrewsToggle_, [](model::SceneModel& s, bool v) { s.cornerScrews = v; });
    bindToggle(bevelChromeToggle_,  [](model::SceneModel& s, bool v) { s.bevelChrome = v; });

    auto bindSlider = [this](juce::Slider& sl, auto fn) {
        sl.onValueChange = [this, &sl, fn]() {
            if (syncing_) return;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                fn(processor_.patchDocument().scene(), static_cast<float>(sl.getValue()));
            }
            notifyMutated(false);
        };
    };
    bindSlider(dockSizeSlider_,       [](model::SceneModel& s, float v) { s.dockSizePx = v; });
    bindSlider(borderRadiusSlider_,   [](model::SceneModel& s, float v) { s.borderRadiusPx = v; });
    bindSlider(borderOpacitySlider_,  [](model::SceneModel& s, float v) { s.borderOpacity = v; });
    bindSlider(letterTrackingSlider_, [](model::SceneModel& s, float v) { s.letterTracking = v; });

    importFontBtn_.onClick = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Import Custom Font (.ttf / .otf)", juce::File(), "*.ttf;*.otf");
        juce::Component::SafePointer<SceneLookStudioPanel> safeThis(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (safeThis) safeThis->importFontFile(fc.getResult());
            });
    };

    for (int i = 0; i < 5; ++i)
        colorSwatchBtns_[static_cast<size_t>(i)].onClick = [this, i]() { openColorPickerForToken(i, colorSwatchBtns_[static_cast<size_t>(i)]); };

    embedBgBtn_.onClick = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Embed Panel Artwork (PNG/JPG)", juce::File(), "*.png;*.jpg;*.jpeg");
        juce::Component::SafePointer<SceneLookStudioPanel> safeThis(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (safeThis) safeThis->embedBackgroundImageFile(fc.getResult());
            });
    };

    clearBgBtn_.onClick = [this]() {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.commitHistoryCheckpoint("Clear Panel Artwork");
            doc.scene().backgroundImageDataBase64.clear();
            doc.scene().backgroundImagePath.clear();
        }
        notifyMutated(true);
    };

    bgModeCombo_.onChange = [this]() {
        if (syncing_) return;
        const int mode = std::max(0, bgModeCombo_.getSelectedId() - 1);
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().scene().backgroundImageMode = mode;
        }
        notifyMutated(false);
    };

    shaderPresetCombo_.onChange = [this]() {
        if (syncing_) return;
        const int idx = shaderPresetCombo_.getSelectedId() - 1;
        const auto& shCat = runtime::ShaderPresets::catalog();
        std::string src;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.commitHistoryCheckpoint("Select Shader Preset");
            if (idx >= 0 && static_cast<size_t>(idx) < shCat.size()) {
                doc.scene().shaderPresetId = shCat[static_cast<size_t>(idx)].id;
                src = shCat[static_cast<size_t>(idx)].fragmentSource;
            } else {
                doc.scene().shaderPresetId = "custom";
                src = doc.scene().customFragmentShader;
            }
        }
        if (!src.empty())
            glslDoc_.replaceAllContent(src);
        shaderStatusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399u));
        shaderStatusLbl_.setText("Preset Active", juce::dontSendNotification);
        notifyMutated(false);
    };

    compileShaderBtn_.onClick = [this]() { compileAndApplyGlslFromEditor(); };

    for (uint32_t ui = 0; ui < 8; ++ui) {
        uParamCombos_[ui].onChange = [this, ui]() {
            if (!syncing_)
                writeUniformBinding(ui, uParamCombos_[ui].getSelectedId());
        };
    }
}

} // namespace plugit::editor
