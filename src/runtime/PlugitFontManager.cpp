#include "plugit/runtime/PlugitFontManager.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

namespace embedded_fonts {
extern const unsigned char kRobotoRegularTtf[];
extern const size_t kRobotoRegularTtfSize;
extern const unsigned char kPlugitPixelTtf[];
extern const size_t kPlugitPixelTtfSize;
} // namespace embedded_fonts

namespace {

uint64_t fnv1a64(std::string_view s) noexcept
{
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : s) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

PlugitFontManager& PlugitFontManager::instance()
{
    static PlugitFontManager inst;
    return inst;
}

juce::Typeface::Ptr PlugitFontManager::getBundledSans()
{
    std::lock_guard<std::mutex> lock(mu_);
    if (!sansTypeface_) {
        sansTypeface_ = juce::Typeface::createSystemTypefaceFor(
            embedded_fonts::kRobotoRegularTtf, embedded_fonts::kRobotoRegularTtfSize);
    }
    return sansTypeface_;
}

juce::Typeface::Ptr PlugitFontManager::getBundledPixel()
{
    std::lock_guard<std::mutex> lock(mu_);
    if (!pixelTypeface_) {
        pixelTypeface_ = juce::Typeface::createSystemTypefaceFor(
            embedded_fonts::kPlugitPixelTtf, embedded_fonts::kPlugitPixelTtfSize);
    }
    return pixelTypeface_;
}

juce::Typeface::Ptr PlugitFontManager::resolveCustomFontFromBase64(const std::string& base64Data)
{
    if (base64Data.size() < 32)
        return {};
    const uint64_t key = fnv1a64(base64Data);
    std::lock_guard<std::mutex> lock(mu_);
    if (auto it = customCache_.find(key); it != customCache_.end())
        return it->second;

    juce::MemoryOutputStream mos;
    const bool decodedStd = juce::Base64::convertFromBase64(mos, juce::String(base64Data));
    juce::Typeface::Ptr tf;
    if (decodedStd && mos.getDataSize() >= 64) {
        tf = juce::Typeface::createSystemTypefaceFor(mos.getData(), mos.getDataSize());
    } else {
        juce::MemoryBlock juceEnc;
        if (juceEnc.fromBase64Encoding(juce::String(base64Data)) && juceEnc.getSize() >= 64)
            tf = juce::Typeface::createSystemTypefaceFor(juceEnc.getData(), juceEnc.getSize());
    }
    if (tf != nullptr) {
        if (customCache_.size() > 16)
            customCache_.clear();
        customCache_[key] = tf;
    }
    return tf;
}

juce::Font PlugitFontManager::makeFont(const model::SceneModel* scene,
                                       float sizePx,
                                       bool bold,
                                       float overrideTracking)
{
    if (scene == nullptr)
        return makeFontByName("PlugitSans", sizePx, bold, overrideTracking >= 0.0f ? overrideTracking : 0.0f);

    const float trk = (overrideTracking >= 0.0f) ? overrideTracking : scene->letterTracking;
    return makeFontByName(scene->fontName, sizePx, bold, trk, scene->customFontDataBase64);
}

juce::Font PlugitFontManager::makeFontByName(const std::string& fontName,
                                             float sizePx,
                                             bool bold,
                                             float tracking,
                                             const std::string& customFontBase64)
{
    const float h = std::max(7.0f, sizePx);
    const float trk = std::clamp(tracking, -0.05f, 0.5f);

    if (!customFontBase64.empty() && (fontName == "Custom" || fontName == "PlugitCustom" || fontName.find(".ttf") != std::string::npos || fontName.find(".otf") != std::string::npos || fontName.rfind("custom:", 0) == 0)) {
        if (auto ctf = resolveCustomFontFromBase64(customFontBase64))
            return juce::Font(juce::FontOptions(ctf).withHeight(h).withKerningFactor(trk));
    }

    if (fontName == "PlugitPixel" || fontName == "Pixel") {
        if (auto ptf = getBundledPixel())
            return juce::Font(juce::FontOptions(ptf).withHeight(h).withKerningFactor(trk > 0.0f ? trk : 0.04f));
    }

    if (fontName == "PlugitMono" || fontName == "JetBrains Mono" || fontName == "Mono") {
        return juce::Font(juce::FontOptions(
            juce::Font::getDefaultMonospacedFontName(), h, bold ? juce::Font::bold : juce::Font::plain)
            .withKerningFactor(trk));
    }

    if (fontName.empty() || fontName == "Inter" || fontName == "PlugitSans" || fontName == "PlugitDisplay" || fontName == "Roboto") {
        if (auto stf = getBundledSans())
            return juce::Font(juce::FontOptions(stf).withHeight(h).withKerningFactor(trk));
        return juce::Font(juce::FontOptions(
            "Roboto", h, bold ? juce::Font::bold : juce::Font::plain)
            .withFallbacks({"Inter", "Segoe UI", juce::Font::getDefaultSansSerifFontName()})
            .withKerningFactor(trk));
    }

    return juce::Font(juce::FontOptions(
        juce::String(fontName), h, bold ? juce::Font::bold : juce::Font::plain)
        .withKerningFactor(trk));
}

void PlugitFontManager::drawTrackedText(juce::Graphics& g,
                                        const juce::String& text,
                                        juce::Rectangle<float> bounds,
                                        const juce::Font& font,
                                        juce::Justification just,
                                        float trackingEm)
{
    if (text.isEmpty())
        return;
    juce::Font f = font;
    if (trackingEm > 0.001f)
        f = f.withExtraKerningFactor(trackingEm);
    g.setFont(f);
    g.drawText(text, bounds, just, true);
}

} // namespace plugit::runtime
