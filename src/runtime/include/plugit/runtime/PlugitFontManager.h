#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/model/SceneModel.h"
#include <mutex>
#include <string>
#include <unordered_map>

namespace plugit::runtime {

class PlugitFontManager {
public:
    static PlugitFontManager& instance();

    [[nodiscard]] juce::Typeface::Ptr getBundledSans();
    [[nodiscard]] juce::Typeface::Ptr getBundledPixel();
    [[nodiscard]] juce::Typeface::Ptr resolveCustomFontFromBase64(const std::string& base64Data);

    [[nodiscard]] juce::Font makeFont(const model::SceneModel* scene,
                                      float sizePx,
                                      bool bold = false,
                                      float overrideTracking = -1.0f);

    [[nodiscard]] juce::Font makeFontByName(const std::string& fontName,
                                            float sizePx,
                                            bool bold = false,
                                            float tracking = 0.0f,
                                            const std::string& customFontBase64 = {});

    static void drawTrackedText(juce::Graphics& g,
                                const juce::String& text,
                                juce::Rectangle<float> bounds,
                                const juce::Font& font,
                                juce::Justification just,
                                float trackingEm = 0.0f);

private:
    PlugitFontManager() = default;

    std::mutex mu_;
    juce::Typeface::Ptr sansTypeface_;
    juce::Typeface::Ptr pixelTypeface_;
    std::unordered_map<uint64_t, juce::Typeface::Ptr> customCache_;
};

} // namespace plugit::runtime
