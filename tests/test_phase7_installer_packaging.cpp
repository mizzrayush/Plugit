// Phase 7 Section Q (7.215 - 7.221): Windows Installer (.iss / ISCC.exe),
// Opt-in Authenticode Signing, Redaction, ExportDialog Panel & CLI Flags Tests.
#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/InstallerCodegen.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiInitGuardQ {
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDirQ {
    std::filesystem::path dir;
    explicit TempDirQ(const char* tag)
        : dir(std::filesystem::temp_directory_path() / (std::string("plugit_p7q_") + tag))
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirQ()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::string readTextQ(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool hasUnnamedFocusableQ(juce::Component& root)
{
    if (root.getWantsKeyboardFocus() && root.isVisible() && root.getTitle().isEmpty() && root.getName().isEmpty())
        return true;
    for (auto* child : root.getChildren()) {
        if (child != nullptr && hasUnnamedFocusableQ(*child))
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("Phase 7 Section Q: installerConfig & signingConfig default OFF and never persist passwords (7.215)", "[phase7][installer]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);

    REQUIRE_FALSE(doc.exportConfig().installerConfig.generateIss);
    REQUIRE_FALSE(doc.exportConfig().installerConfig.buildSetupExe);
    REQUIRE_FALSE(doc.exportConfig().signingConfig.enabled);

    // Default configs stay compact & absent from exportConfig JSON
    const auto cleanJson = doc.toJson();
    REQUIRE_FALSE(cleanJson["exportConfig"].contains("installerConfig"));
    REQUIRE_FALSE(cleanJson["exportConfig"].contains("signingConfig"));

    auto& ec = doc.exportConfig();
    ec.installerConfig.generateIss = true;
    ec.installerConfig.publisherUrl = "https://example.com";
    ec.installerConfig.eulaPath = "assets/eula.txt";
    ec.signingConfig.enabled = true;
    ec.signingConfig.certThumbprint = "AABBCCDDEEFF00112233445566778899";

    auto j = doc.toJson();
    REQUIRE(j["exportConfig"].contains("installerConfig"));
    REQUIRE(j["exportConfig"].contains("signingConfig"));

    // Inject malicious password fields into raw JSON and confirm serialization strips them
    j["exportConfig"]["signingConfig"]["password"] = "TopSecret123";
    j["exportConfig"]["signingConfig"]["pfxPassword"] = "TopSecret456";

    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(j, reg));
    REQUIRE(reloaded.exportConfig().installerConfig.generateIss);
    REQUIRE(reloaded.exportConfig().installerConfig.publisherUrl == "https://example.com");
    REQUIRE(reloaded.exportConfig().signingConfig.enabled);
    REQUIRE(reloaded.exportConfig().signingConfig.certThumbprint == "AABBCCDDEEFF00112233445566778899");

    const auto dumped = reloaded.toJson().dump();
    REQUIRE(dumped.find("TopSecret") == std::string::npos);
    REQUIRE(dumped.find("pfxPassword") == std::string::npos);
}

TEST_CASE("Phase 7 Section Q: InstallerCodegen renders deterministic .iss with escaped paths and toggled components (7.216)", "[phase7][installer]")
{
    TempDirQ tmp("iss");
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadFactoryPreset("init_poly", reg);
    doc.exportConfig().pluginName = "Plugit \"Pro\" Synth";
    doc.exportConfig().companyName = "Acme Audio";
    doc.exportConfig().bundleId = "com.acme.prosynth";
    doc.exportConfig().version = "2.1.4";
    doc.exportConfig().installerConfig.generateIss = true;
    doc.exportConfig().installerConfig.publisherUrl = "https://acme.audio";
    doc.exportConfig().installerConfig.eulaPath = "docs/EULA.txt";
    doc.exportConfig().installerConfig.iconPath = "assets/app.ico";
    doc.exportConfig().installerConfig.samplePackPath = "banks/Piano.plugsamplepack";

    ExportRequest req;
    req.outputDir = tmp.dir / "stage";
    req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    req.formats = {ExportFormat::VST3, ExportFormat::CLAP}; // Standalone intentionally omitted

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);

    InstallerRenderInput in;
    in.report = report;
    in.formats = req.formats;
    in.artefactsDir = tmp.dir / "artefacts";
    in.outputInstallerDir = tmp.dir / "out";

    const auto issA = InstallerCodegen::renderIssScript(in);
    const auto issB = InstallerCodegen::renderIssScript(in);
    REQUIRE(issA == issB); // Deterministic AppId & layout

    REQUIRE(issA.find("AppId={{") != std::string::npos);
    REQUIRE(issA.find("Plugit \"\"Pro\"\" Synth") != std::string::npos);
    REQUIRE(issA.find("ArchitecturesAllowed=x64compatible") != std::string::npos);
    REQUIRE(issA.find("Name: \"vst3\"") != std::string::npos);
    REQUIRE(issA.find("Name: \"clap\"") != std::string::npos);
    REQUIRE(issA.find("Name: \"samples\"") != std::string::npos);
    REQUIRE(issA.find("Name: \"standalone\"") == std::string::npos);
    REQUIRE(issA.find("LicenseFile=docs\\EULA.txt") != std::string::npos);
    REQUIRE(issA.find("SetupIconFile=assets\\app.ico") != std::string::npos);
    REQUIRE(issA.find("AppPublisherURL=https://acme.audio") != std::string::npos);

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);
    REQUIRE_FALSE(gen.issScriptPath.empty());
    REQUIRE(std::filesystem::is_regular_file(gen.issScriptPath));
    REQUIRE(readTextQ(gen.issScriptPath).find("[Setup]") != std::string::npos);
}

TEST_CASE("Phase 7 Section Q: ISCC/signtool missing handling, Authenticode command builder & log redaction (7.217, 7.218)", "[phase7][installer]")
{
    TempDirQ tmp("tools");
    const auto dummyIss = tmp.dir / "demo.iss";
    const auto dummyTarget = tmp.dir / "DemoPlugin.vst3";
    {
        std::ofstream(dummyIss) << "[Setup]\nAppName=Demo\n";
        std::ofstream(dummyTarget) << "binary";
    }

    // Missing ISCC.exe yields clear non-fatal notice + toolMissing flag
    const auto bogusTool = tmp.dir / "nonexistent_tool.exe";
    const auto isccRes = InstallerCodegen::runIsccCompiler(dummyIss, bogusTool);
    REQUIRE_FALSE(isccRes.success);
    REQUIRE(isccRes.toolMissing);
    REQUIRE(isccRes.message.find("ISCC.exe") != std::string::npos);

    // Signing OFF guard
    CodeSigningConfig disabledCfg;
    const auto offRes = InstallerCodegen::runAuthenticodeSign(disabledCfg, dummyTarget, "pw", bogusTool);
    REQUIRE_FALSE(offRes.success);
    REQUIRE(offRes.message.find("disabled") != std::string::npos);

    // Enabled signing with missing signtool.exe
    CodeSigningConfig pfxCfg;
    pfxCfg.enabled = true;
    pfxCfg.pfxPath = "certs/dev.pfx";
    pfxCfg.timestampUrl = "http://timestamp.digicert.com";
    const auto missingSignRes = InstallerCodegen::runAuthenticodeSign(pfxCfg, dummyTarget, "MySecret!Pass", bogusTool);
    REQUIRE_FALSE(missingSignRes.success);
    REQUIRE(missingSignRes.toolMissing);
    REQUIRE(missingSignRes.message.find("signtool.exe") != std::string::npos);

    // Command builder + sensitive arg redaction
    const auto cmd = InstallerCodegen::buildSignCommand("C:/Kits/signtool.exe", pfxCfg, dummyTarget, "UltraSecretPfxPw99");
    REQUIRE(cmd.find("/fd SHA256") != std::string::npos);
    REQUIRE(cmd.find("/tr \"http://timestamp.digicert.com\"") != std::string::npos);
    REQUIRE(cmd.find("/p \"UltraSecretPfxPw99\"") != std::string::npos);

    const auto redacted = InstallerCodegen::redactSensitiveArgs(
        cmd + " --sign-password=AnotherSecret PLUGIT_SIGN_PFX_PASSWORD=EnvSecret");
    REQUIRE(redacted.find("UltraSecretPfxPw99") == std::string::npos);
    REQUIRE(redacted.find("AnotherSecret") == std::string::npos);
    REQUIRE(redacted.find("EnvSecret") == std::string::npos);
    REQUIRE(redacted.find("[REDACTED]") != std::string::npos);
}

TEST_CASE("Phase 7 Section Q: ExportDialogComponent collapsible Windows Installer & Signing panel stays overlap-free (7.219)", "[phase7][installer]")
{
    GuiInitGuardQ gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    ExportDialogComponent dlg(proc);
    dlg.setSize(900, 660);
    REQUIRE_FALSE(dlg.isPackagingPanelExpanded());
    REQUIRE_FALSE(dlg.hasVisibleChildOverlap());
    REQUIRE_FALSE(hasUnnamedFocusableQ(dlg));

    dlg.setPackagingPanelExpanded(true);
    REQUIRE(dlg.isPackagingPanelExpanded());
    REQUIRE_FALSE(dlg.hasVisibleChildOverlap());
    REQUIRE_FALSE(hasUnnamedFocusableQ(dlg));

    dlg.setPackagingPanelExpanded(false);
    REQUIRE_FALSE(dlg.isPackagingPanelExpanded());
    REQUIRE_FALSE(dlg.hasVisibleChildOverlap());
}
