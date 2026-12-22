#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DynamicEqNode.h"
#include "plugit/runtime/DynamicEqWidget.h"
#include "plugit/runtime/LicenseOverlayComponent.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitPerformEditor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <plugit_sdk/PlugitNodeSdk.h>
#include <plugit_sdk/PlugitNodeUiSdk.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <filesystem>
#include <fstream>
#include <mutex>

using namespace plugit;

namespace {

struct Wave6GuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    Wave6GuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

struct TestCustomUiPanel final : public juce::Component {
    plugit::sdk::CustomUiContext ctx;
    explicit TestCustomUiPanel(const plugit::sdk::CustomUiContext& c) : ctx(c)
    {
        setName("CustomTestPanel");
    }
    void triggerParamChange(float v) const
    {
        if (ctx.setParam)
            ctx.setParam(0, v);
    }
};

} // namespace

TEST_CASE("Wave 2.1 runtime: DynamicEqWidget double-click spawn, drag, wheel Q & delete", "[commercial][wave2]")
{
    Wave6GuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t eqId = 0;
    model::SceneWidgetModel w;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        eqId = doc.addNode(proc.registry(), "flt.dynamic_eq_24", 120, 120, false);
        w.id = doc.allocateId();
        w.kind = model::SceneWidgetKind::DynamicEq;
        w.scopeNodeId = eqId;
        w.x = 20.0f; w.y = 40.0f; w.w = 600.0f; w.h = 260.0f;
        doc.scene().widgets.push_back(w);
    }

    const juce::Rectangle<float> bounds(w.x, w.y, w.w, w.h);
    runtime::DynamicEqInteractionState st{};
    // Double-click center spawns Band 0
    REQUIRE(runtime::DynamicEqWidget::handleDoubleClick(proc, bounds, {320.0f, 120.0f}, w, st));
    REQUIRE(st.selectedBand == 0);

    // Drag moves Band 0
    st.draggingBand = 0;
    REQUIRE(runtime::DynamicEqWidget::handleMouseDrag(proc, bounds, {400.0f, 95.0f}, w, st));

    // Wheel adjusts Q
    REQUIRE(runtime::DynamicEqWidget::handleMouseWheel(proc, bounds, {400.0f, 95.0f}, 1.0f, false, w, st));

    // Check band snapshot updated
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto* nm = proc.patchDocument().findNodeRecursive(eqId);
        auto* eq = dynamic_cast<nodes::DynamicEqNode*>(nm->processor.get());
        REQUIRE(eq != nullptr);
        std::array<nodes::DynEqBandSnapshot, nodes::DynamicEqNode::kNumBands> snaps{};
        eq->readBandSnapshot(snaps);
        REQUIRE(snaps[0].params.enabled);
        REQUIRE(snaps[0].params.q > 1.05f);
    }

    // Double-click on Band 0 handle deletes it
    REQUIRE(runtime::DynamicEqWidget::handleDoubleClick(proc, bounds, {400.0f, 95.0f}, w, st));
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto* nm = proc.patchDocument().findNodeRecursive(eqId);
        auto* eq = dynamic_cast<nodes::DynamicEqNode*>(nm->processor.get());
        std::array<nodes::DynEqBandSnapshot, nodes::DynamicEqNode::kNumBands> snaps{};
        eq->readBandSnapshot(snaps);
        REQUIRE_FALSE(snaps[0].params.enabled);
    }
}

TEST_CASE("Wave 2.2 runtime: LicenseOverlayComponent trial, activation, key file & default-OFF guard", "[commercial][wave2]")
{
    Wave6GuiGuard gui;
    const auto tmpState = std::filesystem::temp_directory_path() / "plugit_wave2_lic_state.json";
    std::error_code ec;
    std::filesystem::remove(tmpState, ec);

    // 1. Default processor has licensingUi disabled -> no overlay mounted
    {
        runtime::PlugitAudioProcessor procDef;
        runtime::PlugitPerformEditor edDef(procDef);
        REQUIRE(edDef.licenseOverlay() == nullptr);
    }

    // 2. Opt-in processor mounts overlay with trial, key-file & activation workflow
    runtime::RuntimeConfig cfg;
    cfg.pluginName = "AcmeSynth";
    cfg.companyName = "AcmeAudio";
    cfg.licensingUi.enabled = true;
    cfg.licensingUi.vendorName = "Acme Audio";
    cfg.licensingUi.purchaseUrl = "https://acme.example.com/buy";
    cfg.licensingUi.trialDays = 14;
    cfg.licensingUi.allowOfflineKeyFile = true;

    runtime::PlugitAudioProcessor proc(cfg);
    runtime::PlugitPerformEditor ed(proc);
    auto* ov = ed.licenseOverlay();
    REQUIRE(ov != nullptr);
    ov->setStateFilePathOverrideForTests(tmpState);
    REQUIRE_FALSE(ov->isAuthorized());
    REQUIRE(ov->canOpenPurchaseUrl());

    // Start trial
    REQUIRE(ov->continueTrial());
    REQUIRE(ov->isTrialActive());
    REQUIRE(ov->trialDaysRemaining() == 14);
    REQUIRE(ov->badgeText() == "Trial (14d)");

    // Reject too-short key
    REQUIRE_FALSE(ov->attemptActivate("short", "user@example.com"));
    REQUIRE_FALSE(ov->isAuthorized());

    // Activate via valid offline key file
    const auto keyFile = std::filesystem::temp_directory_path() / "plugit_wave2_test.pluglic";
    {
        std::ofstream ofs(keyFile);
        ofs << R"({"key":"ACME-1234-5678-9012","email":"user@example.com"})";
    }
    REQUIRE(ov->importKeyFile(keyFile));
    REQUIRE(ov->isAuthorized());
    REQUIRE(ov->badgeText() == "Licensed");

    std::filesystem::remove(keyFile, ec);
    std::filesystem::remove(tmpState, ec);
}

TEST_CASE("Wave 2.4 runtime: PLUGIT_REGISTER_CUSTOM_NODE_UI mounts inside ScenePerformComponent", "[commercial][wave2]")
{
    Wave6GuiGuard gui;
    TestCustomUiPanel* livePtr = nullptr;
    constexpr const char* kTestType = "core.audio_out";

    plugit::sdk::CustomNodeUiRegistry::instance().registerFactory(
        kTestType,
        [&](const plugit::sdk::CustomUiContext& ctx) -> std::unique_ptr<juce::Component> {
            auto p = std::make_unique<TestCustomUiPanel>(ctx);
            livePtr = p.get();
            return p;
        });

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    uint64_t outId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        outId = doc.addNode(proc.registry(), kTestType, 200, 120, false);
        doc.scene().width = 920.0f;
        doc.scene().height = 520.0f;
        doc.scene().responsiveLayout = true;

        model::SceneWidgetModel w;
        w.id = doc.allocateId();
        w.kind = model::SceneWidgetKind::CustomNativeView;
        w.label = "Custom UI";
        w.scopeNodeId = outId;
        w.itemsList = kTestType;
        w.x = 600.0f; w.y = 300.0f; w.w = 240.0f; w.h = 160.0f;
        w.anchorLeft = false; w.anchorRight = true;
        w.anchorTop = false; w.anchorBottom = true;
        doc.scene().widgets.push_back(w);
    }

    runtime::ScenePerformComponent perform(proc);
    perform.setSize(1120, 620);
    perform.syncCustomNativeViews();
    REQUIRE(perform.mountedCustomNativeViewCount() == 1u);
    REQUIRE(livePtr != nullptr);

    // Responsive right+bottom anchor moved component right by 200 and down by 100
    REQUIRE(livePtr->getX() == 800);
    REQUIRE(livePtr->getY() == 400);

    // Custom UI callback updates backing node parameter
    livePtr->triggerParamChange(0.42f);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* nm = proc.patchDocument().findNodeRecursive(outId);
        REQUIRE(nm != nullptr);
        REQUIRE(nm->params.at("gain") == Catch::Approx(0.42f).margin(1e-4f));
    }

    plugit::sdk::CustomNodeUiRegistry::instance().unregisterFactory(kTestType);
    perform.syncCustomNativeViews();
    REQUIRE(perform.mountedCustomNativeViewCount() == 0u);
}

TEST_CASE("Wave 2 polish: DynamicEq bottom bar, HTTPS JSON activate/deactivate, & CustomSaturatorUi", "[commercial][wave2]")
{
    Wave6GuiGuard gui;

    // 1. DynamicEqWidget top toolbar (PRE/POST/SC, Freeze, Tilt, Auto) & floating bottom band-inspector paint/interaction
    {
        runtime::PlugitAudioProcessor proc;
        nodes::registerAllBuiltinNodes(proc.registry());
        uint64_t eqId = 0;
        model::SceneWidgetModel w;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            doc.clear(false);
            eqId = doc.addNode(proc.registry(), "flt.dynamic_eq_24", 100, 100, false);
            w.id = doc.allocateId();
            w.kind = model::SceneWidgetKind::DynamicEq;
            w.scopeNodeId = eqId;
            w.x = 0.0f; w.y = 0.0f; w.w = 640.0f; w.h = 300.0f;
            doc.scene().widgets.push_back(w);
        }
        const juce::Rectangle<float> bounds(0.0f, 0.0f, 640.0f, 300.0f);
        runtime::DynamicEqInteractionState st{};
        juce::Component dummy;
        REQUIRE(runtime::DynamicEqWidget::handleDoubleClick(proc, bounds, {320.0f, 120.0f}, w, st));
        REQUIRE(st.selectedBand == 0);
        // Click top-right spectrum source pill (POST -> PRE)
        REQUIRE(runtime::DynamicEqWidget::handleMouseDown(proc, dummy, bounds, {460.0f, 11.0f}, false, w, st));
        REQUIRE(st.spectrumSource == 1);
        // Render floating inspector bar into offscreen image without crashing
        juce::Image img(juce::Image::ARGB, 640, 300, true);
        juce::Graphics g(img);
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        runtime::DynamicEqWidget::paint(g, bounds, w, proc.patchDocument(), st);
    }

    // 2. LicenseOverlayComponent built-in HTTPS JSON activation & deactivation
    {
        const auto tmpState = std::filesystem::temp_directory_path() / "plugit_wave2_https_lic.json";
        std::error_code ec;
        std::filesystem::remove(tmpState, ec);
        runtime::RuntimeConfig cfg;
        cfg.pluginName = "CloudSynth";
        cfg.companyName = "CloudCo";
        cfg.enableNetworking = true;
        cfg.licensingUi.enabled = true;
        cfg.licensingUi.activationEndpointUrl = "https://api.example.com/activate";
        runtime::PlugitAudioProcessor proc(cfg);
        runtime::LicenseOverlayComponent ov(proc);
        ov.setStateFilePathOverrideForTests(tmpState);
        int postCalls = 0;
        std::string lastAction;
        ov.setHttpPostFnForTests([&](const std::string& url, const std::string& body, std::string& resp, std::string&) {
            ++postCalls;
            REQUIRE(url.rfind("https://", 0) == 0);
            if (body.find("\"deactivate\"") != std::string::npos) {
                lastAction = "deactivate";
                resp = R"({"ok":true})";
                return true;
            }
            lastAction = "activate";
            if (body.find("BAD-KEY-0000") != std::string::npos) {
                resp = R"({"authorized":false,"message":"Key revoked."})";
                return true;
            }
            resp = R"({"authorized":true,"message":"Welcome!"})";
            return true;
        });

        REQUIRE_FALSE(ov.attemptActivate("BAD-KEY-0000", "a@b.com"));
        REQUIRE(ov.statusText().contains("revoked"));
        REQUIRE(ov.attemptActivate("GOOD-KEY-9999", "a@b.com"));
        REQUIRE(ov.isAuthorized());
        REQUIRE(lastAction == "activate");
        REQUIRE(ov.deactivateLicense());
        REQUIRE_FALSE(ov.isAuthorized());
        REQUIRE(lastAction == "deactivate");
        REQUIRE(postCalls == 3);
        std::filesystem::remove(tmpState, ec);
    }

    // 3. Shipped sdk/examples/CustomSaturatorUi.cpp mounts cleanly for com.plugit.examples.saturator
    {
        REQUIRE(plugit::sdk::CustomNodeUiRegistry::instance().hasFactory("com.plugit.examples.saturator"));
        runtime::PlugitAudioProcessor proc;
        nodes::registerAllBuiltinNodes(proc.registry());
        plugit::sdk::CustomNodeRegistrar::registerAll(proc.registry());
        uint64_t satId = 0;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            doc.clear(false);
            satId = doc.addNode(proc.registry(), "com.plugit.examples.saturator", 160, 120, false);
            REQUIRE(satId != 0);
            model::SceneWidgetModel w;
            w.id = doc.allocateId();
            w.kind = model::SceneWidgetKind::CustomNativeView;
            w.scopeNodeId = satId;
            w.itemsList = "com.plugit.examples.saturator";
            w.x = 20.0f; w.y = 20.0f; w.w = 320.0f; w.h = 220.0f;
            doc.scene().widgets.push_back(w);
        }
        runtime::ScenePerformComponent perform(proc);
        perform.setSize(920, 520);
        perform.syncCustomNativeViews();
        REQUIRE(perform.mountedCustomNativeViewCount() == 1u);
    }
}
