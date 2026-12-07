#pragma once
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::model {

struct McpbFileEntry {
    std::string archivePath; // Forward-slash relative path inside .mcpb (PKZIP) archive
    std::string contentBytes;
};

class McpbArchiveWriter {
public:
    [[nodiscard]] static uint32_t crc32(const void* data, size_t size) noexcept;

    static bool writeZipArchive(
        const std::filesystem::path& outPath,
        const std::vector<McpbFileEntry>& entries,
        std::string* errOut = nullptr);

    // Builds complete plugit-docs.mcpb Claude Desktop / local MCP bundle with offline
    // 599-node catalog, 73 Datit library specs, 74 Learn tutorials, 30 factory modules & manifest.json.
    static bool buildPlugitDocsMcpb(
        const std::filesystem::path& outPath,
        const nodes::NodeRegistry& registry,
        std::string_view mcpExecutablePath = "plugit-mcp",
        std::string* errOut = nullptr);
};

} // namespace plugit::model
