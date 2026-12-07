#include "plugit/mcp/McpServer.h"
#include <iomanip>
#include <sstream>

namespace plugit::mcp {

namespace {

std::string hexArgb(uint32_t c)
{
    std::ostringstream oss;
    oss << "#" << std::hex << std::uppercase << std::setw(6) << std::setfill('0') << (c & 0xFFFFFFu);
    return oss.str();
}

} // namespace

nlohmann::json McpServerSession::listPromptsDescriptor()
{
    return nlohmann::json::array({
        {{"name", "build_instrument"},
         {"description", "Design and validate a custom Plugit Studio polyphonic instrument with Front Panel & style.md."},
         {"arguments", nlohmann::json::array({{{"name", "goal"}, {"description", "Sound character, voicing, and visual look"}, {"required", true}}})}},
        {{"name", "build_fx_rack"},
         {"description", "Compose a stereo multi-stage FX processor rack with top-level Dry/Wet macro."},
         {"arguments", nlohmann::json::array({{{"name", "goal"}, {"description", "Desired FX character & stages"}, {"required", true}}})}},
        {{"name", "build_3d_game_scene"},
         {"description", "Synthesize an Audio-Reactive 3D Physics Stage, GLSL Shader World, or QuickJS 2D Arcade Game."},
         {"arguments", nlohmann::json::array({{{"name", "concept"}, {"description", "Scene or interactive game mechanics"}, {"required", true}}})}},
        {{"name", "build_datit_dsp"},
         {"description", "Synthesize & validate a custom Datit v2 bytecode VM DSP processor or built-in Datit Library rack."},
         {"arguments", nlohmann::json::array({{{"name", "goal"}, {"description", "DSP algorithm or Datit module behavior"}, {"required", true}}})}},
        {{"name", "audit_and_fix_patch"},
         {"description", "Inspect an existing .plugit patch for missed clock pulses, unclosed VCA bleed, orphan 3D nodes, or syntax bugs."},
         {"arguments", nlohmann::json::array({{{"name", "path"}, {"description", "Path to .plugit file"}, {"required", true}}})}}
    });
}

nlohmann::json McpServerSession::resolvePromptGet(const std::string& promptName, const nlohmann::json& args) const
{
    std::string text;
    if (promptName == "build_instrument") {
        const std::string goal = args.value("goal", "warm keys synth");
        text = "Use plugit_search_docs and plugit_create_instrument to synthesize '" + goal
             + "' cleanly using real Plugit built-in nodes, then verify zero missed-clock-pulse or VCA bleed hazards via plugit_validate_patch.";
    } else if (promptName == "build_fx_rack") {
        const std::string goal = args.value("goal", "dub echo stereo tape rack");
        text = "Call plugit_create_fx with '" + goal + "' ensuring balanced wet/dry gain staging and valid 256-sample audio sanity.";
    } else if (promptName == "build_3d_game_scene") {
        const std::string conceptStr = args.value("concept", "3d orbits physics resonator stage");
        text = "Call plugit_create_scene_game with '" + conceptStr + "', linking every scene3d.* node cleanly into scene3d.view and validating QuickJS/GLSL.";
    } else if (promptName == "build_datit_dsp") {
        const std::string goal = args.value("goal", "wavefolder soft drive stereo datit vm");
        text = "Use plugit_search_docs (kind=datit) and call plugit_create_datit_patch for '" + goal
             + "', then verify DATIT_SYNTAX & 256-sample audio sanity.";
    } else if (promptName == "audit_and_fix_patch") {
        const std::string path = args.value("path", "");
        text = "Run plugit_inspect_patch followed by plugit_validate_patch (autoRepair=true) on '" + path
             + "'. Report all MISSED_CLOCK_PULSE, UNCLOSED_ENV, ORPHAN_3D_OBJECT, JS_SYNTAX, and GLSL_SYNTAX findings.";
    } else {
        return {{"description", "General Plugit Studio Patch Assistant"},
                {"messages", nlohmann::json::array({{{"role", "user"}, {"content", {{"type", "text"}, {"text", "Search Plugit node specs via plugit_search_docs before building any patch."}}}}})}};
    }

    return {
        {"description", "Prompt workflow for " + promptName},
        {"messages", nlohmann::json::array({
            {{"role", "user"}, {"content", {{"type", "text"}, {"text", text}}}}
        })}
    };
}

nlohmann::json McpServerSession::handleSceneAndStyleTools(const std::string& toolName, const nlohmann::json& args, bool& handled)
{
    handled = false;

    if (toolName == "plugit_create_scene_game") {
        handled = true;
        std::string prompt = args.value("prompt", "3d orbits physics shader stage");
        const std::string mode = args.value("mode", "");
        if (mode == "2d_game" || mode == "arcade") prompt += " 2d arcade quickjs game";
        else if (mode == "physics_3d" || mode == "orbits") prompt += " 3d orbits physics";
        else prompt += " 3d scene glsl shader";

        model::AssistExecutionOptions opts;
        opts.effort = model::AssistEffortTier::Crafted;
        opts.recordUndo = false;
        const std::string sf = args.value("styleFolder", "");
        if (!sf.empty()) {
            opts.applyStyle = true;
            opts.activeStyle = model::StyleProfileParser::loadFromStyleFolder(std::filesystem::path(sf));
        }

        model::PatchDocument doc;
        const auto rec = model::AssistEngine::executeOffline(doc, prompt, opts, registry_);
        const std::string baseName = args.value("name", rec.parsed.normalizedTitle);
        const auto outPath = resolveSafeOutputPath(baseName, "", ".plugit");
        std::string saveErr;
        if (!doc.saveToFile(outPath.string(), &saveErr))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Failed to save Scene/Game patch: " + saveErr}}}}};

        bool synced = false;
        if (argBool(args, "syncToStudio", false))
            synced = enqueueLiveStudioPatch(doc, "MCP Scene: " + rec.parsed.normalizedTitle);

        nlohmann::json res = {
            {"path", outPath.string()},
            {"title", doc.name()},
            {"nodes", doc.nodes().size()},
            {"cables", doc.cables().size()},
            {"widgets", doc.scene().widgets.size()},
            {"valid", rec.validation.valid},
            {"sanityOk", rec.validation.sanity.compiledOk && rec.validation.sanity.finiteOutput},
            {"syncedToStudio", synced},
            {"summary", rec.summaryMarkdown}
        };
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    if (toolName == "plugit_create_datit_patch") {
        handled = true;
        std::string prompt = args.value("prompt", "datit wavefolder drive stereo fx");
        if (prompt.find("datit") == std::string::npos)
            prompt = "datit " + prompt;

        model::AssistExecutionOptions opts;
        opts.effort = model::AssistEffortTier::Crafted;
        opts.recordUndo = false;
        const std::string sf = args.value("styleFolder", "");
        if (!sf.empty()) {
            opts.applyStyle = true;
            opts.activeStyle = model::StyleProfileParser::loadFromStyleFolder(std::filesystem::path(sf));
        }

        model::PatchDocument doc;
        auto intent = model::AssistEngine::parsePrompt(prompt, &doc);
        intent.action = model::AssistActionIntent::CreateDatitDsp;
        std::string explicitMod = args.value("moduleTypeId", "");
        if (explicitMod.empty())
            explicitMod = args.value("program", args.value("programId", ""));
        if (!explicitMod.empty())
            intent.datitModuleTypeId = explicitMod;
        if (args.contains("customVm") && !args["customVm"].is_null())
            intent.datitCustomVm = argBool(args, "customVm", intent.datitCustomVm);
        if (args.contains("isFx") && !args["isFx"].is_null())
            intent.datitIsFx = argBool(args, "isFx", intent.datitIsFx);

        const auto* matched73 = model::McpDocsIndex::findDatit73Program(
            !intent.datitModuleTypeId.empty() ? std::string_view(intent.datitModuleTypeId) : std::string_view(prompt));
        if (matched73 != nullptr && (intent.datitModuleTypeId.empty() || registry_.find(intent.datitModuleTypeId) == nullptr))
            intent.datitCustomVm = true;

        model::detail::buildDatitDspPatch(doc, intent, opts, registry_);
        const auto rep = model::PatchValidator::validateAndRepair(doc, registry_, true, 3);
        const std::string baseName = args.value("name", doc.name());
        const auto outPath = resolveSafeOutputPath(baseName, "", ".plugit");
        std::string saveErr;
        if (!doc.saveToFile(outPath.string(), &saveErr))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Failed to save Datit patch: " + saveErr}}}}};

        bool synced = false;
        if (argBool(args, "syncToStudio", false))
            synced = enqueueLiveStudioPatch(doc, "MCP Datit: " + doc.name());

        nlohmann::json res = {
            {"path", outPath.string()},
            {"title", doc.name()},
            {"programId", matched73 ? matched73->id : ""},
            {"customVm", intent.datitCustomVm},
            {"pluginRole", doc.meta().pluginRole},
            {"nodes", doc.nodes().size()},
            {"cables", doc.cables().size()},
            {"widgets", doc.scene().widgets.size()},
            {"valid", rep.valid},
            {"sanityOk", rep.sanity.compiledOk && rep.sanity.finiteOutput && rep.sanity.nonSilent},
            {"peak", rep.sanity.peakAmplitude},
            {"syncedToStudio", synced}
        };
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    if (toolName == "plugit_inspect_style") {
        handled = true;
        const std::string sf = args.value("styleFolder", "");
        const auto prof = model::StyleProfileParser::loadFromStyleFolder(std::filesystem::path(sf));
        nlohmann::json swatches = nlohmann::json::array();
        for (uint32_t c : prof.referenceAnalysis.dominantColorsArgb)
            swatches.push_back(hexArgb(c));

        nlohmann::json res = {
            {"folderName", prof.folderName},
            {"folderExists", prof.folderExists},
            {"styleFileFound", prof.styleFileFound},
            {"lookMode", prof.lookMode},
            {"fontName", prof.fontName},
            {"background", hexArgb(prof.backgroundColor)},
            {"plates", hexArgb(prof.platesColor)},
            {"text", hexArgb(prof.textColor)},
            {"light", hexArgb(prof.lightColor)},
            {"knobs", hexArgb(prof.knobsColor)},
            {"rulesChars", prof.rulesText.size()},
            {"rulesTruncated", prof.rulesTruncated},
            {"imagesAnalyzed", prof.referenceAnalysis.imagesAnalyzed},
            {"referenceSwatches", swatches},
            {"warnings", prof.warnings}
        };
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    return {};
}

nlohmann::json McpServerSession::generateClientConfigJson(std::string_view mcpExecutablePath)
{
    const std::string exeStr = mcpExecutablePath.empty() ? "plugit-mcp" : std::string(mcpExecutablePath);
    return {
        {"mcpServers", {
            {"plugit-docs", {
                {"command", exeStr},
                {"args", {"--stdio"}}
            }}
        }}
    };
}

} // namespace plugit::mcp
