#include "plugit/mcp/McpServer.h"
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    std::string mode = "--stdio";
    std::string outPath = "plugit-docs.mcpb";
    std::string downloadsDir;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--stdio") {
            mode = "--stdio";
        } else if (arg == "--build-mcpb" && i + 1 < argc) {
            mode = "--build-mcpb";
            outPath = argv[++i];
        } else if (arg == "--downloads" && i + 1 < argc) {
            downloadsDir = argv[++i];
        } else if (arg == "--self-test") {
            mode = "--self-test";
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "plugit-mcp — Offline-First Plugit Studio MCP Server & .mcpb Packager\n"
                      << "Usage:\n"
                      << "  plugit-mcp [--stdio] [--downloads <dir>]\n"
                      << "  plugit-mcp --build-mcpb <out.mcpb>\n"
                      << "  plugit-mcp --self-test\n";
            return 0;
        }
    }

    try {
        plugit::mcp::McpServerSession session(downloadsDir);

        if (mode == "--build-mcpb") {
            std::string err;
            std::error_code ec;
            const std::string binPath = (argc > 0 && argv[0] != nullptr && std::filesystem::exists(argv[0], ec))
                ? std::string(argv[0]) : std::string("plugit-mcp");
            if (!plugit::model::McpbArchiveWriter::buildPlugitDocsMcpb(
                    std::filesystem::path(outPath), session.registry(), binPath, &err)) {
                std::cerr << "Failed to build .mcpb archive: " << err << "\n";
                return 2;
            }
            std::cout << "Built " << outPath << " (" << session.registry().count() << " nodes indexed)\n";
            return 0;
        }

        if (mode == "--self-test") {
            const auto initResp = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}});
            const auto listResp = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
            const auto resList = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 3}, {"method", "resources/list"}});
            const auto datitRes = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 4}, {"method", "resources/read"}, {"params", {{"uri", "plugit://docs/datit"}}}});
            bool ok = initResp.contains("result") && listResp.contains("result")
                && listResp["result"]["tools"].size() == 15
                && resList["result"]["resources"].size() == 7 && datitRes.contains("result");

            const auto testDir = std::filesystem::temp_directory_path() / "plugit_mcp_selftest";
            plugit::mcp::McpServerSession testSession(testDir);
            const auto writeResp = testSession.handleJsonRpc({
                {"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/call"},
                {"params", {
                    {"name", "plugit_write_patch_json"},
                    {"arguments", {
                        {"name", "selftest_patch"},
                        {"autoRepair", "false"},
                        {"patchJson", {{"schemaVersion", 1}, {"meta", {{"name", "SelfTest"}, {"pluginRole", "effect"}}},
                                       {"graph", {{"nodes", nlohmann::json::array()}, {"cables", nlohmann::json::array()}}}}}
                    }}
                }}
            });
            ok = ok && writeResp.contains("result") && !writeResp["result"].value("isError", false);
            std::error_code rmEc;
            std::filesystem::remove_all(testDir, rmEc);

            std::cout << initResp.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << "\n"
                      << listResp.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << "\n";
            return ok ? 0 : 4;
        }

        return session.runStdioLoop(std::cin, std::cout);
    } catch (const std::exception& ex) {
        std::cerr << "plugit-mcp fatal exception: " << ex.what() << "\n";
        return 3;
    }
}
