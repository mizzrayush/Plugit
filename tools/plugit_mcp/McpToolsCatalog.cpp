#include "plugit/mcp/McpServer.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace plugit::mcp {

nlohmann::json McpServerSession::handleCatalogTools(const std::string& toolName, const nlohmann::json& args, bool& handled)
{
    handled = false;

    if (toolName == "plugit_search_docs") {
        handled = true;
        const std::string query = args.value("query", "");
        const std::string kind = args.value("kind", "all");
        const size_t limit = static_cast<size_t>(std::clamp(argInt(args, "limit", 15), 1, 50));
        const auto hits = model::McpDocsIndex::searchAll(registry_, query, kind, limit);
        nlohmann::json jHits = nlohmann::json::array();
        for (const auto& h : hits) {
            jHits.push_back({{"kind", h.kind}, {"id", h.id}, {"title", h.title}, {"category", h.category}, {"summary", h.summary}});
        }
        return {{"content", {{{"type", "text"}, {"text", jHits.dump(2)}}}}, {"structuredContent", {{"hits", jHits}}}};
    }

    if (toolName == "plugit_get_node_spec") {
        handled = true;
        const std::string tid = args.value("typeId", "");
        const auto d = model::McpDocsIndex::describeNode(registry_, tid);
        if (d.typeId.empty())
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Node not found: " + tid}}}}};
        nlohmann::json j = {
            {"typeId", d.typeId}, {"displayName", d.displayName}, {"category", d.category},
            {"ports", d.ports}, {"parameters", d.parameters}
        };
        return {{"content", {{{"type", "text"}, {"text", j.dump(2)}}}}, {"structuredContent", j}};
    }

    if (toolName == "plugit_inspect_patch") {
        handled = true;
        const std::string path = args.value("path", "");
        model::PatchDocument doc;
        std::string err;
        if (!doc.loadFromFile(path, registry_, &err))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Cannot load patch: " + err}}}}};
        const auto outline = model::AssistEngine::buildStructuralOutline(doc);
        return {{"content", {{{"type", "text"}, {"text", outline.dump(2)}}}}, {"structuredContent", outline}};
    }

    if (toolName == "plugit_validate_patch") {
        handled = true;
        const std::string path = args.value("path", "");
        const bool repair = argBool(args, "autoRepair", true);
        model::PatchDocument doc;
        std::string err;
        if (!doc.loadFromFile(path, registry_, &err))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Cannot load patch: " + err}}}}};
        const auto rep = repair
            ? model::PatchValidator::validateAndRepair(doc, registry_, true, 3)
            : model::PatchValidator::inspectOnly(doc, registry_);
        bool savedOk = false;
        std::string saveErr;
        if (repair && rep.autoFixedCount > 0)
            savedOk = doc.saveToFile(path, &saveErr);
        nlohmann::json jDiags = nlohmann::json::array();
        for (const auto& d : rep.diagnostics) {
            jDiags.push_back({{"code", d.code}, {"nodeId", d.nodeId}, {"line", d.line1Based}, {"message", d.message}, {"autoFixed", d.autoFixed}});
        }
        nlohmann::json res = {
            {"valid", rep.valid},
            {"errorCount", rep.errorCount},
            {"warningCount", rep.warningCount},
            {"autoFixedCount", rep.autoFixedCount},
            {"saved", savedOk},
            {"sanityCompiled", rep.sanity.compiledOk},
            {"sanityFinite", rep.sanity.finiteOutput},
            {"sanityNonSilent", rep.sanity.nonSilent},
            {"sanityRms", rep.sanity.rmsLevel},
            {"diagnostics", jDiags}
        };
        if (!saveErr.empty())
            res["saveError"] = saveErr;
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    if (toolName == "plugit_diff_patches") {
        handled = true;
        const std::string pathA = args.value("pathA", "");
        const std::string pathB = args.value("pathB", "");
        model::PatchDocument a, b;
        std::string err;
        if (!a.loadFromFile(pathA, registry_, &err) || !b.loadFromFile(pathB, registry_, &err))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Cannot load patch for diff: " + err}}}}};
        const auto diff = model::PatchDiffEngine6B::diff(a, b);
        const std::string txt = diff.formatSummary();
        return {{"content", {{{"type", "text"}, {"text", txt}}}}};
    }

    if (toolName == "plugit_reveal_file") {
        handled = true;
        const std::string pathStr = args.value("path", "");
        const std::filesystem::path p(pathStr);
        std::error_code ec;
        if (!std::filesystem::exists(p, ec))
            return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Path does not exist: " + pathStr}}}}};
        // Invoke OS file manager safely with zero shell command interpolation
        bool spawned = false;
        if (!argBool(args, "dryRun", false)) {
#ifdef _WIN32
            std::string argLine = "explorer.exe /select,\"" + p.string() + "\"";
            STARTUPINFOA si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessA(nullptr, argLine.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                spawned = true;
            }
#else
            const std::string target = p.string();
            const std::string parentDir = p.parent_path().empty() ? "." : p.parent_path().string();
            const pid_t pid = ::fork();
            if (pid == 0) {
#if defined(__APPLE__)
                const char* argv[] = {"open", "-R", target.c_str(), nullptr};
                ::execvp("open", const_cast<char* const*>(argv));
#else
                const char* argv[] = {"xdg-open", parentDir.c_str(), nullptr};
                ::execvp("xdg-open", const_cast<char* const*>(argv));
#endif
                ::_exit(127);
            }
            spawned = (pid > 0);
#endif
        }
        nlohmann::json res = {{"revealed", true}, {"path", p.string()}, {"spawned", spawned}};
        return {{"content", {{{"type", "text"}, {"text", res.dump(2)}}}}, {"structuredContent", res}};
    }

    return {};
}

} // namespace plugit::mcp
