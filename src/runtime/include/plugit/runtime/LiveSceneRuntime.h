#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/runtime/GameRuntimeSession.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/LiveSceneZones.h"
#include "plugit/runtime/Scene3DPbrRenderer.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include "plugit/runtime/XInputGamepadPoller.h"
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::runtime {

class PlugitAudioProcessor;

// Thread-safe deep copy of a 3D render frame + owned geometry/particles for the OpenGL thread.
struct Scene3DRenderSnapshot {
    Scene3DRenderPacket packet{};
    std::vector<core::scene::MeshData> ownedMeshes;
    std::vector<int> objectMeshIndices;
    std::vector<core::scene::ParticleState> ownedParticles;
    uint64_t revision = 0;
};

// Live 60fps Scene Graph Evaluator & Interactive Viewport Controller shared identically by
// ScenePerformComponent (Perform/Exported VST3) and PlugitStudio inline Canvas/Pin previews.
// Strictly runs on UI/Message Thread; audio thread communicates purely lock-free via SceneInputStateBank,
// PhysicsToAudioRing<1024>, SpatialAudioStateBank, and VisualTelemetryBridge (ADR-006).
class LiveSceneRuntime {
public:
    enum class EditObjectTool : uint8_t { Move = 0, RotateX = 1, RotateY = 2, RotateZ = 3, Scale = 4 };

    LiveSceneRuntime();
    ~LiveSceneRuntime();

    LiveSceneRuntime(const LiveSceneRuntime&) = delete;
    LiveSceneRuntime& operator=(const LiveSceneRuntime&) = delete;

    // Evaluates wired 2D/3D/Physics/Spatial/Game subgraphs and updates rendered images.
    void tickAndRender(
        PlugitAudioProcessor& processor,
        const core::VisualTelemetryFrame& tele,
        int targetWidth,
        int targetHeight,
        float dtSec = 1.0f / 60.0f,
        bool skipSoftware3DRaster = false);

    void resetSimulation(PlugitAudioProcessor& processor);

    [[nodiscard]] bool hasLiveSceneContent() const noexcept { return hasLiveContent_; }
    [[nodiscard]] bool has3DContent() const noexcept { return has3DContent_; }
    [[nodiscard]] bool wants60Fps() const noexcept { return wants60Fps_; }
    [[nodiscard]] uint64_t primarySceneNodeId() const noexcept { return primarySceneNodeId_; }
    [[nodiscard]] const juce::Image& getSceneImage(uint64_t sceneNodeId) const noexcept;
    [[nodiscard]] const juce::Image& getPrimarySceneImage() const noexcept { return primaryImage_; }
    [[nodiscard]] bool has2DOverlay() const noexcept { return has2DOverlay_; }
    [[nodiscard]] const juce::Image& get2DOverlayImage() const noexcept { return overlay2DImage_; }
    [[nodiscard]] bool copy3DRenderSnapshot(Scene3DRenderSnapshot& out) const;
    [[nodiscard]] const Scene3DRenderPacket& lastPacket() const noexcept { return lastPacket_; }
    [[nodiscard]] std::string lastDiagnostic() const;
    [[nodiscard]] std::string getActiveShaderCode() const;

    // Render PBR preview sphere for Material Browser & Scene 3D Material inline preview (5.93)
    [[nodiscard]] juce::Image renderMaterialSpherePreview(
        const core::scene::PbrMaterialDesc& mat,
        std::optional<core::scene::SurfaceProgramDesc> surf = std::nullopt,
        int sizePx = 128,
        float yawDeg = 35.0f,
        float envIntensity = 1.0f);

    // Interactive Zones & Perform/Edit Controls
    [[nodiscard]] LiveSceneZones& zones() noexcept { return zones_; }
    [[nodiscard]] const LiveSceneZones& zones() const noexcept { return zones_; }
    [[nodiscard]] XInputGamepadPoller& gamepadPoller() noexcept { return gamepadPoller_; }
    [[nodiscard]] GameRuntimeSession& gameSession() noexcept { return gameSession_; }
    [[nodiscard]] const GameRuntimeSession& gameSession() const noexcept { return gameSession_; }

    void setShowZones(bool show) noexcept { showZones_ = show; }
    [[nodiscard]] bool showZones() const noexcept { return showZones_; }
    void setEditZonesMode(bool edit) noexcept { zones_.setEditZonesMode(edit); }
    [[nodiscard]] bool editZonesMode() const noexcept { return zones_.editZonesMode(); }

    void setEditObjectsMode(bool edit) noexcept { editObjectsMode_ = edit; selected3DNodeId_ = 0; }
    [[nodiscard]] bool editObjectsMode() const noexcept { return editObjectsMode_; }
    void setEditObjectTool(EditObjectTool tool) noexcept { editTool_ = tool; }
    [[nodiscard]] EditObjectTool editObjectTool() const noexcept { return editTool_; }
    [[nodiscard]] uint64_t selected3DNodeId() const noexcept { return selected3DNodeId_; }
    [[nodiscard]] uint64_t lastPicked3DNodeId() const noexcept { return lastPicked3DNodeId_; }
    [[nodiscard]] uint64_t pickTriggerCount() const noexcept { return pickTriggerCount_; }
    [[nodiscard]] uint64_t active3DControlNodeId() const noexcept { return active3DControlNodeId_; }
    [[nodiscard]] uint64_t dragging3DJackSrcId() const noexcept { return dragging3DJackSrcId_; }
    [[nodiscard]] size_t rendered3DCableCount() const noexcept { return rendered3DCableCount_; }

    void setPausedWhenHidden(bool paused) noexcept { pausedWhenHidden_ = paused; }
    [[nodiscard]] bool isPausedWhenHidden() const noexcept { return pausedWhenHidden_; }

    // Viewport mouse/key routing across Zones, 3D Edit Objects, Jolt Grab/Flick & Orbit Camera
    bool handleMouseMove(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds);
    bool handleMouseDown(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds, bool rightClick, bool shiftDown);
    bool handleMouseDrag(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds, bool shiftDown);
    void handleMouseUp(PlugitAudioProcessor& proc, bool cancelEscape = false);
    bool handleMouseDoubleClick(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds);
    bool handleMouseWheel(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds, float wheelDeltaY, bool shiftDown);
    bool handleKeyEvent(PlugitAudioProcessor& proc, int keyCode, bool isDown);

    // Exposes compiled surface program for Material inspector / tests
    [[nodiscard]] static std::optional<core::scene::SurfaceProgramDesc> compileSurfaceForNode(
        const model::PatchDocument& doc,
        uint64_t surfaceOrMaterialNodeId);

private:
    struct CachedBodyLink {
        uint64_t bodyId = 0;
        uint64_t shapeOrModelNodeId = 0;
        core::scene::PhysicsBodyMotion motion = core::scene::PhysicsBodyMotion::Dynamic;
        uint32_t soundSlot = 0;
        bool hasSoundSlot = false;
    };

    void rebuildPhysicsIfNeeded(PlugitAudioProcessor& proc);
    [[nodiscard]] core::scene::PbrMaterialDesc resolveMaterialChain(
        const model::PatchDocument& doc,
        uint64_t shapeOrModelNodeId,
        std::optional<core::scene::SurfaceProgramDesc>& outSurf) const;
    [[nodiscard]] core::scene::Vec2 toRenderSpace2D(
        juce::Point<float> pt,
        juce::Rectangle<float> bounds) const noexcept;
    [[nodiscard]] const core::scene::MeshData* resolveMeshForNode(
        const model::PatchDocument& doc,
        uint64_t nodeId);
    void append3DSubgraph(
        PlugitAudioProcessor& proc,
        uint64_t rootNodeId,
        const core::VisualTelemetryFrame& tele,
        Scene3DRenderPacket& packet,
        float dtSec);
    void publish3DSnapshot(const Scene3DRenderPacket& src);

    Scene3DPbrRenderer pbrRenderer_;
    LiveScene2DRenderer renderer2d_;
    LiveSceneZones zones_;
    XInputGamepadPoller gamepadPoller_;
    GameRuntimeSession gameSession_;
    std::vector<uint64_t> activeScriptNodeIds_;
    juce::Rectangle<float> lastViewportBounds_{0.0f, 0.0f, 320.0f, 200.0f};

    std::array<core::scene::MeshData, 7> parametricMeshes_{};
    core::scene::MeshData knobMesh_{};
    core::scene::MeshData jackMesh_{};
    std::unordered_map<uint64_t, core::scene::MeshData> dynamicCableMeshes_;
    core::scene::MeshData dragPreviewCableMesh_{};
    struct Jack3DWorldInfo {
        uint64_t nodeId = 0;
        core::scene::Vec3 worldPos{};
        core::scene::Vec3 worldNormal{0.0f, 0.0f, 1.0f};
        bool isOutput = false;
        uint8_t signalKind = 0;
        uint8_t colorIndex = 1;
        float liveLevel = 0.0f;
    };
    std::unordered_map<uint64_t, Jack3DWorldInfo> jackWorldInfos_;
    size_t rendered3DCableCount_ = 0;
    bool parametricReady_ = false;
    std::unordered_map<uint64_t, core::scene::MeshData> derivedMeshes_;
    std::unordered_map<uint64_t, uint64_t> derivedMeshHashes_;
    core::scene::AsyncSdfJoinWorker sdfJoinWorker_;
    uint64_t pendingSdfNodeId_ = 0;
    uint64_t pendingSdfHash_ = 0;
    std::unordered_map<uint64_t, core::scene::ParticleSystemSim> particleSims_;
    std::vector<core::scene::ParticleState> mergedParticles_;
    std::unordered_map<uint64_t, core::scene::BuiltWorld3D> world3dCache_;
    std::unordered_map<uint64_t, juce::Image> renderedImages_;
    std::unordered_map<uint64_t, uint64_t> nodeToPhysicsBodyId_;
    std::vector<CachedBodyLink> physicsLinks_;
    std::vector<uint64_t> lastPacketObjNodeIds_;
    Scene3DRenderPacket lastPacket_{};
    mutable std::mutex snapshotMutex_;
    Scene3DRenderSnapshot snapshot3D_{};
    uint64_t snapshotRevision_ = 0;

    uint64_t physicsGraphHash_ = 0;
    uint64_t primarySceneNodeId_ = 0;
    juce::Image primaryImage_;
    juce::Image sw3dScratch_;
    juce::Image overlay2DImage_;
    bool has2DOverlay_ = false;
    bool hasLiveContent_ = false;
    bool has3DContent_ = false;
    bool wants60Fps_ = false;
    bool pausedWhenHidden_ = false;
    bool nodeShowZones_ = false;
    uint64_t zoneDescHash_ = 0;
    float elapsedSec_ = 0.0f;
    std::string lastDiagnostic_;
    std::string activeShaderCode_;
    mutable std::mutex shaderCodeMutex_;

    // Interactive viewport state (Camera orbit, Jolt Grab/Flick, Edit Objects)
    bool showZones_ = false;
    bool editObjectsMode_ = false;
    EditObjectTool editTool_ = EditObjectTool::Move;
    uint64_t selected3DNodeId_ = 0;
    uint64_t grabbedBodyId_ = 0;
    bool orbitingCamera_ = false;
    juce::Point<float> lastDragPt_{};
    juce::Point<float> lastDragVel_{};
    float camYawDeg_ = 30.0f;
    float camPitchDeg_ = 22.0f;
    float camDistance_ = 6.5f;
    core::scene::Vec3 camTarget_{0.0f, 0.6f, 0.0f};
    core::scene::Vec3 editStartPos_{};
    core::scene::Vec3 editStartRot_{};
    float editStartRotDeg_ = 0.0f;
    float editStartScale_ = 1.0f;
    bool editDragActive_ = false;

    // Interactive Headless Scene Control & Game Menu state
    uint64_t activeControlNodeId_ = 0;
    core::scene::SceneControlKind activeControlKind_{};
    juce::Rectangle<float> activeControlRect_{};
    float activeControlStartVal_ = 0.0f;
    uint64_t activeGameMenuNodeId_ = 0;
    std::string activeGameMenuSpec_;
    int gameMenuSelectedIdx_ = 0;
    std::vector<LiveScene2DRenderer::GameMenuItem> gameMenuItems_;

    // QuickJS drag pointer capture & 3D object ray-pick DSP param binding state
    uint64_t capturedScriptNodeId_ = 0;
    uint32_t capturedScriptCanvasIdx_ = 1;
    uint64_t capturedScriptElemId_ = 0;
    uint64_t lastPicked3DNodeId_ = 0;
    uint64_t pickTriggerCount_ = 0;

    // Interactive 3D modular controls & draggable 3D catenary patch cables
    uint64_t active3DControlNodeId_ = 0;
    core::scene::Control3DKind active3DControlKind_ = core::scene::Control3DKind::Knob;
    float active3DControlStartVal_ = 0.5f;
    uint64_t dragging3DJackSrcId_ = 0;
    bool dragging3DJackSrcIsOutput_ = true;
    uint8_t dragging3DJackSignalKind_ = 0;
    uint64_t dragging3DJackMovingCableId_ = 0;
    uint64_t hovered3DJackDstId_ = 0;
    core::scene::Vec3 dragCableEndWorld_{};
};

} // namespace plugit::runtime
