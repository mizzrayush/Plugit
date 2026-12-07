#pragma once
#include "plugit/model/AssistEngine.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/model/McpbArchiveWriter.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/NodeRegistry.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <iosfwd>
#include <string>

namespace plugit::mcp {

class McpServerSession {
public:
    explicit McpServerSession(
        std::filesystem::path defaultDownloadsDir = {},
        std::filesystem::path liveStudioIpcDir = {});

    [[nodiscard]] const nodes::NodeRegistry& registry() const noexcept { return registry_; }
    [[nodiscard]] const std::filesystem::path& defaultOutputDir() const noexcept { return downloadsDir_; }
    [[nodiscard]] const std::filesystem::path& liveStudioIpcDir() const noexcept { return studioIpcDir_; }

    void setDefaultOutputDir(std::filesystem::path dir) { downloadsDir_ = std::move(dir); }
    void setLiveStudioIpcDir(std::filesystem::path dir) { studioIpcDir_ = std::move(dir); }

    [[nodiscard]] nlohmann::json handleJsonRpc(const nlohmann::json& request);
    [[nodiscard]] static bool argBool(const nlohmann::json& args, std::string_view key, bool def) noexcept;
    [[nodiscard]] static int argInt(const nlohmann::json& args, std::string_view key, int def) noexcept;
    [[nodiscard]] static nlohmann::json listToolsDescriptor();
    [[nodiscard]] static nlohmann::json listResourcesDescriptor();
    [[nodiscard]] static nlohmann::json listPromptsDescriptor();
    [[nodiscard]] static nlohmann::json generateClientConfigJson(std::string_view mcpExecutablePath);

    int runStdioLoop(std::istream& in, std::ostream& out);

    // Enqueues patch JSON into <studioIpcDir_>/pending_patch.json for live running PlugitStudio undo pickup
    bool enqueueLiveStudioPatch(const model::PatchDocument& doc, std::string_view undoDesc, std::string* errOut = nullptr) const;

private:
    nlohmann::json dispatchToolCall(const std::string& toolName, const nlohmann::json& args);
    nlohmann::json handleCatalogTools(const std::string& toolName, const nlohmann::json& args, bool& handled);
    nlohmann::json handleBuilderTools(const std::string& toolName, const nlohmann::json& args, bool& handled);
    nlohmann::json handleSceneAndStyleTools(const std::string& toolName, const nlohmann::json& args, bool& handled);
    nlohmann::json resolvePromptGet(const std::string& promptName, const nlohmann::json& args) const;

    static std::filesystem::path detectOsDownloadsDir();
    static std::filesystem::path detectStudioIpcDir();
    std::filesystem::path resolveSafeOutputPath(const std::string& requestedName, const std::string& suffix, const std::string& ext) const;

    nodes::NodeRegistry registry_;
    std::filesystem::path downloadsDir_;
    std::filesystem::path studioIpcDir_;
};

} // namespace plugit::mcp
