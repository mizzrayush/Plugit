#include "plugit/editor/ReferenceImageDecoder.h"
#include <algorithm>
#include <vector>

namespace plugit::editor {

model::StyleProfile ReferenceImageDecoder::loadStyleFolderWithJuceImages(
    const std::filesystem::path& styleFolder)
{
    model::StyleProfile prof = model::StyleProfileParser::loadFromStyleFolder(styleFolder);
    if (!prof.folderExists)
        return prof;

    const auto paths = model::ReferenceImageAnalyzer::findSortedReferenceImages(styleFolder);
    if (paths.empty())
        return prof;

    std::vector<std::vector<uint8_t>> ownedBuffers;
    std::vector<model::ReferenceImageAnalyzer::RgbaImageSpan> spans;
    std::vector<std::filesystem::path> decodedPaths;

    for (const auto& p : paths) {
        const juce::File f(juce::String(p.string()));
        if (!f.existsAsFile())
            continue;
        juce::Image img = juce::ImageFileFormat::loadFrom(f);
        if (!img.isValid())
            continue;

        // Downscale cleanly to <= 64x64 before K-Means palette & edge-density analysis (6.76)
        const int targetW = std::min(64, std::max(1, img.getWidth()));
        const int targetH = std::min(64, std::max(1, img.getHeight()));
        if (img.getWidth() > 64 || img.getHeight() > 64)
            img = img.rescaled(targetW, targetH, juce::Graphics::mediumResamplingQuality);
        img = img.convertedToFormat(juce::Image::ARGB);

        std::vector<uint8_t> rgba(static_cast<size_t>(targetW) * static_cast<size_t>(targetH) * 4u, 255u);
        const juce::Image::BitmapData bd(img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < targetH; ++y) {
            for (int x = 0; x < targetW; ++x) {
                const auto c = bd.getPixelColour(x, y);
                const size_t di = (static_cast<size_t>(y) * static_cast<size_t>(targetW) + static_cast<size_t>(x)) * 4u;
                rgba[di + 0] = c.getRed();
                rgba[di + 1] = c.getGreen();
                rgba[di + 2] = c.getBlue();
                rgba[di + 3] = c.getAlpha();
            }
        }
        ownedBuffers.push_back(std::move(rgba));
        spans.push_back({ownedBuffers.back().data(), static_cast<uint32_t>(targetW), static_cast<uint32_t>(targetH)});
        decodedPaths.push_back(p);
    }

    if (!spans.empty()) {
        prof.referenceAnalysis = model::ReferenceImageAnalyzer::analyzeRgbaImages(spans, std::move(decodedPaths));
        if (prof.referenceAnalysis.valid && !prof.hasExplicitBackground && !prof.hasExplicitLight) {
            prof.backgroundColor = prof.referenceAnalysis.suggestedBackgroundArgb;
            prof.platesColor = prof.referenceAnalysis.suggestedPlateArgb;
            prof.lightColor = prof.referenceAnalysis.suggestedAccentArgb;
            prof.knobsColor = prof.referenceAnalysis.suggestedSecondaryAccentArgb;
            prof.textColor = prof.referenceAnalysis.suggestedTextArgb;
            model::StyleProfileParser::deriveHarmoniousColors(prof);
        }
    }
    return prof;
}

} // namespace plugit::editor
