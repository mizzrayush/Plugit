#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::runtime {

class PlugitAudioProcessor;

struct Game2DCoin {
    core::scene::Vec2 pos{};
    bool collected = false;
};

struct Game2DEnemy {
    core::scene::Actor2DState state{};
    float patrolMinX = 2.0f;
    float patrolMaxX = 12.0f;
};

struct Game2DSessionState {
    bool active = false;
    uint64_t worldNodeId = 0;
    uint32_t activeLevel = 1;
    uint32_t widthTiles = 32;
    uint32_t heightTiles = 14;
    uint32_t parallaxLayers = 6;
    float scrollSpeed = 1.0f;
    core::scene::World2DSim sim{};
    core::scene::Actor2DState player{};
    core::scene::Sprite2DDesc playerSprite{};
    bool hasCustomSprite = false;
    std::vector<Game2DCoin> coins;
    std::vector<Game2DEnemy> enemies;
    std::vector<core::scene::Vec2> hazards;
    core::scene::Vec2 goalPos{28.0f, 11.5f};
    core::scene::Vec2 cameraPos{4.0f, 9.0f};
    float cameraShake = 0.0f;
    float invulnTimer = 0.0f;
    bool prevJumpHeld = false;
    bool prevDashHeld = false;
    bool levelWon = false;
    bool gameOver = false;
    bool topDownMode = false;
    bool facingRight = true;
    float spriteAnimTime = 0.0f;
    uint64_t configHash = 0;
};

struct Game3DCoin {
    core::scene::Vec3 pos{};
    bool collected = false;
};

struct Game3DSessionState {
    bool active = false;
    uint64_t worldNodeId = 0;
    float tileSize = 2.0f;
    float ambient = 0.6f;
    float enemySpeed = 2.2f;
    core::scene::Char3DCameraMode cameraMode = core::scene::Char3DCameraMode::ThirdPerson;
    core::scene::BuiltWorld3D builtWorld{};
    core::scene::Actor3DState player{};
    std::vector<Game3DCoin> coins;
    std::vector<core::scene::Actor3DState> enemies;
    std::vector<core::scene::Vec3> hazards;
    float invulnTimer = 0.0f;
    bool prevJumpHeld = false;
    bool levelWon = false;
    bool gameOver = false;
    uint64_t builtHash = 0;

    bool meshesReady = false;
    core::scene::MeshData playerMesh{};
    core::scene::MeshData enemyMesh{};
    core::scene::MeshData coinMesh{};
    core::scene::MeshData goalMesh{};
};

// Interactive 2D & 3D Game World runtime session wired to LiveSceneRuntime (Wave 6).
class GameRuntimeSession {
public:
    void reset();

    [[nodiscard]] bool step2D(
        const model::PatchDocument& doc,
        uint64_t rootNodeId,
        PlugitAudioProcessor& proc,
        const core::scene::SceneInputStateBank& inputBank,
        float dtSec);

    [[nodiscard]] bool step3D(
        const model::PatchDocument& doc,
        uint64_t rootNodeId,
        PlugitAudioProcessor& proc,
        const core::scene::SceneInputStateBank& inputBank,
        Scene3DRenderPacket& outPacket,
        float dtSec,
        float elapsedSec);

    void paint2DWorldOverlay(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::PatchDocument& doc,
        uint64_t rootNodeId,
        float elapsedSec) const;

    [[nodiscard]] const Game2DSessionState& state2D() const noexcept { return state2d_; }
    [[nodiscard]] const Game3DSessionState& state3D() const noexcept { return state3d_; }
    bool loadTilesetAtlas(const juce::File& pngFile, int tilePx = 16);
    void setTilesetAtlas(const juce::Image& atlas, int tilePx = 16);
    [[nodiscard]] bool hasTilesetAtlas() const noexcept { return tilesetAtlas_.isValid() && tilesetTilePx_ > 0; }
    void setInactiveFlags(bool active2D, bool active3D) noexcept
    {
        if (!active2D) state2d_.active = false;
        if (!active3D) state3d_.active = false;
    }

    // Keyboard & gamepad navigation helper for Scene Game Menu (Action / Range / Choice)
    static bool handleGameMenuKey(
        int keyCode,
        std::vector<LiveScene2DRenderer::GameMenuItem>& items,
        int& selectedIdx,
        bool& outActivated);

private:
    void build2DLevel(uint32_t level, uint32_t w, uint32_t h);
    void ensure3DMeshes();

    Game2DSessionState state2d_{};
    Game3DSessionState state3d_{};
    juce::Image tilesetAtlas_;
    int tilesetTilePx_ = 16;
};

} // namespace plugit::runtime
