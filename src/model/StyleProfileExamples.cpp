#include "plugit/model/StyleProfile.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace plugit::model {

const std::vector<BuiltinStyleExample>& StyleProfileParser::builtInExamples()
{
    static const std::vector<BuiltinStyleExample> kExamples = {
        {
            "dark_studio",
            "Dark studio",
            "Deep obsidian slate plates, crisp cyan telemetry LEDs, anodized brushed metal knobs.",
            "background: #0B0F14\n"
            "plates: #131B24\n"
            "text: #E6EDF3\n"
            "light: #22D3EE\n"
            "knobs: #38BDF8\n"
            "font: Inter\n"
            "look: Night\n\n"
            "Design clean high-contrast hardware plates with 1px subtle cyan-tinted borders.\n"
            "Group Oscillators left, Filters center, Modulation bottom, Master + Scope right.\n"
            "Prefer punchy modern studio dynamics and tight phase-coherent stereo imaging.\n"
        },
        {
            "warm_hardware",
            "Warm hardware",
            "Analog walnut/charcoal studio console, amber incandescent LEDs, creamy engraved labels.",
            "background: #17120E\n"
            "plates: #241B14\n"
            "text: #F7E8D0\n"
            "light: #F59E0B\n"
            "knobs: #D97706\n"
            "font: Space Grotesk\n"
            "look: Warm\n\n"
            "Build tactile analog hardware chassis with brass/amber illumination and warm bakelite dials.\n"
            "Favor tape saturation, slow analog drift, and warm rounded resonant shelving.\n"
        },
        {
            "light_and_flat",
            "Light and flat",
            "Nordic daylight matte aluminum finish, crisp high-contrast ink typography, cobalt accents.",
            "background: #E8EEF5\n"
            "plates: #F6F9FC\n"
            "text: #0F172A\n"
            "light: #0284C7\n"
            "knobs: #0369A1\n"
            "font: Inter\n"
            "look: Day\n\n"
            "Keep surfaces airy, matte-flat, and spacious with generous margins and crisp borders.\n"
            "Emphasize clean minimalist typography, tabular readouts, and transparent hi-fi DSP.\n"
        }
    };
    return kExamples;
}

StyleProfile StyleProfileParser::loadFromStyleFolder(const std::filesystem::path& styleFolder)
{
    std::error_code ec;
    StyleProfile empty;
    empty.folderPath = styleFolder;
    empty.folderName = styleFolder.empty() ? "None" : styleFolder.filename().string();

    if (styleFolder.empty() || !std::filesystem::exists(styleFolder, ec) || !std::filesystem::is_directory(styleFolder, ec)) {
        empty.folderExists = false;
        empty.warnings.push_back("folder not found");
        return empty;
    }

    const auto styleFile = styleFolder / "style.md";
    if (std::filesystem::exists(styleFile, ec) && std::filesystem::is_regular_file(styleFile, ec)) {
        std::ifstream ifs(styleFile, std::ios::binary);
        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        empty = parseStyleMarkdown(content, styleFolder);
    } else {
        empty.folderExists = true;
        empty.styleFileFound = false;
        empty.warnings.push_back("style.md missing in folder (using defaults + references)");
        deriveHarmoniousColors(empty);
    }

    empty.referenceAnalysis = ReferenceImageAnalyzer::analyzeFolderHeadless(styleFolder);
    if (empty.referenceAnalysis.valid && !empty.hasExplicitBackground && !empty.hasExplicitLight) {
        empty.backgroundColor = empty.referenceAnalysis.suggestedBackgroundArgb;
        empty.platesColor = empty.referenceAnalysis.suggestedPlateArgb;
        empty.lightColor = empty.referenceAnalysis.suggestedAccentArgb;
        empty.knobsColor = empty.referenceAnalysis.suggestedSecondaryAccentArgb;
        empty.textColor = empty.referenceAnalysis.suggestedTextArgb;
        deriveHarmoniousColors(empty);
    }
    return empty;
}

bool StyleProfileParser::createStyleFolderWithExample(
    const std::filesystem::path& targetFolder,
    std::string_view exampleId,
    std::string* errOut)
{
    std::error_code ec;
    std::filesystem::create_directories(targetFolder, ec);
    if (ec) {
        if (errOut) *errOut = "Cannot create style folder: " + ec.message();
        return false;
    }
    std::filesystem::create_directories(targetFolder / "references", ec);
    std::filesystem::create_directories(targetFolder / "examples", ec);

    const auto& examples = builtInExamples();
    for (const auto& ex : examples) {
        const auto exPath = targetFolder / "examples" / (ex.id + ".md");
        std::ofstream exOfs(exPath, std::ios::binary | std::ios::trunc);
        if (exOfs.is_open())
            exOfs << ex.styleMarkdownContent;
    }

    const BuiltinStyleExample* chosen = &examples.front();
    for (const auto& ex : examples) {
        if (ex.id == exampleId || ex.displayName == exampleId) {
            chosen = &ex;
            break;
        }
    }

    const auto stylePath = targetFolder / "style.md";
    std::ofstream ofs(stylePath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errOut) *errOut = "Cannot write style.md at target path.";
        return false;
    }
    ofs << chosen->styleMarkdownContent;
    ofs.close();
    return true;
}

} // namespace plugit::model
