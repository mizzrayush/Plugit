#include "plugit/mcp/McpServer.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/nodes/CoreNodes.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace plugit::mcp {

namespace {

std::string sanitizeFilename(std::string s)
{
    if (s.empty())
        return "plugit_patch";
    for (char& c : s) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_')
            c = '_';
    }
    return s;
}

} // namespace

McpServerSession::McpServerSession(
    std::filesystem::path defaultDownloadsDir,
    std::filesystem::path liveStudioIpcDir)
    : downloadsDir_(defaultDownloadsDir.empty() ? detectOsDownloadsDir() : std::move(defaultDownloadsDir))
    , studioIpcDir_(liveStudioIpcDir.empty() ? detectStudioIpcDir() : std::move(liveStudioIpcDir))
{
    nodes::registerAllBuiltinNodes(registry_);
}

std::filesystem::path McpServerSession::detectOsDownloadsDir()
{
#ifdef _WIN32
    if (const char* up = std::getenv("USERPROFILE"))
        return std::filesystem::path(up) / "Downloads" / "Plugit";
#else
    if (const char* home = std::getenv("HOME"))
        return std::filesystem::path(home) / "Downloads" / "Plugit";
#endif
    return std::filesystem::temp_directory_path() / "PlugitDownloads";
}

std::filesystem::path McpServerSession::detectStudioIpcDir()
{
#ifdef _WIN32
    if (const char* app = std::getenv("APPDATA"))
        return std::filesystem::path(app) / "Plugit" / "mcp_inbox";
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"))
        return std::filesystem::path(home) / "Library" / "Plugit" / "mcp_inbox";
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        return std::filesystem::path(xdg) / "Plugit" / "mcp_inbox";
    if (const char* home = std::getenv("HOME"))
        return std::filesystem::path(home) / ".config" / "Plugit" / "mcp_inbox";
#endif
    return std::filesystem::temp_directory_path() / "PlugitMcpInbox";
}

std::filesystem::path McpServerSession::resolveSafeOutputPath(
    const std::string& requestedName,
    const std::string& suffix,
    const std::string& ext) const
{
    std::error_code ec;
    std::filesystem::create_directories(downloadsDir_, ec);
    const std::string base = sanitizeFilename(requestedName) + suffix;
    std::filesystem::path p = downloadsDir_ / (base + ext);
    if (std::filesystem::exists(p, ec)) {
        for (int n = 2; n < 1000; ++n) {
            auto candidate = downloadsDir_ / (base + "_" + std::to_string(n) + ext);
            if (!std::filesystem::exists(candidate, ec))
                return candidate;
        }
    }
    return p;
}

bool McpServerSession::enqueueLiveStudioPatch(
    const model::PatchDocument& doc,
    std::string_view undoDesc,
    std::string* errOut) const
{
    if (studioIpcDir_.empty())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(studioIpcDir_, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }
    nlohmann::json envelope = {
        {"undoLabel", std::string(undoDesc)},
        {"patch", doc.toJson()}
    };
    const auto tmp = studioIpcDir_ / "pending_patch.tmp";
    const auto dst = studioIpcDir_ / "pending_patch.json";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errOut) *errOut = "Cannot open live Studio IPC queue file.";
        return false;
    }
    ofs << envelope.dump(2);
    ofs.close();
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
    }
    return !ec;
}

bool McpServerSession::argBool(const nlohmann::json& args, std::string_view key, bool def) noexcept
{
    const std::string k(key);
    if (!args.is_object() || !args.contains(k) || args[k].is_null())
        return def;
    const auto& v = args[k];
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number_integer()) return v.get<int64_t>() != 0;
    if (v.is_string()) {
        std::string s = v.get<std::string>();
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (s == "true" || s == "1" || s == "yes" || s == "on") return true;
        if (s == "false" || s == "0" || s == "no" || s == "off") return false;
    }
    return def;
}

int McpServerSession::argInt(const nlohmann::json& args, std::string_view key, int def) noexcept
{
    const std::string k(key);
    if (!args.is_object() || !args.contains(k) || args[k].is_null())
        return def;
    const auto& v = args[k];
    if (v.is_number_integer()) return v.get<int>();
    if (v.is_number_float()) return static_cast<int>(std::llround(v.get<double>()));
    if (v.is_string()) {
        try {
            return std::stoi(v.get<std::string>());
        } catch (...) {
            return def;
        }
    }
    return def;
}

nlohmann::json McpServerSession::listToolsDescriptor()
{
    return nlohmann::json::array({
        {{"name", "plugit_search_docs"}, {"description", "Search all 599 Plugit nodes, 73 Datit programs, 74 Learn tutorials, signals & pitfalls"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"query", {{"type", "string"}}}, {"kind", {{"type", "string"}}}, {"limit", {{"type", "integer"}}}}}, {"required", {"query"}}}}},
        {{"name", "plugit_get_node_spec"}, {"description", "Inspect exact ports, signal types, and parameters for any node typeId"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"typeId", {{"type", "string"}}}}}, {"required", {"typeId"}}}}},
        {{"name", "plugit_inspect_patch"}, {"description", "Return structural outline JSON for an existing .plugit file"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"path", {{"type", "string"}}}}}, {"required", {"path"}}}}},
        {{"name", "plugit_create_instrument"}, {"description", "Create & validate a poly/mono synthesizer .plugit across 7 topologies x 6 shapes + optional FX + style.md"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"prompt", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"topology", {{"type", "string"}}}, {"shape", {{"type", "string"}}}, {"voices", {{"type", "integer"}}}, {"fx", {{"type", "string"}}}, {"autoPlay", {{"type", "boolean"}}}, {"styleFolder", {{"type", "string"}}}, {"syncToStudio", {{"type", "boolean"}}}}}, {"required", {"prompt"}}}}},
        {{"name", "plugit_create_fx"}, {"description", "Create & validate a stereo multi-stage FX processor .plugit across 8 FX archetypes / 20 stages"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"prompt", {{"type", "string"}}}, {"archetype", {{"type", "string"}}}, {"stages", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"styleFolder", {{"type", "string"}}}, {"syncToStudio", {{"type", "boolean"}}}}}, {"required", {"prompt"}}}}},
        {{"name", "plugit_create_scene_game"}, {"description", "Create & validate an Audio-Reactive 3D Jolt Physics Stage, GLSL Shader World, or 2D QuickJS Arcade .plugit"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"prompt", {{"type", "string"}}}, {"mode", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"styleFolder", {{"type", "string"}}}, {"syncToStudio", {{"type", "boolean"}}}}}, {"required", {"prompt"}}}}},
        {{"name", "plugit_create_datit_patch"}, {"description", "Synthesize & validate a custom Datit VM or Built-in Datit Library DSP .plugit rack or synth (73 runnable programs)"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"prompt", {{"type", "string"}}}, {"program", {{"type", "string"}}}, {"moduleTypeId", {{"type", "string"}}}, {"customVm", {{"type", "boolean"}}}, {"isFx", {{"type", "boolean"}}}, {"name", {{"type", "string"}}}, {"styleFolder", {{"type", "string"}}}, {"syncToStudio", {{"type", "boolean"}}}}}, {"required", {"prompt"}}}}},
        {{"name", "plugit_inspect_style"}, {"description", "Parse custom style.md header/prose + sorted references/ images (max 4) & lint YAML/comment safety"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"styleFolder", {{"type", "string"}}}}}, {"required", {"styleFolder"}}}}},
        {{"name", "plugit_edit_patch"}, {"description", "Surgically edit an existing .plugit preserving layout & saving safely as *_edited.plugit"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"path", {{"type", "string"}}}, {"instruction", {{"type", "string"}}}, {"styleFolder", {{"type", "string"}}}, {"syncToStudio", {{"type", "boolean"}}}}}, {"required", {"path", "instruction"}}}}},
        {{"name", "plugit_validate_patch"}, {"description", "Run PatchValidator (pins, missed-clock-pulse, unclosed env, QuickJS/GLSL syntax) + 256-sample audio sanity render"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"path", {{"type", "string"}}}, {"autoRepair", {{"type", "boolean"}}}}}, {"required", {"path"}}}}},
        {{"name", "plugit_restyle_patch"}, {"description", "Apply custom style.md + references/ image palette onto existing .plugit Front Panel"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"path", {{"type", "string"}}}, {"styleFolder", {{"type", "string"}}}, {"prompt", {{"type", "string"}}}}}, {"required", {"path"}}}}},
        {{"name", "plugit_diff_patches"}, {"description", "Compare two .plugit files via PatchDiffEngine6B"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"pathA", {{"type", "string"}}}, {"pathB", {{"type", "string"}}}}}, {"required", {"pathA", "pathB"}}}}},
        {{"name", "plugit_reveal_file"}, {"description", "Open OS Explorer/Finder highlighting a generated .plugit or exported plugin binary"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"path", {{"type", "string"}}}, {"dryRun", {{"type", "boolean"}}}}}, {"required", {"path"}}}}},
        {{"name", "plugit_export_plugin"}, {"description", "Compile a .plugit patch to Standalone / VST3 / CLAP / AU via Plugit ExportBuilder"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"path", {{"type", "string"}}}, {"outDir", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"formats", {{"type", "string"}}}, {"codegenOnly", {{"type", "boolean"}}}}}, {"required", {"path", "outDir"}}}}},
        {{"name", "plugit_write_patch_json"}, {"description", "Write & validate a raw PatchDocument JSON object or string directly into a .plugit file"},
         {"inputSchema", {{"type", "object"}, {"properties", {{"patchJson", {{"type", "string"}}}, {"name", {{"type", "string"}}}, {"autoRepair", {{"type", "boolean"}}}, {"syncToStudio", {{"type", "boolean"}}}}}, {"required", {"patchJson"}}}}}
    });
}

nlohmann::json McpServerSession::listResourcesDescriptor()
{
    return nlohmann::json::array({
        {{"uri", "plugit://docs/nodes"}, {"name", "All 599 Plugit Built-in Nodes"}, {"mimeType", "application/json"}},
        {{"uri", "plugit://docs/datit"}, {"name", "All 73 Built-in Datit Library DSP Programs"}, {"mimeType", "application/json"}},
        {{"uri", "plugit://docs/tutorials"}, {"name", "All 74 Plugit Learn Tutorials"}, {"mimeType", "application/json"}},
        {{"uri", "plugit://docs/cookbooks"}, {"name", "Modular Architecture & Signal Flow Cookbooks"}, {"mimeType", "application/json"}},
        {{"uri", "plugit://docs/modules"}, {"name", "Built-in Curated Factory Modules"}, {"mimeType", "application/json"}},
        {{"uri", "plugit://docs/signals"}, {"name", "Plugit 7 Signal Types & Float32 Rules"}, {"mimeType", "application/json"}},
        {{"uri", "plugit://docs/pitfalls"}, {"name", "PatchValidator Pitfall & Clock Rules"}, {"mimeType", "application/json"}}
    });
}

nlohmann::json McpServerSession::dispatchToolCall(const std::string& toolName, const nlohmann::json& args)
{
    bool handled = false;
    nlohmann::json r = handleCatalogTools(toolName, args, handled);
    if (handled)
        return r;
    r = handleBuilderTools(toolName, args, handled);
    if (handled)
        return r;
    r = handleSceneAndStyleTools(toolName, args, handled);
    if (handled)
        return r;
    return {{"isError", true}, {"content", {{{"type", "text"}, {"text", "Unknown MCP tool: " + toolName}}}}};
}

nlohmann::json McpServerSession::handleJsonRpc(const nlohmann::json& req)
{
    const std::string method = req.value("method", "");
    const nlohmann::json id = req.contains("id") ? req["id"] : nlohmann::json(nullptr);
    const nlohmann::json params = req.value("params", nlohmann::json::object());

    if (method == "notifications/initialized" || method == "notifications/cancelled")
        return nlohmann::json(); // Notification expects no reply

    nlohmann::json result;
    if (method == "initialize") {
        result = {
            {"protocolVersion", "2024-11-05"},
            {"capabilities", {{"tools", nlohmann::json::object()}, {"resources", nlohmann::json::object()}, {"prompts", nlohmann::json::object()}}},
            {"serverInfo", {{"name", "plugit-mcp"}, {"version", "1.0.0"}}}
        };
    } else if (method == "ping") {
        result = nlohmann::json::object();
    } else if (method == "tools/list") {
        result = {{"tools", listToolsDescriptor()}};
    } else if (method == "tools/call") {
        const std::string name = params.value("name", "");
        const nlohmann::json args = params.value("arguments", nlohmann::json::object());
        result = dispatchToolCall(name, args);
    } else if (method == "prompts/list") {
        result = {{"prompts", listPromptsDescriptor()}};
    } else if (method == "prompts/get") {
        const std::string name = params.value("name", "");
        const nlohmann::json args = params.value("arguments", nlohmann::json::object());
        result = resolvePromptGet(name, args);
    } else if (method == "resources/list") {
        result = {{"resources", listResourcesDescriptor()}};
    } else if (method == "resources/read") {
        const std::string uri = params.value("uri", "");
        nlohmann::json payload;
        if (uri == "plugit://docs/nodes") {
            payload = nlohmann::json::array();
            for (const auto* m : registry_.allMetadata())
                payload.push_back({{"typeId", m->typeId}, {"name", m->displayName}, {"category", m->category}});
        } else if (uri == "plugit://docs/datit") {
            payload = nlohmann::json::array();
            const auto& cat = model::McpDocsIndex::datitCatalog();
            const auto& run73 = model::McpDocsIndex::datit73Programs();
            for (size_t idx = 0; idx < cat.size(); ++idx) {
                const auto& d = cat[idx];
                nlohmann::json item = {
                    {"number", d.number}, {"name", d.name}, {"category", d.category},
                    {"params", d.paramsSpec}, {"algorithm", d.algorithm}
                };
                if (idx < run73.size()) {
                    item["id"] = run73[idx].id;
                    item["isFx"] = run73[idx].isFx;
                    item["isInstrument"] = run73[idx].isInstrument;
                    item["paramLabels"] = run73[idx].paramLabels;
                    item["source"] = run73[idx].source;
                }
                payload.push_back(std::move(item));
            }
        } else if (uri == "plugit://docs/cookbooks") {
            payload = nlohmann::json::array();
            for (const auto& cb : model::McpDocsIndex::cookbookCatalog())
                payload.push_back({{"id", cb.id}, {"title", cb.title}, {"category", cb.category}, {"flow", cb.nodeChain}, {"pitfall", cb.pitfallNote}});
        } else if (uri == "plugit://docs/modules") {
            payload = nlohmann::json::array();
            for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs())
                payload.push_back({{"id", sp.id}, {"name", sp.name}, {"category", sp.category}, {"primary", sp.primaryNodeTypeId}});
        } else if (uri == "plugit://docs/tutorials") {
            payload = nlohmann::json::array();
            for (const auto& t : model::McpDocsIndex::tutorialCatalog())
                payload.push_back({{"number", t.number}, {"id", t.id}, {"title", t.title}, {"track", t.track}, {"summary", t.summary}});
        } else if (uri == "plugit://docs/signals") {
            payload = nlohmann::json::array();
            for (const auto& [k, v] : model::McpDocsIndex::signalTypeDocs())
                payload.push_back({{"signal", k}, {"spec", v}});
        } else if (uri == "plugit://docs/pitfalls") {
            payload = nlohmann::json::array();
            for (const auto& [k, v] : model::McpDocsIndex::pitfallCatalog())
                payload.push_back({{"code", k}, {"guidance", v}});
        } else {
            return {
                {"jsonrpc", "2.0"},
                {"id", id},
                {"error", {{"code", -32602}, {"message", "Unknown resource URI: " + uri}}}
            };
        }
        result = {{"contents", {{{"uri", uri}, {"mimeType", "application/json"}, {"text", payload.dump(2, ' ', false, nlohmann::json::error_handler_t::replace)}}}}};
    } else {
        return {
            {"jsonrpc", "2.0"},
            {"id", id},
            {"error", {{"code", -32601}, {"message", "Method not found: " + method}}}
        };
    }

    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result}
    };
}

int McpServerSession::runStdioLoop(std::istream& in, std::ostream& out)
{
    std::string line;
    bool useContentLength = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;

        std::string payload;
        if (line.rfind("Content-Length:", 0) == 0 || line.rfind("content-length:", 0) == 0) {
            useContentLength = true;
            const size_t len = static_cast<size_t>(std::max<long long>(0, std::atoll(line.c_str() + 15)));
            // Consume remaining header lines until blank separator line
            std::string hdr;
            while (std::getline(in, hdr)) {
                if (!hdr.empty() && hdr.back() == '\r') hdr.pop_back();
                if (hdr.empty()) break;
            }
            payload.resize(len);
            if (len > 0)
                in.read(payload.data(), static_cast<std::streamsize>(len));
        } else {
            payload = line;
        }

        if (payload.empty())
            continue;

        nlohmann::json req;
        try {
            req = nlohmann::json::parse(payload);
        } catch (const std::exception& e) {
            nlohmann::json err = {{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32700}, {"message", e.what()}}}};
            const std::string txt = err.dump();
            if (useContentLength) out << "Content-Length: " << txt.size() << "\r\n\r\n" << txt;
            else out << txt << "\n";
            out.flush();
            continue;
        }

        const auto resp = handleJsonRpc(req);
        if (!resp.is_null()) {
            const std::string txt = resp.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            if (useContentLength) out << "Content-Length: " << txt.size() << "\r\n\r\n" << txt;
            else out << txt << "\n";
            out.flush();
        }
    }
    return 0;
}

} // namespace plugit::mcp
