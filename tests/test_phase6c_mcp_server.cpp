#include <catch2/catch_test_macros.hpp>
#include "plugit/mcp/McpServer.h"
#include "plugit/model/McpbArchiveWriter.h"
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace plugit::mcp;
using namespace plugit::model;

TEST_CASE("Phase 6C MCP: McpDocsIndex indexes all 599 nodes, 73 Datit programs, 74 Learn tutorials & pitfalls", "[phase6c][mcp][docs]")
{
    McpServerSession session;
    REQUIRE(session.registry().count() >= 599);
    REQUIRE(McpDocsIndex::tutorialCatalog().size() == 74);
    REQUIRE(McpDocsIndex::datitCatalog().size() == 73);
    REQUIRE(McpDocsIndex::cookbookCatalog().size() >= 10);
    REQUIRE(McpDocsIndex::signalTypeDocs().size() == 7);
    REQUIRE(McpDocsIndex::pitfallCatalog().size() >= 4);

    const auto hits = McpDocsIndex::searchAll(session.registry(), "convolver", "all", 10);
    REQUIRE_FALSE(hits.empty());

    const auto datitHits = McpDocsIndex::searchAll(session.registry(), "Superstretch", "datit", 10);
    REQUIRE_FALSE(datitHits.empty());

    const auto cbHits = McpDocsIndex::searchAll(session.registry(), "Polyphonic", "cookbook", 10);
    REQUIRE_FALSE(cbHits.empty());

    const auto tutHits = McpDocsIndex::searchAll(session.registry(), "Hadamard", "tutorial", 10);
    REQUIRE_FALSE(tutHits.empty());
}

TEST_CASE("Phase 6C MCP: McpbArchiveWriter generates valid zero-dependency plugit-docs.mcpb ZIP bundle", "[phase6c][mcp][mcpb]")
{
    McpServerSession session;
    const auto outMcpb = std::filesystem::temp_directory_path() / "plugit_test_docs.mcpb";
    std::error_code ec;
    std::filesystem::remove(outMcpb, ec);

    std::string err;
    REQUIRE(McpbArchiveWriter::buildPlugitDocsMcpb(outMcpb, session.registry(), "plugit-mcp", &err));
    REQUIRE(std::filesystem::exists(outMcpb, ec));

    std::ifstream ifs(outMcpb, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    REQUIRE(bytes.size() > 10000);
    // PKZIP Local Header ("PK\x03\x04") and EOCD ("PK\x05\x06") + embedded manifest + 599 nodes + 74 tutorials
    REQUIRE(bytes.substr(0, 4) == std::string("PK\x03\x04", 4));
    REQUIRE(bytes.find("manifest.json") != std::string::npos);
    REQUIRE(bytes.find("docs/nodes_599.json") != std::string::npos);
    REQUIRE(bytes.find("docs/datit_73.json") != std::string::npos);
    REQUIRE(bytes.find("docs/cookbooks.json") != std::string::npos);
    REQUIRE(bytes.find("docs/tutorials_74.json") != std::string::npos);
    REQUIRE(bytes.find("plugit_create_instrument") != std::string::npos);
    REQUIRE(bytes.find("plugit_create_scene_game") != std::string::npos);
    REQUIRE(bytes.find("MISSED_CLOCK_PULSE") != std::string::npos);

    std::filesystem::remove(outMcpb, ec);
}

TEST_CASE("Phase 6C MCP: JSON-RPC 2.0 tool suite creates, edits (*_edited.plugit), validates, inspects & exports patches", "[phase6c][mcp][rpc]")
{
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_mcp_rpc_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    McpServerSession session(tmpDir / "downloads", tmpDir / "inbox");

    const auto init = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}});
    REQUIRE(init["result"]["serverInfo"]["name"] == "plugit-mcp");

    const auto list = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
    REQUIRE(list["result"]["tools"].size() == 15);

    const auto plist = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 21}, {"method", "prompts/list"}});
    REQUIRE(plist["result"]["prompts"].size() >= 4);
    const auto pget = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 22}, {"method", "prompts/get"},
        {"params", {{"name", "build_instrument"}, {"arguments", {{"goal", "analog pad"}}}}}
    });
    REQUIRE(pget["result"]["messages"].size() == 1);

    const auto rlist = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 23}, {"method", "resources/list"}});
    REQUIRE(rlist["result"]["resources"].size() == 7);
    const auto rdat = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 24}, {"method", "resources/read"}, {"params", {{"uri", "plugit://docs/datit"}}}});
    REQUIRE(rdat["result"]["contents"][0]["text"].get<std::string>().find("Chord Resonators") != std::string::npos);

    // Create instrument via MCP -> Downloads folder + Live Studio IPC enqueue
    const auto created = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"},
        {"params", {
            {"name", "plugit_create_instrument"},
            {"arguments", {
                {"prompt", "warm fm bell with autoplay"},
                {"name", "McpBellTest"},
                {"topology", "FM"},
                {"shape", "Bell"},
                {"voices", 8},
                {"autoPlay", true},
                {"syncToStudio", true}
            }}
        }}
    });
    const auto patchPath = created["result"]["structuredContent"]["path"].get<std::string>();
    REQUIRE(std::filesystem::exists(patchPath, ec));
    REQUIRE(created["result"]["structuredContent"]["sanityOk"].get<bool>());
    REQUIRE(created["result"]["structuredContent"]["syncedToStudio"].get<bool>());
    REQUIRE(std::filesystem::exists(tmpDir / "inbox" / "pending_patch.json", ec));

    // Surgical edit -> *_edited.plugit without overwriting original
    const auto edited = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 4}, {"method", "tools/call"},
        {"params", {
            {"name", "plugit_edit_patch"},
            {"arguments", {{"path", patchPath}, {"instruction", "add shimmer reverb"}}}
        }}
    });
    const auto editedPath = edited["result"]["structuredContent"]["editedPath"].get<std::string>();
    REQUIRE(editedPath.find("_edited.plugit") != std::string::npos);
    REQUIRE(std::filesystem::exists(editedPath, ec));

    // Validate edited patch
    const auto val = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 5}, {"method", "tools/call"},
        {"params", {{"name", "plugit_validate_patch"}, {"arguments", {{"path", editedPath}}}}}
    });
    REQUIRE(val["result"]["structuredContent"]["valid"].get<bool>());

    // Direct Export codegen check via MCP
    const auto exp = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 6}, {"method", "tools/call"},
        {"params", {
            {"name", "plugit_export_plugin"},
            {"arguments", {{"path", editedPath}, {"outDir", (tmpDir / "export").string()}, {"codegenOnly", true}}}
        }}
    });
    REQUIRE(exp["result"]["structuredContent"]["success"].get<bool>());
    REQUIRE(exp["result"]["structuredContent"]["requiredNodes"].get<size_t>() >= 3);

    // Scene/3D/Game tool creation & validation
    const auto sceneCall = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 7}, {"method", "tools/call"},
        {"params", {
            {"name", "plugit_create_scene_game"},
            {"arguments", {{"prompt", "3d physics orbits chandelier"}, {"mode", "physics_3d"}, {"name", "McpOrbits3D"}}}
        }}
    });
    REQUIRE(sceneCall["result"]["structuredContent"]["valid"].get<bool>());
    REQUIRE(sceneCall["result"]["structuredContent"]["sanityOk"].get<bool>());
    const auto scenePath = sceneCall["result"]["structuredContent"]["path"].get<std::string>();
    REQUIRE(std::filesystem::exists(scenePath, ec));

    // Inspect style.md folder via MCP
    const auto stDir = tmpDir / "my_style";
    StyleProfileParser::createStyleFolderWithExample(stDir, "warm_hardware");
    const auto stRes = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 8}, {"method", "tools/call"},
        {"params", {{"name", "plugit_inspect_style"}, {"arguments", {{"styleFolder", stDir.string()}}}}}
    });
    REQUIRE(stRes["result"]["structuredContent"]["styleFileFound"].get<bool>());
    REQUIRE(McpServerSession::generateClientConfigJson("plugit-mcp")["mcpServers"].contains("plugit-docs"));

    // Create Datit VM DSP patch via MCP
    const auto datitCall = session.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 80}, {"method", "tools/call"},
        {"params", {{"name", "plugit_create_datit_patch"}, {"arguments", {{"prompt", "datit wavefolder drive stereo fx"}, {"customVm", true}, {"isFx", true}, {"name", "McpDatitWavefolder"}}}}}
    });
    INFO("datitCall = " << datitCall.dump(2));
    REQUIRE(datitCall["result"]["structuredContent"]["valid"].get<bool>());
    REQUIRE(datitCall["result"]["structuredContent"]["sanityOk"].get<bool>());
    const auto datitPath = datitCall["result"]["structuredContent"]["path"].get<std::string>();
    REQUIRE(std::filesystem::exists(datitPath, ec));

    // Check 5 prompts descriptor
    const auto promptsRes = session.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 81}, {"method", "prompts/list"}});
    REQUIRE(promptsRes["result"]["prompts"].size() >= 5);

    // Content-Length stdio framing roundtrip test
    std::string reqStr = R"({"jsonrpc":"2.0","id":9,"method":"ping"})";
    std::istringstream in("Content-Length: " + std::to_string(reqStr.size()) + "\r\n\r\n" + reqStr);
    std::ostringstream out;
    REQUIRE(session.runStdioLoop(in, out) == 0);
    REQUIRE(out.str().find("Content-Length:") != std::string::npos);
    REQUIRE(out.str().find("\"id\":9") != std::string::npos);

    std::filesystem::remove_all(tmpDir, ec);
}
