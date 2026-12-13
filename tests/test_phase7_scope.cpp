#include <catch2/catch_test_macros.hpp>
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

std::string readFileText(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string targetFormatsLine(const std::string& cmakeText)
{
    const auto pos = cmakeText.find("set(TARGET_FORMATS");
    REQUIRE(pos != std::string::npos);
    return cmakeText.substr(pos, cmakeText.find('\n', pos) - pos);
}

bool hasFormatToken(const std::string& line, const char* token)
{
    return line.find(std::string(" ") + token) != std::string::npos;
}

} // namespace

TEST_CASE("Phase 7: Direct Export emits only Standalone, VST3 and CLAP (ADR-013)", "[phase7][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadFactoryPreset("glass_fm_pluck", reg);

    const std::vector<std::vector<ExportFormat>> configs = {
        {ExportFormat::Standalone},
        {ExportFormat::VST3},
        {ExportFormat::CLAP},
        {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP},
    };

    for (const auto& formats : configs) {
        ExportRequest req;
        req.formats = formats;
        const auto report = ExportValidator::validate(doc, req);
        REQUIRE(report.valid);

        const auto cmake = ManifestCodegen::renderCMakeLists(report, req, false);
        const auto line = targetFormatsLine(cmake);

        REQUIRE_FALSE(hasFormatToken(line, "AU"));
        REQUIRE_FALSE(hasFormatToken(line, "AUv3"));
        REQUIRE_FALSE(hasFormatToken(line, "AAX"));
        REQUIRE_FALSE(hasFormatToken(line, "VST2"));

        for (const auto fmt : formats) {
            INFO("requested format: " << exportFormatName(fmt));
            REQUIRE(hasFormatToken(line, exportFormatName(fmt)));
        }
    }
}

TEST_CASE("Phase 7: unsupported formats return one named ADR-013 code each", "[phase7][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadFactoryPreset("glass_fm_pluck", reg);

    struct Case { ExportFormat format; const char* code; };
    const Case cases[] = {
        {ExportFormat::AU, "FORMAT_NOT_SUPPORTED_AU"},
        {ExportFormat::AAX, "FORMAT_NOT_SUPPORTED_AAX"},
        {ExportFormat::AUv3, "FORMAT_NOT_SUPPORTED_AUv3"},
        {ExportFormat::VST2, "FORMAT_NOT_SUPPORTED_VST2"},
    };

    for (const auto& c : cases) {
        ExportRequest req;
        req.formats = {c.format};
        const auto report = ExportValidator::validate(doc, req);
        REQUIRE_FALSE(report.valid);

        const ExportValidationIssue* match = nullptr;
        for (const auto& issue : report.issues) {
            if (issue.code == c.code) {
                match = &issue;
                break;
            }
        }
        INFO("expected code: " << c.code);
        REQUIRE(match != nullptr);
        REQUIRE(match->severity == ExportValidationIssue::Severity::Error);
        REQUIRE(match->message.find("ADR-013") != std::string::npos);
    }
}

TEST_CASE("Phase 7: a legacy export config drops AU, macOS and VST2 entries with one log line", "[phase7][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument source;
    source.loadFactoryPreset("glass_fm_pluck", reg);

    auto legacyJson = source.toJson();
    legacyJson["exportConfig"]["formats"] =
        std::vector<std::string>{"Standalone", "VST3", "CLAP", "AU", "macOS Universal", "VST2"};

    PatchDocument loaded;
    REQUIRE(loaded.fromJson(legacyJson, reg));
    REQUIRE(loaded.exportConfig().exportFormats.size() == 6);

    const auto selection = parseFormatTokens(loaded.exportConfig().exportFormats);
    REQUIRE(selection.formats == defaultExportFormats());
    REQUIRE(selection.formats.size() == 3);
    REQUIRE(selection.dropped.size() == 3);

    ExportRequest req;
    req.formats = selection.formats;
    REQUIRE(ExportValidator::validate(loaded, req).valid);
}

TEST_CASE("Phase 7: generated Windows staging tree has no macOS packaging tokens", "[phase7][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadFactoryPreset("glass_fm_pluck", reg);

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_phase7_scope_stage";
    std::filesystem::remove_all(tmpRoot);

    ExportRequest req;
    req.outputDir = tmpRoot;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.formats = defaultExportFormats();
    req.generateCiWorkflow = true;

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);

    const std::vector<std::string> banned = {"NSView", ".component", "codesign", "notarytool", ".pkg", ".app"};
    size_t scanned = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(gen.stagingDir)) {
        if (!entry.is_regular_file())
            continue;
        const auto text = readFileText(entry.path());
        ++scanned;
        for (const auto& token : banned) {
            INFO("file: " << entry.path().string() << " token: " << token);
            REQUIRE(text.find(token) == std::string::npos);
        }
    }
    REQUIRE(scanned > 0);

    // The generated CI workflow is a Windows job only.
    const auto workflow = readFileText(gen.ciWorkflowPath);
    REQUIRE(workflow.find("windows-latest") != std::string::npos);
    REQUIRE(workflow.find("macos-") == std::string::npos);
    REQUIRE(workflow.find("macOS") == std::string::npos);

    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
}

TEST_CASE("Phase 7: documented node count matches SelectiveNodes.h", "[phase7][docs]")
{
    const std::filesystem::path root = std::string(PLUGIT_REPO_ROOT);
    const auto header = readFileText(root / "src/nodes/include/plugit/nodes/SelectiveNodes.h");
    REQUIRE_FALSE(header.empty());

    const std::regex decl(R"(^\s*void\s+register_[A-Za-z0-9_]+\s*\()");
    size_t count = 0;
    std::stringstream ss(header);
    std::string line;
    while (std::getline(ss, line))
        if (std::regex_search(line, decl))
            ++count;

    INFO("declared register_* functions: " << count);
    REQUIRE(count == 604);

    // The docs must state the same number, so adding a node without a doc update fails here.
    const auto roadmap = readFileText(root / "docs/05_MASTER_ROADMAP.md");
    REQUIRE(roadmap.find("`604`") != std::string::npos);
    REQUIRE(roadmap.find("604` Built-in Nodes") != std::string::npos);
}
