// Cross-platform Export Target (macOS Source Bundle + Linux / WSL2 + LV2/AU/AUv3) Tests.
#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/export/ExportBuilder.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/export/PortableExportGen.h"
#include "plugit/export/WslLinuxBuilder.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiInitGuardCross {
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDirCross {
    std::filesystem::path dir;
    explicit TempDirCross(const char* tag)
        : dir(std::filesystem::temp_directory_path() / (std::string("plugit_xplat_") + tag))
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirCross()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::string readTextCross(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs)
        return {};
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

PatchDocument makeExportablePatch(bool withWebView = false)
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    doc.setName("XPlatSynth");
    auto& ec = doc.exportConfig();
    ec.pluginName = "XPlatSynth";
    ec.companyName = "PlugitAudio";
    ec.bundleId = "com.plugit.xplatsynth";
    ec.manufacturerCode = "Plgt";
    ec.pluginCode = "Xplt";
    ec.version = "1.2.3";

    if (withWebView)
        doc.scene().useWebViewUi = true;
    return doc;
}

} // namespace

TEST_CASE("Cross-Platform Export: Target platform parsing, format rules & ADR-013 Windows preservation", "[phase7][crossplatform]")
{
    REQUIRE(parseTargetPlatform("windows") == ExportTargetPlatform::Windows);
    REQUIRE(parseTargetPlatform("linux") == ExportTargetPlatform::Linux);
    REQUIRE(parseTargetPlatform("WSL2") == ExportTargetPlatform::Linux);
    REQUIRE(parseTargetPlatform("macos-source") == ExportTargetPlatform::MacOsSource);
    REQUIRE(parseTargetPlatform("macOS") == ExportTargetPlatform::MacOsSource);
    REQUIRE(parseTargetPlatform("unknown_value") == ExportTargetPlatform::Windows);

    // Windows remains locked to ADR-013 formats.
    const auto winSel = parseFormatTokens({"Standalone", "VST3", "CLAP", "AU", "LV2"}, ExportTargetPlatform::Windows);
    REQUIRE(winSel.formats == std::vector<ExportFormat>{ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP});
    REQUIRE(winSel.dropped.size() == 2);

    // Linux allows LV2 alongside Standalone/VST3/CLAP, drops AU.
    const auto linSel = parseFormatTokens({"Standalone", "VST3", "CLAP", "LV2", "AU"}, ExportTargetPlatform::Linux);
    REQUIRE(linSel.formats == std::vector<ExportFormat>{ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::LV2});
    REQUIRE(linSel.dropped.size() == 1);

    // macOS Source allows AU + AUv3 alongside Standalone/VST3/CLAP, drops LV2.
    const auto macSel = parseFormatTokens({"Standalone", "VST3", "CLAP", "AU", "AUv3", "LV2"}, ExportTargetPlatform::MacOsSource);
    REQUIRE(macSel.formats == std::vector<ExportFormat>{ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::AU, ExportFormat::AUv3});
    REQUIRE(macSel.dropped.size() == 1);

    // Validation rules & warnings per platform.
    const auto docWeb = makeExportablePatch(true);

    ExportRequest reqMac;
    reqMac.targetPlatform = ExportTargetPlatform::MacOsSource;
    reqMac.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::AU, ExportFormat::AUv3};
    const auto repMac = ExportValidator::validate(docWeb, reqMac);
    REQUIRE(repMac.valid);
    REQUIRE(repMac.targetPlatform == ExportTargetPlatform::MacOsSource);
    auto hasWarning = [](const ExportValidationReport& r, const std::string& code) {
        return std::any_of(r.issues.begin(), r.issues.end(), [&](const ExportValidationIssue& i) {
            return i.severity == ExportValidationIssue::Severity::Warning && i.code == code;
        });
    };
    REQUIRE(hasWarning(repMac, "MACOS_CANNOT_COMPILE_ON_WINDOWS"));
    REQUIRE(hasWarning(repMac, "MACOS_WEBVIEW_UNSUPPORTED"));

    ExportRequest reqMacBad = reqMac;
    reqMacBad.formats.push_back(ExportFormat::LV2);
    REQUIRE_FALSE(ExportValidator::validate(docWeb, reqMacBad).valid);

    ExportRequest reqLin;
    reqLin.targetPlatform = ExportTargetPlatform::Linux;
    reqLin.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::LV2};
    const auto repLin = ExportValidator::validate(docWeb, reqLin);
    REQUIRE(repLin.valid);
    REQUIRE(hasWarning(repLin, "LINUX_WEBVIEW_UNSUPPORTED"));

    ExportRequest reqLinBad = reqLin;
    reqLinBad.formats.push_back(ExportFormat::AU);
    REQUIRE_FALSE(ExportValidator::validate(docWeb, reqLinBad).valid);
}

TEST_CASE("Cross-Platform Export: macOS Source Bundle emits portable CMake, build_macos.sh, CI & blocks local Windows compile", "[phase7][crossplatform]")
{
    TempDirCross tmp("macos_src");
    const auto doc = makeExportablePatch(true);

    ExportRequest req;
    req.outputDir = tmp.dir;
    // Intentionally pass a Windows D:/ SDK path to verify zero Windows drive letters leak into portable outputs.
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.depsCacheDir = "D:/MyApps/Plugit/build/win-release/_deps";
    req.targetPlatform = ExportTargetPlatform::MacOsSource;
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::AU, ExportFormat::AUv3};
    req.generateCiWorkflow = true;

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);
    REQUIRE(std::filesystem::exists(gen.cmakeListsPath));
    REQUIRE(std::filesystem::exists(gen.ciWorkflowPath));
    REQUIRE(std::filesystem::exists(gen.buildScriptPath));
    REQUIRE(gen.buildScriptPath.filename() == "build_macos.sh");
    REQUIRE(std::filesystem::exists(gen.portableReadmePath));
    REQUIRE(gen.issScriptPath.empty());

    const std::string cmakeText = readTextCross(gen.cmakeListsPath);
    REQUIRE(cmakeText.find("D:/") == std::string::npos);
    REQUIRE(cmakeText.find("D:\\") == std::string::npos);
    REQUIRE(cmakeText.find("PLUGIT_ENABLE_WEBVIEW2 OFF") != std::string::npos);
    REQUIRE(cmakeText.find("CMAKE_OSX_ARCHITECTURES \"arm64;x86_64\"") != std::string::npos);
    REQUIRE(cmakeText.find("RTNEURAL_USE_AVX OFF") != std::string::npos);
    REQUIRE(cmakeText.find("AU") != std::string::npos);
    REQUIRE(cmakeText.find("AUv3") != std::string::npos);
    REQUIRE(cmakeText.find("clap_juce_extensions_plugin") != std::string::npos);

    const std::string scriptText = readTextCross(gen.buildScriptPath);
    REQUIRE(scriptText.rfind("#!/usr/bin/env bash\n", 0) == 0);
    REQUIRE(scriptText.find('\r') == std::string::npos); // Strict LF endings for bash on macOS
    REQUIRE(scriptText.find("-G Xcode") != std::string::npos); // AUv3 requires Xcode generator
    REQUIRE(scriptText.find("auval -v aumu Xplt Plgt") != std::string::npos);
    REQUIRE(scriptText.find("D:/") == std::string::npos);

    const std::string ciText = readTextCross(gen.ciWorkflowPath);
    REQUIRE(ciText.find("runs-on: macos-latest") != std::string::npos);
    REQUIRE(ciText.find("bash ./build_macos.sh") != std::string::npos);

#ifndef __APPLE__
    // Local compilation attempt on Windows must emit explicit cannot-compile message while leaving generated source intact.
    const auto buildRes = ExportBuilder::build(doc, req);
    REQUIRE_FALSE(buildRes.success);
    REQUIRE(buildRes.generated.success);
    REQUIRE(buildRes.errorMessage.find("cannot be compiled") != std::string::npos);
    REQUIRE(buildRes.errorMessage.find("Windows PC") != std::string::npos);
    REQUIRE(std::filesystem::exists(buildRes.generated.buildScriptPath));
#endif
}

TEST_CASE("Cross-Platform Export: Linux CMake, LV2URI, build_linux.sh, CI & WSL2 path helpers", "[phase7][crossplatform]")
{
    TempDirCross tmp("linux_src");
    const auto doc = makeExportablePatch(false);

    ExportRequest req;
    req.outputDir = tmp.dir;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.targetPlatform = ExportTargetPlatform::Linux;
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::LV2};
    req.generateCiWorkflow = true;

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);
    REQUIRE(gen.buildScriptPath.filename() == "build_linux.sh");

    const std::string cmakeText = readTextCross(gen.cmakeListsPath);
    REQUIRE(cmakeText.find("D:/") == std::string::npos);
    REQUIRE(cmakeText.find("LV2") != std::string::npos);
    REQUIRE(cmakeText.find("LV2URI") != std::string::npos);
    REQUIRE(cmakeText.find("https://plugit.audio/lv2/com.plugit.xplatsynth/") != std::string::npos);
    REQUIRE(cmakeText.find("PLUGIT_ENABLE_WEBVIEW2 OFF") != std::string::npos);

    const std::string scriptText = readTextCross(gen.buildScriptPath);
    REQUIRE(scriptText.rfind("#!/usr/bin/env bash\n", 0) == 0);
    REQUIRE(scriptText.find('\r') == std::string::npos);
    REQUIRE(scriptText.find("dist-linux") != std::string::npos);

    const std::string ciText = readTextCross(gen.ciWorkflowPath);
    REQUIRE(ciText.find("runs-on: ubuntu-24.04") != std::string::npos);
    REQUIRE(ciText.find("libasound2-dev") != std::string::npos);
    REQUIRE(ciText.find("libgl1-mesa-dev") != std::string::npos);

    // Deterministic WSL2 path translation & quoted CMake command builder.
    REQUIRE(WslLinuxBuilder::windowsToWslPath("D:\\MyApps\\Plugit") == "/mnt/d/MyApps/Plugit");
    REQUIRE(WslLinuxBuilder::windowsToWslPath("C:/Users/Audio Dev/Out") == "/mnt/c/Users/Audio Dev/Out");
    REQUIRE(WslLinuxBuilder::windowsToWslPath("//wsl.localhost/Ubuntu/home/me/Plugit") == "/home/me/Plugit");
    REQUIRE(WslLinuxBuilder::windowsToWslPath("/opt/plugit-sdk") == "/opt/plugit-sdk");

    const std::string wslCmd = WslLinuxBuilder::buildCmakeShellCommand(
        report,
        req,
        "/mnt/c/Users/Audio Dev/build_src",
        "/mnt/c/Users/Audio Dev/build_src/build_linux",
        "/mnt/d/MyApps/Plugit",
        "/mnt/d/MyApps/Plugit/build/win-release/_deps");
    REQUIRE(wslCmd.find("'/mnt/c/Users/Audio Dev/build_src'") != std::string::npos);
    REQUIRE(wslCmd.find("-DPLUGIT_SDK_DIR='/mnt/d/MyApps/Plugit'") != std::string::npos);
    REQUIRE(wslCmd.find("-DPLUGIT_DEPS_CACHE='/mnt/d/MyApps/Plugit/build/win-release/_deps'") != std::string::npos);
}

TEST_CASE("Cross-Platform Export: PatchSerialization targetPlatform round-trip & ExportDialogComponent UX", "[phase7][crossplatform]")
{
    auto doc = makeExportablePatch(false);
    {
        auto& ec = doc.exportConfig();
        ec.targetPlatform = "macos-source";
        ec.exportFormats = {"Standalone", "VST3", "CLAP", "AU", "AUv3"};
    }
    const auto j = doc.toJson();
    PatchDocument reloaded;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    std::string err;
    REQUIRE(reloaded.fromJson(j, reg, &err));
    REQUIRE(reloaded.exportConfig().targetPlatform == "macos-source");
    REQUIRE(reloaded.exportConfig().exportFormats.size() == 5);

    GuiInitGuardCross gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    ExportDialogComponent dlg(proc);
    dlg.setSize(900, 660);

    auto assertUiClean = [&](const char* label) {
        INFO(label);
        REQUIRE_FALSE(dlg.hasVisibleChildOverlap());
        std::vector<std::string> findings;
        const size_t focusCount = StudioAccessibility::auditFocusableControls(dlg, &findings);
        REQUIRE(focusCount > 0);
        REQUIRE(findings.empty());
    };

    REQUIRE(dlg.selectedTargetPlatform() == ExportTargetPlatform::Windows);
    REQUIRE(dlg.buildButtonText() == "Build Binaries");
    assertUiClean("Windows default");

    dlg.setSelectedTargetPlatform(ExportTargetPlatform::MacOsSource);
    REQUIRE(dlg.selectedTargetPlatform() == ExportTargetPlatform::MacOsSource);
#ifndef __APPLE__
    REQUIRE_FALSE(dlg.isBuildButtonEnabled());
#endif
    REQUIRE(dlg.buildButtonText() == "Mac / CI Only");
    REQUIRE(dlg.diagnosticsText().contains("MACOS_CANNOT_COMPILE_ON_WINDOWS"));
    REQUIRE(dlg.diagnosticsText().contains("cannot be compiled on a Windows PC"));
    assertUiClean("MacOsSource mode");

    dlg.setSelectedTargetPlatform(ExportTargetPlatform::Linux);
    REQUIRE(dlg.selectedTargetPlatform() == ExportTargetPlatform::Linux);
    REQUIRE(dlg.buildButtonText() == "Build Linux (WSL2)");
    assertUiClean("Linux mode");

    dlg.setSelectedTargetPlatform(ExportTargetPlatform::Windows);
    REQUIRE(dlg.buildButtonText() == "Build Binaries");
    dlg.setPackagingPanelExpanded(true);
    assertUiClean("Windows expanded packaging");

    StudioPreferences freshPrefs;
    freshPrefs.resetToDefaults();
    REQUIRE_FALSE(freshPrefs.skipWelcomeOnStartup);
    WelcomeModalComponent welcome(proc, freshPrefs);
    welcome.setSize(960, 640);
    REQUIRE_FALSE(welcome.isSkipOnStartupChecked());
}
