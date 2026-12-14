// Phase 7 Section P (7.208 - 7.214): Custom Native C++ Node SDK Header, Examples,
// Patch Persistence, Export Validation Error Codes, CMake Codegen & ExportDialog Row.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit_sdk/PlugitNodeSdk.h"
#include <juce_events/juce_events.h>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;
using namespace plugit::sdk;

namespace {

struct GuiInitGuardP {
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDirP {
    std::filesystem::path dir;
    explicit TempDirP(const char* tag)
        : dir(std::filesystem::temp_directory_path() / (std::string("plugit_p7p_") + tag))
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirP()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::string readAllTextP(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void writeAllTextP(const std::filesystem::path& p, const std::string& s)
{
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    REQUIRE(ofs.is_open());
    ofs << s;
    ofs.flush();
}

bool hasIssueCode(const std::vector<ExportValidationIssue>& issues, const char* code)
{
    for (const auto& i : issues) {
        if (i.code == code)
            return true;
    }
    return false;
}

bool hasUnnamedFocusableP(juce::Component& root)
{
    if (root.getWantsKeyboardFocus() && root.isVisible() && root.getTitle().isEmpty() && root.getName().isEmpty())
        return true;
    for (auto* child : root.getChildren()) {
        if (child != nullptr && hasUnnamedFocusableP(*child))
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("Phase 7 Section P: Reference SDK example nodes compile pure C++20 and process zero-alloc DSP (7.208, 7.213)", "[phase7][sdk]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    CustomNodeRegistrar::registerAll(reg);

    REQUIRE(reg.contains("com.plugit.examples.saturator"));
    REQUIRE(reg.contains("com.plugit.examples.svf_filter"));

    auto sat = reg.create("com.plugit.examples.saturator");
    auto flt = reg.create("com.plugit.examples.svf_filter");
    REQUIRE(sat != nullptr);
    REQUIRE(flt != nullptr);

    sat->prepare(48000.0, kSubBlockSize);
    flt->prepare(48000.0, kSubBlockSize);

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{}, cvBuf{};
    for (size_t s = 0; s < kSubBlockSize; ++s) {
        inL[s] = std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(s) / 48000.0f);
        inR[s] = inL[s];
    }

    // 1. Saturator nonlinear compression under ScopedNoAllocs
    sat->setParameter(0, 8.0f); // High drive
    sat->setParameter(2, 1.0f); // Full wet
    std::array<PortView, 2> satIns{PortView{SignalType::Audio, inL}, PortView{SignalType::Audio, inR}};
    std::array<PortView, 2> satOuts{PortView{SignalType::Audio, outL}, PortView{SignalType::Audio, outR}};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    {
        plugit::testing::ScopedNoAllocs guard;
        sat->processSubBlock(ctx, satIns, satOuts);
        REQUIRE(guard.count() == 0);
    }
    float peakOut = 0.0f;
    for (float v : outL) {
        REQUIRE(std::isfinite(v));
        peakOut = std::max(peakOut, std::abs(v));
    }
    REQUIRE(peakOut > 0.4f);
    REQUIRE(peakOut <= 1.05f);

    // 2. ZDF SVF custom filter under ScopedNoAllocs
    flt->setParameter(0, 500.0f);
    flt->setParameter(2, 0.0f); // LP
    std::array<PortView, 3> fltIns{
        PortView{SignalType::Audio, inL},
        PortView{SignalType::Audio, inR},
        PortView{SignalType::CV, cvBuf},
    };
    {
        plugit::testing::ScopedNoAllocs guard;
        flt->processSubBlock(ctx, fltIns, satOuts);
        REQUIRE(guard.count() == 0);
    }
    float maxLp = 0.0f;
    for (float v : outL) {
        REQUIRE(std::isfinite(v));
        maxLp = std::max(maxLp, std::abs(v));
    }
    REQUIRE(maxLp > 0.05f);
}

TEST_CASE("Phase 7 Section P: PatchDocument customCppNodes round-trip & ExportValidator SDK error codes (7.209, 7.211)", "[phase7][sdk]")
{
    TempDirP tmp("val");
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // Default patch without custom nodes must omit "customCppNodes" JSON key
    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    const auto cleanJson = doc.toJson();
    REQUIRE_FALSE(cleanJson.contains("customCppNodes"));

    // Attach valid example node and verify JSON round-trip
    doc.addCustomCppNode(CustomCppNodeSpec{
        "com.plugit.examples.saturator",
        "Custom Saturator",
        "sdk/examples/CustomSaturatorNode.cpp",
        1
    }, true);
    const auto roundJson = doc.toJson();
    REQUIRE(roundJson.contains("customCppNodes"));
    REQUIRE(roundJson["customCppNodes"].size() == 1);

    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(roundJson, reg));
    REQUIRE(reloaded.customCppNodes().size() == 1);
    REQUIRE(reloaded.customCppNodes()[0].typeId == "com.plugit.examples.saturator");

    const std::filesystem::path sdkRoot(PLUGIT_REPO_ROOT);

    // 1. Valid SDK examples pass ExportValidator cleanly
    {
        const auto okCheck = ExportValidator::validateCustomNodeSource(reloaded.customCppNodes()[0], sdkRoot);
        REQUIRE(okCheck.valid);
        REQUIRE(okCheck.detectedTypeId == "com.plugit.examples.saturator");
    }

    // 2. Reserved prefix error
    {
        CustomCppNodeSpec badPrefix{"fx.override_builtin", "Bad", (sdkRoot / "sdk/examples/CustomSaturatorNode.cpp").string(), 1};
        const auto res = ExportValidator::validateCustomNodeSource(badPrefix, sdkRoot);
        REQUIRE_FALSE(res.valid);
        REQUIRE(hasIssueCode(res.issues, "CUSTOM_NODE_RESERVED_PREFIX"));
    }

    // 3. Path traversal / non-cpp rejection
    {
        CustomCppNodeSpec badPath{"com.test.badpath", "BadPath", "../outside/evil.cpp", 1};
        const auto res = ExportValidator::validateCustomNodeSource(badPath, sdkRoot);
        REQUIRE_FALSE(res.valid);
        REQUIRE(hasIssueCode(res.issues, "CUSTOM_NODE_UNSAFE_PATH"));
    }

    // 4. Missing source error
    {
        CustomCppNodeSpec missing{"com.test.missing", "Missing", (tmp.dir / "does_not_exist.cpp").string(), 1};
        const auto res = ExportValidator::validateCustomNodeSource(missing, sdkRoot);
        REQUIRE_FALSE(res.valid);
        REQUIRE(hasIssueCode(res.issues, "CUSTOM_NODE_SOURCE_MISSING"));
    }

    // 5. ABI mismatch & forbidden JUCE include
    const auto badAbiPath = tmp.dir / "BadAbiNode.cpp";
    writeAllTextP(badAbiPath, R"(
#include "plugit_sdk/PlugitNodeSdk.h"
#include <juce_core/juce_core.h>
PLUGIT_NODE_SDK_DECLARE_ABI(99);
PLUGIT_REGISTER_CUSTOM_NODE(DummyNode, "com.test.badabi", "Bad ABI", "Custom")
)");
    {
        CustomCppNodeSpec badAbi{"com.test.badabi", "BadAbi", badAbiPath.string(), 1};
        const auto res = ExportValidator::validateCustomNodeSource(badAbi, sdkRoot);
        REQUIRE_FALSE(res.valid);
        REQUIRE(hasIssueCode(res.issues, "CUSTOM_NODE_ABI_MISMATCH"));
    }
}

TEST_CASE("Phase 7 Section P: ManifestCodegen compiles & registers custom C++ nodes and ExportDialog exposes row (7.210, 7.212)", "[phase7][sdk]")
{
    GuiInitGuardP gui;
    TempDirP tmp("codegen");

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    CustomNodeRegistrar::registerAll(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    doc.addNode(reg, "com.plugit.examples.saturator", 260.0f, 120.0f);
    doc.addCustomCppNode(CustomCppNodeSpec{
        "com.plugit.examples.saturator",
        "Custom Saturator",
        "sdk/examples/CustomSaturatorNode.cpp",
        1
    }, false);

    ExportRequest req;
    req.outputDir = tmp.dir / "stage";
    req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.customCppNodes.size() == 1);

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);
    REQUIRE(gen.customNodePaths.size() == 1);
    REQUIRE(std::filesystem::exists(gen.stagingDir / "custom_nodes" / "0_CustomSaturatorNode.cpp"));

    const auto cmakeText = readAllTextP(gen.cmakeListsPath);
    REQUIRE(cmakeText.find("custom_nodes/0_CustomSaturatorNode.cpp") != std::string::npos);
    REQUIRE(cmakeText.find("${PLUGIT_SDK_DIR}/sdk/include") != std::string::npos);

    const auto regText = readAllTextP(gen.nodesRegisterPath);
    REQUIRE(regText.find("plugit_sdk/PlugitNodeSdk.h") != std::string::npos);
    REQUIRE(regText.find("CustomNodeRegistrar::registerAll(registry);") != std::string::npos);
    REQUIRE(regText.find("register_com_plugit_examples_saturator") == std::string::npos);

    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.patchDocument().addCustomCppNode(doc.customCppNodes()[0], false);
    ExportDialogComponent dlg(proc);
    dlg.setSize(900, 660);
    REQUIRE(dlg.customNodesSummaryText().contains("1"));
    REQUIRE_FALSE(hasUnnamedFocusableP(dlg));
}
