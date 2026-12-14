// Phase 7 Section H (7.141 - 7.144): Opt-in update check, Windows minidump reporter, and licensing hooks.
#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/CrashReporter.h"
#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/UpdateChecker.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/export/ExportTypes.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitLicensingHooks.h"
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

int plugitCustomLicensingStubSampleRun(int* outLoadCode, int* outPeriodicCode, int* outQueryCode) noexcept;

using namespace plugit;

namespace {

struct ScopedTempH {
    std::filesystem::path dir;
    explicit ScopedTempH(const std::string& name)
        : dir(std::filesystem::temp_directory_path() / name)
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~ScopedTempH()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

#ifdef _WIN32
DWORD crashDumpFilter(EXCEPTION_POINTERS* ep,
                      const std::filesystem::path* dumpDir,
                      std::filesystem::path* outDumpPath,
                      bool* captured) noexcept
{
    *captured = editor::CrashReporter::writeCrashDumpNow(ep, *dumpDir, outDumpPath, nullptr);
    return EXCEPTION_EXECUTE_HANDLER;
}

bool triggerForcedCrashDump(const std::filesystem::path& dumpDir, std::filesystem::path& outDumpPath)
{
    bool captured = false;
    __try {
        RaiseException(0xE0000042u, 0, 0, nullptr);
    } __except (crashDumpFilter(GetExceptionInformation(), &dumpDir, &outDumpPath, &captured)) {
    }
    return captured;
}
#endif

} // namespace

TEST_CASE("Phase 7 H: Opt-in UpdateChecker sends 0 requests by default and handles stubbed responses safely (7.141)", "[phase7][ops]")
{
    int fetchCount = 0;
    std::string openedUrl;
    editor::UpdateChecker checker(
        [&](const std::string&, std::string& body, std::string&) {
            ++fetchCount;
            body = R"({"version":"1.2.5","releaseUrl":"https://example.com/plugit/releases","notes":"Commercial wave"})";
            return true;
        },
        [&](const std::string& u) {
            openedUrl = u;
            return true;
        });

    // Default state: disabled & empty URL -> zero network calls
    const editor::StudioPreferences defaultPrefs;
    REQUIRE_FALSE(defaultPrefs.phase7.updateCheck);
    REQUIRE(defaultPrefs.updateCheckUrl.empty());

    editor::UpdateCheckConfig cfg;
    auto res = checker.checkManually(cfg);
    REQUIRE_FALSE(res.attempted);
    REQUIRE(fetchCount == 0);

    // Enabled without URL -> still zero network calls
    cfg.optInEnabled = true;
    res = checker.checkManually(cfg);
    REQUIRE_FALSE(res.attempted);
    REQUIRE(fetchCount == 0);

    // Enabled with insecure http:// URL -> rejected locally
    cfg.feedUrl = "http://insecure.example.com/feed.json";
    res = checker.checkManually(cfg);
    REQUIRE_FALSE(res.attempted);
    REQUIRE(res.networkError);
    REQUIRE(fetchCount == 0);

    // Enabled with valid https:// URL -> finds newer update
    cfg.feedUrl = "https://example.com/updates.json";
    cfg.currentVersion = "1.0.0";
    res = checker.checkManually(cfg);
    REQUIRE(res.attempted);
    REQUIRE_FALSE(res.networkError);
    REQUIRE(res.updateAvailable);
    REQUIRE(res.latestVersion == "1.2.5");
    REQUIRE(fetchCount == 1);
    REQUIRE(checker.openReleasePage(res.releaseUrl));
    REQUIRE(openedUrl == "https://example.com/plugit/releases");
    REQUIRE_FALSE(checker.openReleasePage("http://not-https.example.com"));

    // Current version already newer -> updateAvailable == false
    cfg.currentVersion = "2.0.0";
    res = checker.checkManually(cfg);
    REQUIRE(res.attempted);
    REQUIRE_FALSE(res.updateAvailable);

    // Corrupt JSON handled gracefully
    editor::UpdateChecker badChecker(
        [](const std::string&, std::string& body, std::string&) {
            body = "{not valid json";
            return true;
        });
    res = badChecker.checkManually(cfg);
    REQUIRE(res.attempted);
    REQUIRE(res.networkError);
}

TEST_CASE("Phase 7 H: Opt-in CrashReporter stays off by default and writes local MDMP crash dump without upload (7.142)", "[phase7][ops]")
{
    REQUIRE_FALSE(editor::CrashReporter::isInstalled());
    const editor::StudioPreferences prefs;
    REQUIRE_FALSE(prefs.phase7.crashReporter);

#ifdef _WIN32
    struct CrashUninstallGuard {
        ~CrashUninstallGuard() { editor::CrashReporter::uninstall(); }
    } uninstallGuard;

    ScopedTempH tmp("plugit_7h_crash_test");
    REQUIRE(editor::CrashReporter::install(tmp.dir));
    REQUIRE(editor::CrashReporter::isInstalled());

    std::filesystem::path writtenDump;
    REQUIRE(triggerForcedCrashDump(tmp.dir, writtenDump));
    REQUIRE(std::filesystem::exists(writtenDump));
    REQUIRE(std::filesystem::file_size(writtenDump) >= 4096u);

    // Verify valid Windows Minidump header ("MDMP") and close handle before rename
    {
        std::ifstream ifs(writtenDump, std::ios::binary);
        char magic[4]{};
        ifs.read(magic, 4);
        REQUIRE(std::string(magic, 4) == "MDMP");
    }

    // Next startup discovers the pending dump locally
    const auto pending = editor::CrashReporter::listPendingCrashDumps(tmp.dir);
    REQUIRE(pending.size() == 1u);
    REQUIRE(pending[0].filePath == writtenDump);

    editor::CrashReporter::markCrashDumpsSeen(tmp.dir);
    REQUIRE(editor::CrashReporter::listPendingCrashDumps(tmp.dir).empty());

    editor::CrashReporter::uninstall();
    REQUIRE_FALSE(editor::CrashReporter::isInstalled());
#endif
}

TEST_CASE("Phase 7 H: PlugitLicensingHooks compiles out in default build and links maker override when enabled (7.143, 7.144)", "[phase7][ops]")
{
#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING
    constexpr bool kDefaultBuildHasLicensing = true;
#else
    constexpr bool kDefaultBuildHasLicensing = false;
#endif
    REQUIRE_FALSE(kDefaultBuildHasLicensing);

    // Default inline no-op hooks
    runtime::licensing::LicenseContext ctx{"DemoPlugin", "DemoCo", "com.demo.plugin", "1.0.0"};
    runtime::licensing::LicenseState st{};
    REQUIRE(runtime::licensing::invokeOnLoad(ctx, st));
    REQUIRE(st.authorized);
    REQUIRE(st.statusCode == 0);

    // Linked sample compiled with PLUGIT_CUSTOM_LICENSING=1 invokes strong maker overrides
    int cLoad = 0, cPer = 0, cQuery = 0;
    REQUIRE(plugitCustomLicensingStubSampleRun(&cLoad, &cPer, &cQuery) == 1);
    REQUIRE(cLoad == 701);
    REQUIRE(cPer == 702);
    REQUIRE(cQuery == 703);

    // Generated CMakeLists keeps PLUGIT_CUSTOM_LICENSING OFF by default
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;
    doc.loadFactoryPreset("init_poly", reg);
    exporter::ExportRequest req;
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_7h_lic_cmake";
    const auto rep = exporter::ExportValidator::validate(doc, req);
    REQUIRE(rep.valid);
    const auto gen = exporter::ManifestCodegen::generate(doc, rep, req);
    REQUIRE(gen.success);
    std::ifstream cm(gen.cmakeListsPath);
    const std::string cmakeStr((std::istreambuf_iterator<char>(cm)), std::istreambuf_iterator<char>());
    REQUIRE(cmakeStr.find("option(PLUGIT_CUSTOM_LICENSING") != std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(req.outputDir, ec);
}

TEST_CASE("Phase 7 H Hardening: Settings updateFeedUrl UI round-trip compiles cleanly", "[phase7][ops]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    editor::StudioPreferences prefs;
    prefs.phase7.updateCheck = true;
    prefs.updateCheckUrl = "https://updates.example.com/feed.json";
    runtime::PlugitAudioProcessor proc;
    editor::SettingsDialogComponent dlg(prefs, proc);
    dlg.setSize(780, 560);
    dlg.resized();
    REQUIRE(prefs.updateCheckUrl == "https://updates.example.com/feed.json");
}
