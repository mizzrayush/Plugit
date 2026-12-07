#include "plugit/mcp/McpServer.h"
#include "plugit/export/ExportBuilder.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"

namespace plugit::mcp {

namespace {

model::AssistExecutionOptions buildAssistOpts(const nlohmann::json& args)
{
    model::AssistExecutionOptions opts;
    opts.effort = model::AssistEffortTier::Standard;
    const std::string eff = args.value("effort", "Standard");
    if (eff == "Quick") opts.effort = model::AssistEffortTier::Quick;
    else if (eff == "Crafted") opts.effort = model::AssistEffortTier::Crafted;

    const std::string sf = args.value("styleFolder", "");
    if (!sf.empty()) {
        opts.applyStyle = true;
        opts.activeStyle = model::StyleProfileParser::loadFromStyleFolder(std::filesystem::path(sf));
    }
    opts.recordUndo = false;
    return opts;
}

} // namespace

nlohmann::json McpServerSession::handleBuilderTools(const std::string& toolName, const nlohmann::json& args, bool& handled)
{
    handled = false;

    if (toolName == "plugit_create_instrument" || toolName == "plugit_create_fx") {
        handled = true;
        const bool isFx = (toolName == "plugit_create_fx");
        std::string prompt = args.value("prompt", isFx ? "Stereo FX Chain" : "Poly Synth");
        if (!isFx) {
            if (args.contains("topology") && args["topology"].is_string())
                prompt += " " + args["topology"].get<std::string>();
            if (args.contains("shape") && args["shape"].is_string())
                prompt += " " + args["shape"].get<std::string>();
            if (args.contains("voices") && !args["voices"].is_null()) {
                const int v = std::clamp(argInt(args, "voices", 8), 1, 32);
                if (v == 1) prompt += " monophonic";
                else prompt += " " + std::to_string(v) + " voices";
            }
            if (args.contains("fx")) {
                if (args["fx"].is_string()) {
                    prompt += " " + args["fx"].get<std::string>();
                } else if (args["fx"].is_array()) {
                    for (const auto& item : args["fx"]) {
                        if (item.is_string())
                            prompt += " " + item.get<std::string>();
                    }
                }
            }
            if (argBool(args, "autoPlay", false)) prompt += " autoplay";
        } else {
            if (args.contains("archetype") && args["archetype"].is_string())
                prompt += " " + args["archetype"].get<std::string>();
            if (args.contains("stages")) {
                if (args["stages"].is_string()) {
                    prompt += " " + args["stages"].get<std::string>();
                } else if (args["stages"].is_array()) {
                    for (const auto& st : args["stages"]) {
                        if (st.is_string())
                            prompt += " " + st.get<std::string>();
                    }
                }
            }
            prompt += " fx effect";
        }

        model::PatchDocument doc;
        const auto opts = buildAssistOpts(args);
        const auto rec = model::AssistEngine::executeOffline(doc, prompt, opts, registry_);
        const std::string baseName = args.value("name", rec.parsed.normalizedTitle);
        const auto outPath = resolveSafeOutputPath(baseName, "", ".plugit");
        std::string saveErr;
        if (!doc.saveToFile(outPath.string(), &saveErr))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Failed to save patch: " + saveErr}}}}};

        bool synced = false;
        if (argBool(args, "syncToStudio", false))
            synced = enqueueLiveStudioPatch(doc, "MCP: " + rec.parsed.normalizedTitle);

        nlohmann::json res = {
            {"path", outPath.string()},
            {"name", doc.name()},
            {"nodes", doc.nodes().size()},
            {"cables", doc.cables().size()},
            {"widgets", doc.scene().widgets.size()},
            {"sanityOk", rec.validation.sanity.compiledOk && rec.validation.sanity.finiteOutput},
            {"syncedToStudio", synced},
            {"summary", rec.summaryMarkdown}
        };
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    if (toolName == "plugit_edit_patch" || toolName == "plugit_restyle_patch") {
        handled = true;
        const std::string inPath = args.value("path", "");
        model::PatchDocument doc;
        std::string err;
        if (!doc.loadFromFile(inPath, registry_, &err))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Cannot load patch: " + err}}}}};

        const std::string rawInstruction = (toolName == "plugit_restyle_patch")
            ? ("restyle this open project " + args.value("prompt", ""))
            : args.value("instruction", "add reverb");
        std::string prompt = rawInstruction;
        const auto parsedCheck = model::AssistEngine::parsePrompt(rawInstruction, &doc);
        if (toolName == "plugit_edit_patch"
            && parsedCheck.action != model::AssistActionIntent::SurgicalEdit
            && parsedCheck.action != model::AssistActionIntent::RestylePanel) {
            prompt = "edit this open patch without rebuilding: " + rawInstruction;
        }

        const auto opts = buildAssistOpts(args);
        const auto rec = model::AssistEngine::executeOffline(doc, prompt, opts, registry_);

        const std::filesystem::path p(inPath);
        std::error_code ec;
        std::filesystem::path outPath = p.parent_path() / (p.stem().string() + "_edited.plugit");
        if (std::filesystem::exists(outPath, ec)) {
            for (int n = 2; n < 1000; ++n) {
                auto cand = p.parent_path() / (p.stem().string() + "_" + std::to_string(n) + "_edited.plugit");
                if (!std::filesystem::exists(cand, ec)) {
                    outPath = std::move(cand);
                    break;
                }
            }
        }
        if (!doc.saveToFile(outPath.string(), &err))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Failed saving edited patch: " + err}}}}};

        bool synced = false;
        if (argBool(args, "syncToStudio", false))
            synced = enqueueLiveStudioPatch(doc, "MCP Edit: " + prompt);

        nlohmann::json res = {
            {"editedPath", outPath.string()},
            {"nodesAdded", rec.diff.nodesAdded},
            {"cablesAdded", rec.diff.cablesAdded},
            {"widgetsStyled", rec.diff.widgetsStyled},
            {"syncedToStudio", synced},
            {"summary", rec.summaryMarkdown}
        };
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    if (toolName == "plugit_export_plugin") {
        handled = true;
        const std::string inPath = args.value("path", "");
        const std::string outDir = args.value("outDir", "");
        model::PatchDocument doc;
        std::string err;
        if (!doc.loadFromFile(inPath, registry_, &err))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Cannot load patch: " + err}}}}};

        exporter::ExportRequest req;
        req.outputDir = std::filesystem::path(outDir);
        const std::string reqName = args.value("name", "");
        if (!reqName.empty()) {
            auto cfg = doc.exportConfig();
            cfg.pluginName = reqName;
            req.overrideConfig = cfg;
        }
        const std::string fmts = args.value("formats", "VST3");
        req.formats.clear();
        if (fmts.find("Standalone") != std::string::npos) req.formats.push_back(exporter::ExportFormat::Standalone);
        if (fmts.find("VST3") != std::string::npos) req.formats.push_back(exporter::ExportFormat::VST3);
        if (fmts.find("CLAP") != std::string::npos) req.formats.push_back(exporter::ExportFormat::CLAP);
        if (fmts.find("AU") != std::string::npos) req.formats.push_back(exporter::ExportFormat::AU);
        if (req.formats.empty()) req.formats.push_back(exporter::ExportFormat::VST3);

        if (req.sdkRootDir.empty()) req.sdkRootDir = exporter::ExportBuilder::detectSdkRoot();
        if (req.depsCacheDir.empty()) req.depsCacheDir = exporter::ExportBuilder::detectDepsCache(req.sdkRootDir);

        const auto rep = exporter::ExportValidator::validate(doc, req);
        if (!rep.valid) {
            std::string errs;
            for (const auto& iss : rep.issues)
                errs += iss.code + ": " + iss.message + "; ";
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Export blocked: " + errs}}}}};
        }

        const bool codegenOnly = argBool(args, "codegenOnly", false);
        if (codegenOnly) {
            const auto gen = exporter::ManifestCodegen::generate(doc, rep, req);
            nlohmann::json res = {
                {"success", gen.success},
                {"stagingDir", gen.stagingDir.string()},
                {"requiredNodes", rep.usedNodeTypeIds.size()},
                {"codegenOnly", true},
                {"error", gen.errorMessage}
            };
            return {{"isError", !gen.success}, {"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
        }

        const auto buildRes = exporter::ExportBuilder::build(doc, req);
        nlohmann::json artArr = nlohmann::json::array();
        for (const auto& ap : buildRes.artifactPaths)
            artArr.push_back(ap.string());
        nlohmann::json res = {
            {"success", buildRes.success},
            {"outputDir", req.outputDir.string()},
            {"requiredNodes", rep.usedNodeTypeIds.size()},
            {"codegenOnly", false},
            {"artifacts", artArr},
            {"error", buildRes.errorMessage}
        };
        return {{"isError", !buildRes.success}, {"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    if (toolName == "plugit_write_patch_json") {
        handled = true;
        if (!args.contains("patchJson") || args["patchJson"].is_null())
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Missing required argument: patchJson"}}}}};

        nlohmann::json parsedJson;
        if (args["patchJson"].is_object()) {
            parsedJson = args["patchJson"];
        } else if (args["patchJson"].is_string()) {
            try {
                parsedJson = nlohmann::json::parse(args["patchJson"].get<std::string>());
            } catch (const std::exception& e) {
                return {{"isError", true}, {"content", {{{"type", "text"}, {"text", std::string("Invalid patchJson string: ") + e.what()}}}}};
            }
        } else {
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "patchJson must be a JSON object or JSON string"}}}}};
        }

        model::PatchDocument doc;
        if (!doc.fromJson(parsedJson, registry_))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Failed to deserialize PatchDocument JSON"}}}}};

        const bool autoRepair = argBool(args, "autoRepair", true);
        const auto rep = autoRepair
            ? model::PatchValidator::validateAndRepair(doc, registry_, true, 3)
            : model::PatchValidator::inspectOnly(doc, registry_);

        const std::string baseName = args.contains("name") && args["name"].is_string() && !args["name"].get<std::string>().empty()
            ? args["name"].get<std::string>()
            : (doc.name().empty() ? "mcp_custom_patch" : doc.name());
        const auto outPath = resolveSafeOutputPath(baseName, "", ".plugit");
        std::string saveErr;
        if (!doc.saveToFile(outPath.string(), &saveErr))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Failed to save patch: " + saveErr}}}}};

        bool synced = false;
        if (argBool(args, "syncToStudio", false))
            synced = enqueueLiveStudioPatch(doc, "MCP JSON: " + baseName);

        nlohmann::json res = {
            {"path", outPath.string()},
            {"name", doc.name()},
            {"nodes", doc.nodes().size()},
            {"cables", doc.cables().size()},
            {"widgets", doc.scene().widgets.size()},
            {"valid", rep.valid},
            {"errorCount", rep.errorCount},
            {"autoFixedCount", rep.autoFixedCount},
            {"sanityOk", rep.sanity.compiledOk && rep.sanity.finiteOutput},
            {"syncedToStudio", synced}
        };
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    return {};
}

} // namespace plugit::mcp
