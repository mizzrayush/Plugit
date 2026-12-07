#pragma once
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::scene {

// 16x16 / 32x32 Pixel Sprite Editor model w/ 6 templates, Flood Fill & Mirror (5.120).
class PixelSpriteEngine {
public:
    void resize(uint32_t gridSize = 16);
    void loadTemplate(std::string_view templateKind);
    void setPixel(int x, int y, uint32_t argb);
    [[nodiscard]] uint32_t getPixel(int x, int y) const noexcept;
    void floodFill(int startX, int startY, uint32_t replacementArgb);
    void mirrorHorizontal();
    void clear(uint32_t argb = 0x00000000u);

    [[nodiscard]] uint32_t gridSize() const noexcept { return desc_.gridSize; }
    [[nodiscard]] const Sprite2DDesc& desc() const noexcept { return desc_; }
    [[nodiscard]] Sprite2DDesc& mutableDesc() noexcept { return desc_; }

private:
    Sprite2DDesc desc_{};
};

// 2D Game World physics, 6-layer parallax, 8 levels, Coyote/Wall-Slide/Dash & Camera Shake (5.117-5.119).
struct Actor2DState {
    Vec2 pos{2.0f, 8.0f};
    Vec2 vel{0.0f, 0.0f};
    bool grounded = false;
    bool wallTouching = false;
    float coyoteTimer = 0.0f;
    float dashTimer = 0.0f;
    int hp = 3;
    int score = 0;
    bool alive = true;
};

class World2DSim {
public:
    void configure(const World2DDesc& desc);
    void setTile(uint32_t tx, uint32_t ty, uint8_t tileValue);
    [[nodiscard]] uint8_t getTile(uint32_t tx, uint32_t ty) const noexcept;
    [[nodiscard]] bool isSolidTile(uint32_t tx, uint32_t ty) const noexcept;

    void stepCharacter(Actor2DState& actor, float moveInputX, bool jumpPressed, bool dashPressed, float dtSec) const noexcept;
    void stepEnemyPatrol(Actor2DState& enemy, const Actor2DState& player, float patrolMinX, float patrolMaxX, float dtSec) const noexcept;
    [[nodiscard]] Vec2 updateFollowCamera(Vec2 currentCam, Vec2 targetPos, float& shakeAmplitude, float dtSec) const noexcept;
    [[nodiscard]] float parallaxLayerOffset(uint32_t layerIdx, float cameraX) const noexcept;

    [[nodiscard]] const World2DDesc& desc() const noexcept { return desc_; }

    static bool applySerializedTilemap(World2DSim& sim, std::string_view spec);

private:
    World2DDesc desc_{};
    std::vector<uint8_t> tiles_;
};

// 3D Game World Engine: 256x256 ASCII map (all 15 glyphs), extruded MeshData + static colliders,
// 1P/3P/FreeFly Character controller, Enemy chase/patrol, and Collectible spin/pickup (5.121-5.122).
struct BuiltWorld3D {
    MeshData geometry;
    std::vector<PhysicsBodyDesc> staticColliders;
    Vec3 playerSpawn{2.0f, 1.5f, 2.0f};
    Vec3 goalPosition{6.0f, 1.0f, 6.0f};
    std::vector<Vec3> coinPositions;
    std::vector<Vec3> checkpointPositions;
    std::vector<Vec3> hazardPositions;
    std::vector<Vec3> enemyPositions;
    uint32_t parsedWidth = 0;
    uint32_t parsedDepth = 0;
    std::array<uint32_t, 15> glyphCounts{};
};

enum class Char3DCameraMode : uint8_t { FirstPerson = 0, ThirdPerson = 1, FreeFly = 2 };

struct Actor3DState {
    Vec3 pos{0.0f, 1.5f, 0.0f};
    Vec3 vel{0.0f, 0.0f, 0.0f};
    float yawDeg = 0.0f;
    bool grounded = true;
    int jumpsRemaining = 2;
    int hp = 5;
    int score = 0;
    bool reachedGoal = false;
};

class World3DGameSim {
public:
    // Recognizes all 15 ASCII glyphs: '.', '#', '/', '\\', 'A', 'V', '=', '~', 'I', 'S', '^', 'o', 'G', 'C', 'P'
    [[nodiscard]] static int glyphIndex(char c) noexcept;
    [[nodiscard]] static BuiltWorld3D buildFromAscii(const World3DBlockMapDesc& mapDesc, float tileSize = 2.0f);

    static void stepCharacter3D(
        Actor3DState& actor,
        Char3DCameraMode mode,
        float moveX,
        float moveZ,
        bool jumpPressed,
        bool sprint,
        float floorHeightY,
        float dtSec) noexcept;

    static void stepEnemy3D(Actor3DState& enemy, Vec3 playerPos, float speed, float dtSec) noexcept;
};

} // namespace plugit::core::scene
