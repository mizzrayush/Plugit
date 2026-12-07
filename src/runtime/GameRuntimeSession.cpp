#include "plugit/runtime/GameRuntimeSession.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

float readNodeParam(const model::NodeModel& n, const char* id, float fallback) noexcept
{
    if (auto it = n.params.find(id); it != n.params.end())
        return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == id)
                return pd.defaultValue;
        }
    }
    return fallback;
}

uint64_t fnvMix(uint64_t h, uint64_t v) noexcept
{
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

std::vector<const model::NodeModel*> collectGameSubgraphNodes(
    const model::PatchDocument& doc,
    uint64_t rootNodeId)
{
    std::vector<const model::NodeModel*> out;
    std::unordered_set<uint64_t> visited;
    std::vector<uint64_t> stack = {rootNodeId};
    while (!stack.empty()) {
        const uint64_t id = stack.back();
        stack.pop_back();
        if (!visited.insert(id).second) continue;
        const auto* n = doc.findNode(id);
        if (n == nullptr || n->bypassed) continue;
        out.push_back(n);
        for (const auto& c : doc.cables()) {
            if (c.dstNodeId == id && c.signalType == core::SignalType::SceneObject)
                stack.push_back(c.srcNodeId);
        }
    }
    return out;
}

bool anyKeyDown(const SceneInputStateBank& bank, std::initializer_list<uint8_t> codes) noexcept
{
    for (uint8_t c : codes) {
        if (bank.isKeyDown(c)) return true;
    }
    return false;
}

} // namespace

void GameRuntimeSession::reset()
{
    state2d_.configHash = 0;
    state2d_.activeLevel = 1;
    state2d_.player = {};
    state2d_.player.score = 0;
    state2d_.gameOver = false;
    state2d_.levelWon = false;
    state2d_.invulnTimer = 0.0f;

    state3d_.builtHash = 0;
    state3d_.player = {};
    state3d_.player.score = 0;
    state3d_.gameOver = false;
    state3d_.levelWon = false;
    state3d_.invulnTimer = 0.0f;
}

void GameRuntimeSession::build2DLevel(uint32_t level, uint32_t w, uint32_t h)
{
    const uint32_t lvl = std::clamp(level, 1u, 8u);
    World2DDesc desc;
    desc.activeLevel = lvl;
    desc.widthTiles = std::clamp(w, 20u, 64u);
    desc.heightTiles = std::clamp(h, 10u, 32u);
    desc.gravity = 24.0f + static_cast<float>(lvl - 1u) * 1.1f;
    state2d_.sim.configure(desc);
    state2d_.widthTiles = desc.widthTiles;
    state2d_.heightTiles = desc.heightTiles;
    state2d_.activeLevel = lvl;

    for (uint32_t x = 0; x < desc.widthTiles; ++x)
        state2d_.sim.setTile(x, desc.heightTiles - 1u, 1u);

    // Level-specific stepped platforms & pit gaps (deterministic per level 1..8)
    for (uint32_t seg = 0; seg < 4u; ++seg) {
        const uint32_t px = 5u + seg * 6u;
        const uint32_t py = desc.heightTiles - 3u - ((seg + lvl) % 3u);
        for (uint32_t k = 0; k < 3u && (px + k + 1u) < desc.widthTiles; ++k)
            state2d_.sim.setTile(px + k, py, 2u);
    }

    const int carryScore = state2d_.player.score;
    state2d_.player = {};
    state2d_.player.pos = {2.0f, static_cast<float>(desc.heightTiles) - 2.0f};
    state2d_.player.hp = 3;
    state2d_.player.score = carryScore;
    state2d_.player.alive = true;
    state2d_.cameraPos = state2d_.player.pos;
    state2d_.cameraShake = 0.0f;
    state2d_.invulnTimer = 0.0f;
    state2d_.levelWon = false;
    state2d_.gameOver = false;

    state2d_.coins.clear();
    for (uint32_t i = 0; i < 6u; ++i) {
        const float cx = 4.5f + static_cast<float>(i) * 4.2f;
        const float cy = static_cast<float>(desc.heightTiles) - 2.8f - static_cast<float>((i + lvl) % 3u);
        state2d_.coins.push_back({{std::min(cx, static_cast<float>(desc.widthTiles) - 3.0f), cy}, false});
    }

    state2d_.enemies.clear();
    const uint32_t enemyCount = std::min<uint32_t>(3u, 1u + (lvl / 2u));
    for (uint32_t i = 0; i < enemyCount; ++i) {
        Game2DEnemy ge;
        const float minX = 6.5f + static_cast<float>(i) * 7.0f;
        const float maxX = std::min(minX + 4.5f, static_cast<float>(desc.widthTiles) - 3.0f);
        ge.patrolMinX = minX;
        ge.patrolMaxX = std::max(minX + 1.5f, maxX);
        ge.state.pos = {(ge.patrolMinX + ge.patrolMaxX) * 0.5f, static_cast<float>(desc.heightTiles) - 1.5f};
        ge.state.vel = {2.2f + 0.2f * static_cast<float>(lvl), 0.0f};
        ge.state.alive = true;
        state2d_.enemies.push_back(ge);
    }

    state2d_.hazards.clear();
    state2d_.hazards.push_back({9.5f + static_cast<float>(lvl), static_cast<float>(desc.heightTiles) - 1.25f});
    state2d_.goalPos = {static_cast<float>(desc.widthTiles) - 2.2f, static_cast<float>(desc.heightTiles) - 2.0f};
}

bool GameRuntimeSession::step2D(
    const model::PatchDocument& doc,
    uint64_t rootNodeId,
    PlugitAudioProcessor& proc,
    const SceneInputStateBank& inputBank,
    float dtSec)
{
    const auto nodes = collectGameSubgraphNodes(doc, rootNodeId);
    const model::NodeModel* worldNode = nullptr;
    const model::NodeModel* charNode = nullptr;
    const model::NodeModel* bgNode = nullptr;
    const model::NodeModel* spriteNode = nullptr;
    for (const auto* n : nodes) {
        if (n->typeId == "scene2d.world") worldNode = n;
        else if (n->typeId == "scene2d.character") charNode = n;
        else if (n->typeId == "scene2d.background") bgNode = n;
        else if (n->typeId == "scene2d.sprite") spriteNode = n;
    }

    if (worldNode == nullptr)
        return false;

    state2d_.active = true;
    state2d_.worldNodeId = worldNode->id;
    state2d_.parallaxLayers = bgNode ? static_cast<uint32_t>(std::clamp(static_cast<int>(readNodeParam(*bgNode, "layers", 6.0f)), 1, 6)) : 6u;
    state2d_.scrollSpeed = bgNode ? readNodeParam(*bgNode, "scroll", 1.0f) : 1.0f;

    state2d_.hasCustomSprite = false;
    if (spriteNode && spriteNode->processor) {
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(spriteNode->processor.get())) {
            if (const auto* sd = sn->asSprite2D()) {
                state2d_.playerSprite = *sd;
                state2d_.hasCustomSprite = true;
            }
        }
    }

    uint32_t cfgLevel = static_cast<uint32_t>(std::clamp(static_cast<int>(readNodeParam(*worldNode, "level", 1.0f)), 1, 8));
    uint32_t cfgW = 32u;
    uint32_t cfgH = 14u;
    std::string customTilemap;
    if (worldNode->processor) {
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(worldNode->processor.get())) {
            if (const auto* w2 = sn->asWorld2D()) {
                cfgLevel = std::clamp(w2->activeLevel, 1u, 8u);
                cfgW = std::clamp(w2->widthTiles, 20u, 64u);
                cfgH = std::clamp(w2->heightTiles, 10u, 32u);
                customTilemap = w2->tilemapSerialized;
            }
        }
    }

    uint64_t h = fnvMix(worldNode->id, cfgLevel);
    h = fnvMix(h, cfgW);
    h = fnvMix(h, cfgH);
    for (char ch : customTilemap) h = fnvMix(h, static_cast<uint64_t>(static_cast<unsigned char>(ch)));
    if (h != state2d_.configHash) {
        state2d_.configHash = h;
        state2d_.player.score = 0;
        build2DLevel(cfgLevel, cfgW, cfgH);
        if (!customTilemap.empty())
            (void)World2DSim::applySerializedTilemap(state2d_.sim, customTilemap);
    }

    if (anyKeyDown(inputBank, {'R', 'r'}) && (state2d_.gameOver || state2d_.levelWon)) {
        state2d_.player.score = 0;
        build2DLevel(cfgLevel, cfgW, cfgH);
    }

    if (state2d_.gameOver) return true;

    const float dt = std::clamp(dtSec, 0.001f, 0.05f);
    state2d_.invulnTimer = std::max(0.0f, state2d_.invulnTimer - dt);

    float moveX = inputBank.gamepads[0].leftX;
    if (anyKeyDown(inputBank, {'A', 'a', 0x81, 37})) moveX -= 1.0f;
    if (anyKeyDown(inputBank, {'D', 'd', 0x82, 39})) moveX += 1.0f;
    moveX = std::clamp(moveX, -1.0f, 1.0f);

    const bool jumpDown = anyKeyDown(inputBank, {' ', 'W', 'w', 0x83, 38}) || ((inputBank.gamepads[0].buttonMask & (1u << 0)) != 0u);
    const bool dashDown = anyKeyDown(inputBank, {0x85, 16, 'K', 'k', 'X', 'x'}) || ((inputBank.gamepads[0].buttonMask & (1u << 1)) != 0u);
    const bool jumpEdge = jumpDown && !state2d_.prevJumpHeld;
    const bool dashEdge = dashDown && !state2d_.prevDashHeld;
    state2d_.prevJumpHeld = jumpDown;
    state2d_.prevDashHeld = dashDown;

    const float speedMul = charNode ? std::clamp(readNodeParam(*charNode, "speed", 6.5f) / 6.5f, 0.25f, 3.0f) : 1.0f;
    const float gravity = readNodeParam(*worldNode, "gravity", 18.0f);
    state2d_.topDownMode = (gravity <= 0.1f);
    if (state2d_.topDownMode) {
        float moveY = inputBank.gamepads[0].leftY;
        if (anyKeyDown(inputBank, {'W', 'w', 0x83, 38})) moveY -= 1.0f;
        if (anyKeyDown(inputBank, {'S', 's', 0x84, 40})) moveY += 1.0f;
        moveY = std::clamp(moveY, -1.0f, 1.0f);

        const float mag = std::hypot(moveX, moveY);
        const float nx = (mag > 1.0f) ? (moveX / mag) : moveX;
        const float ny = (mag > 1.0f) ? (moveY / mag) : moveY;
        const float topSpeed = 6.5f * speedMul;
        const float nextX = state2d_.player.pos.x + nx * topSpeed * dt;
        const float nextY = state2d_.player.pos.y + ny * topSpeed * dt;

        auto isBlocked = [&](float wx, float wy) {
            const int tx = static_cast<int>(std::floor(wx));
            const int ty = static_cast<int>(std::floor(wy));
            if (tx < 0 || ty < 0 || tx >= static_cast<int>(state2d_.widthTiles) || ty >= static_cast<int>(state2d_.heightTiles))
                return true;
            return state2d_.sim.getTile(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty)) == 1u;
        };
        if (!isBlocked(nextX, state2d_.player.pos.y))
            state2d_.player.pos.x = std::clamp(nextX, 0.5f, static_cast<float>(state2d_.widthTiles) - 1.5f);
        if (!isBlocked(state2d_.player.pos.x, nextY))
            state2d_.player.pos.y = std::clamp(nextY, 0.5f, static_cast<float>(state2d_.heightTiles) - 1.5f);
        state2d_.player.vel = {nx * topSpeed, ny * topSpeed};
        if (std::abs(nx) > 0.05f) state2d_.facingRight = (nx > 0.0f);
        state2d_.spriteAnimTime += std::hypot(nx, ny) * 2.0f * dt;
    } else {
        state2d_.sim.stepCharacter(state2d_.player, std::clamp(moveX * speedMul, -1.0f, 1.0f), jumpEdge, dashEdge, dt);
        if (std::abs(moveX) > 0.05f) state2d_.facingRight = (moveX > 0.0f);
        state2d_.spriteAnimTime += std::abs(state2d_.player.vel.x) * 0.25f * dt;
    }

    uint32_t evBits = 0u;
    for (auto& coin : state2d_.coins) {
        if (coin.collected) continue;
        if ((coin.pos - state2d_.player.pos).length() < 0.85f) {
            coin.collected = true;
            state2d_.player.score += 100;
            evBits |= 1u;
        }
    }

    for (auto& en : state2d_.enemies) {
        if (!en.state.alive) continue;
        state2d_.sim.stepEnemyPatrol(en.state, state2d_.player, en.patrolMinX, en.patrolMaxX, dt);
        if ((en.state.pos - state2d_.player.pos).length() < 0.78f) {
            if (state2d_.player.vel.y > 1.2f && state2d_.player.pos.y < en.state.pos.y) {
                en.state.alive = false;
                state2d_.player.vel.y = -7.5f;
                state2d_.player.score += 250;
                state2d_.cameraShake = 0.22f;
                evBits |= 1u;
            } else if (state2d_.invulnTimer <= 0.0f) {
                state2d_.player.hp = std::max(0, state2d_.player.hp - 1);
                state2d_.invulnTimer = 1.0f;
                state2d_.cameraShake = 0.35f;
                evBits |= 2u;
                if (state2d_.player.hp <= 0) state2d_.gameOver = true;
            }
        }
    }

    for (const auto& hz : state2d_.hazards) {
        if ((hz - state2d_.player.pos).length() < 0.65f && state2d_.invulnTimer <= 0.0f) {
            state2d_.player.hp = std::max(0, state2d_.player.hp - 1);
            state2d_.invulnTimer = 1.0f;
            state2d_.cameraShake = 0.35f;
            state2d_.player.vel.y = -6.0f;
            evBits |= 2u;
            if (state2d_.player.hp <= 0) state2d_.gameOver = true;
        }
    }

    if ((state2d_.goalPos - state2d_.player.pos).length() < 0.95f) {
        state2d_.player.score += 500;
        evBits |= 4u;
        if (state2d_.activeLevel < 8u) {
            build2DLevel(state2d_.activeLevel + 1u, state2d_.widthTiles, state2d_.heightTiles);
            if (!customTilemap.empty())
                (void)World2DSim::applySerializedTilemap(state2d_.sim, customTilemap);
        } else
            state2d_.levelWon = true;
    }

    state2d_.cameraPos = state2d_.sim.updateFollowCamera(state2d_.cameraPos, state2d_.player.pos, state2d_.cameraShake, dt);
    for (const auto* gn : nodes) {
        if (auto* snMut = dynamic_cast<nodes::SceneGraphNodeBase*>(gn->processor.get()))
            snMut->publishGameState(static_cast<float>(state2d_.player.score), evBits);
    }
    if (auto bank = proc.spatialAudioEngine().inputBank()) {
        bank->setCvParam(12, static_cast<float>(state2d_.player.score));
        bank->setCvParam(13, static_cast<float>(state2d_.player.hp));
    }
    return true;
}

void GameRuntimeSession::ensure3DMeshes()
{
    if (state3d_.meshesReady) return;
    state3d_.playerMesh = MeshGenerator::createParametric(Shape3DKind::Cylinder, 0.42f, 12);
    state3d_.enemyMesh = MeshGenerator::createParametric(Shape3DKind::Box, 0.42f, 8);
    state3d_.coinMesh = MeshGenerator::createParametric(Shape3DKind::Torus, 0.28f, 10);
    state3d_.goalMesh = MeshGenerator::createParametric(Shape3DKind::Cone, 0.55f, 12);
    state3d_.meshesReady = true;
}

bool GameRuntimeSession::step3D(
    const model::PatchDocument& doc,
    uint64_t rootNodeId,
    PlugitAudioProcessor& proc,
    const SceneInputStateBank& inputBank,
    Scene3DRenderPacket& outPacket,
    float dtSec,
    float elapsedSec)
{
    const auto nodes = collectGameSubgraphNodes(doc, rootNodeId);
    const model::NodeModel* worldNode = nullptr;
    const model::NodeModel* charNode = nullptr;
    const model::NodeModel* enemyNode = nullptr;
    for (const auto* n : nodes) {
        if (n->typeId == "scene3d.world") worldNode = n;
        else if (n->typeId == "scene3d.character") charNode = n;
        else if (n->typeId == "scene3d.enemy") enemyNode = n;
    }

    if (worldNode == nullptr)
        return false;

    ensure3DMeshes();
    state3d_.active = true;
    state3d_.worldNodeId = worldNode->id;
    state3d_.tileSize = std::clamp(readNodeParam(*worldNode, "tileSize", 2.0f), 0.5f, 8.0f);
    state3d_.ambient = readNodeParam(*worldNode, "ambient", 0.6f);
    state3d_.enemySpeed = enemyNode ? std::clamp(readNodeParam(*enemyNode, "speed", 2.2f), 0.2f, 15.0f) : 2.2f;
    if (charNode) {
        const int cm = std::clamp(static_cast<int>(readNodeParam(*charNode, "camMode", 1.0f)), 0, 2);
        state3d_.cameraMode = static_cast<Char3DCameraMode>(cm);
    }

    World3DBlockMapDesc desc;
    if (worldNode->processor) {
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(worldNode->processor.get())) {
            if (const auto* bd = sn->asWorld3DBlockMap())
                desc = *bd;
        }
    }

    uint64_t bh = fnvMix(worldNode->id, static_cast<uint64_t>(std::lround(state3d_.tileSize * 100.0f)));
    for (char c : desc.asciiLayout) bh = fnvMix(bh, static_cast<uint64_t>(static_cast<unsigned char>(c)));

    if (bh != state3d_.builtHash) {
        state3d_.builtHash = bh;
        state3d_.builtWorld = World3DGameSim::buildFromAscii(desc, state3d_.tileSize);
        state3d_.player = {};
        state3d_.player.pos = state3d_.builtWorld.playerSpawn;
        state3d_.player.hp = 5;
        state3d_.coins.clear();
        for (const auto& cp : state3d_.builtWorld.coinPositions)
            state3d_.coins.push_back({cp, false});
        state3d_.enemies.clear();
        for (const auto& ep : state3d_.builtWorld.enemyPositions) {
            Actor3DState e;
            e.pos = ep;
            state3d_.enemies.push_back(e);
        }
        state3d_.hazards = state3d_.builtWorld.hazardPositions;
        state3d_.levelWon = false;
        state3d_.gameOver = false;
        state3d_.invulnTimer = 0.0f;
    }

    const float dt = std::clamp(dtSec, 0.001f, 0.05f);
    state3d_.invulnTimer = std::max(0.0f, state3d_.invulnTimer - dt);

    uint32_t evBits3D = 0u;
    if (!state3d_.gameOver) {
        float mx = inputBank.gamepads[0].leftX;
        float mz = inputBank.gamepads[0].leftY;
        if (anyKeyDown(inputBank, {'A', 'a', 0x81, 37})) mx -= 1.0f;
        if (anyKeyDown(inputBank, {'D', 'd', 0x82, 39})) mx += 1.0f;
        if (anyKeyDown(inputBank, {'W', 'w', 0x83, 38})) mz -= 1.0f;
        if (anyKeyDown(inputBank, {'S', 's', 0x84, 40})) mz += 1.0f;

        const bool jumpDown = anyKeyDown(inputBank, {' '}) || ((inputBank.gamepads[0].buttonMask & (1u << 0)) != 0u);
        const bool jumpEdge = jumpDown && !state3d_.prevJumpHeld;
        state3d_.prevJumpHeld = jumpDown;
        const bool sprint = anyKeyDown(inputBank, {0x85, 16, 'K', 'k'}) || ((inputBank.gamepads[0].buttonMask & (1u << 4)) != 0u);

        float turn = inputBank.gamepads[0].rightX;
        if (anyKeyDown(inputBank, {'Q', 'q'})) turn -= 1.0f;
        if (anyKeyDown(inputBank, {'E', 'e'})) turn += 1.0f;
        state3d_.player.yawDeg += std::clamp(turn, -1.0f, 1.0f) * 135.0f * dt;

        const float yawRad = state3d_.player.yawDeg * 0.0174532925f;
        const float cosY = std::cos(yawRad);
        const float sinY = std::sin(yawRad);
        const float worldMx = mx * cosY - mz * sinY;
        const float worldMz = mx * sinY + mz * cosY;

        float floorY = 0.85f;
        for (const auto& col : state3d_.builtWorld.staticColliders) {
            if (col.isSensor || col.halfExtents.y >= state3d_.tileSize * 0.45f) continue;
            const float dx = std::abs(state3d_.player.pos.x - col.transform.position.x);
            const float dz = std::abs(state3d_.player.pos.z - col.transform.position.z);
            if (dx <= col.halfExtents.x + 0.28f && dz <= col.halfExtents.z + 0.28f) {
                const float colTop = col.transform.position.y + col.halfExtents.y;
                if (colTop <= state3d_.player.pos.y + 0.9f)
                    floorY = std::max(floorY, colTop + 0.45f);
            }
        }

        const Vec3 prevPos = state3d_.player.pos;
        World3DGameSim::stepCharacter3D(state3d_.player, state3d_.cameraMode, worldMx, worldMz, jumpEdge, sprint, floorY, dt);

        // Simple AABB resolve against solid wall blocks ('#' tall colliders)
        for (const auto& col : state3d_.builtWorld.staticColliders) {
            if (col.isSensor || col.halfExtents.y < state3d_.tileSize * 0.45f) continue;
            const float dx = state3d_.player.pos.x - col.transform.position.x;
            const float dz = state3d_.player.pos.z - col.transform.position.z;
            const float limX = col.halfExtents.x + 0.35f;
            const float limZ = col.halfExtents.z + 0.35f;
            if (std::abs(dx) < limX && std::abs(dz) < limZ && state3d_.player.pos.y < col.transform.position.y + col.halfExtents.y) {
                state3d_.player.pos.x = prevPos.x;
                state3d_.player.pos.z = prevPos.z;
                break;
            }
        }

        for (auto& c : state3d_.coins) {
            if (!c.collected && (c.pos - state3d_.player.pos).length() < 1.05f) {
                c.collected = true;
                state3d_.player.score += 100;
                evBits3D |= 1u;
            }
        }
        for (auto& en : state3d_.enemies) {
            World3DGameSim::stepEnemy3D(en, state3d_.player.pos, state3d_.enemySpeed, dt);
            if ((en.pos - state3d_.player.pos).length() < 0.9f && state3d_.invulnTimer <= 0.0f) {
                state3d_.player.hp = std::max(0, state3d_.player.hp - 1);
                state3d_.invulnTimer = 1.0f;
                evBits3D |= 2u;
                if (state3d_.player.hp <= 0) state3d_.gameOver = true;
            }
        }
        for (const auto& hz : state3d_.hazards) {
            if ((hz - state3d_.player.pos).length() < 0.9f && state3d_.invulnTimer <= 0.0f) {
                state3d_.player.hp = std::max(0, state3d_.player.hp - 1);
                state3d_.invulnTimer = 1.0f;
                evBits3D |= 2u;
                if (state3d_.player.hp <= 0) state3d_.gameOver = true;
            }
        }
        if ((state3d_.builtWorld.goalPosition - state3d_.player.pos).length() < 1.15f) {
            state3d_.player.reachedGoal = true;
            state3d_.levelWon = true;
            state3d_.player.score += 500;
            evBits3D |= 4u;
        }
    }

    for (const auto* gn : nodes) {
        if (auto* snMut = dynamic_cast<nodes::SceneGraphNodeBase*>(gn->processor.get()))
            snMut->publishGameState(static_cast<float>(state3d_.player.score), evBits3D);
    }

    if (auto bank = proc.spatialAudioEngine().inputBank()) {
        bank->setCvParam(12, static_cast<float>(state3d_.player.score));
        bank->setCvParam(13, static_cast<float>(state3d_.player.hp));
    }

    // Append level geometry & actors into packet
    PbrMaterialDesc worldMat;
    worldMat.albedo = {0.26f, 0.32f, 0.42f, 1.0f};
    worldMat.roughness = 0.7f;
    outPacket.objects.push_back({&state3d_.builtWorld.geometry, Mat4::identity(), worldMat, std::nullopt, false, false});

    PbrMaterialDesc playerMat = calibratedPbrPreset(PbrMaterialPreset::Plastic);
    playerMat.albedo = {0.15f, 0.85f, 0.45f, 1.0f};
    outPacket.objects.push_back({&state3d_.playerMesh, Mat4::fromTrs(state3d_.player.pos, {0, 0, 0}, {1, 1, 1}), playerMat, std::nullopt, false, false});

    PbrMaterialDesc coinMat = calibratedPbrPreset(PbrMaterialPreset::Gold);
    for (const auto& c : state3d_.coins) {
        if (c.collected) continue;
        const Mat4 m = Mat4::fromTrs(
            c.pos + Vec3{0.0f, 0.15f * std::sin(elapsedSec * 3.0f), 0.0f},
            {0.0f, elapsedSec * 126.0f, 0.0f},
            {1.0f, 1.0f, 1.0f});
        outPacket.objects.push_back({&state3d_.coinMesh, m, coinMat, std::nullopt, false, false});
    }

    PbrMaterialDesc enemyMat;
    enemyMat.albedo = {0.9f, 0.22f, 0.25f, 1.0f};
    enemyMat.roughness = 0.4f;
    for (const auto& en : state3d_.enemies)
        outPacket.objects.push_back({&state3d_.enemyMesh, Mat4::fromTrs(en.pos, {0, 0, 0}, {1, 1, 1}), enemyMat, std::nullopt, false, false});

    PbrMaterialDesc goalMat = calibratedPbrPreset(PbrMaterialPreset::Gold);
    goalMat.emission = {0.25f, 0.7f, 1.0f, 1.0f};
    goalMat.emissionIntensity = 1.6f;
    outPacket.objects.push_back({&state3d_.goalMesh, Mat4::fromTrs(state3d_.builtWorld.goalPosition, {0, 0, 0}, {1, 1, 1}), goalMat, std::nullopt, false, false});

    if (state3d_.cameraMode == Char3DCameraMode::FirstPerson) {
        const float yawRad = state3d_.player.yawDeg * 0.0174532925f;
        outPacket.cameraEye = state3d_.player.pos + Vec3{0.0f, 0.55f, 0.0f};
        outPacket.cameraTarget = outPacket.cameraEye + Vec3{std::sin(yawRad), -0.08f, -std::cos(yawRad)} * 3.0f;
    } else if (state3d_.cameraMode == Char3DCameraMode::ThirdPerson) {
        outPacket.cameraTarget = state3d_.player.pos + Vec3{0.0f, 0.35f, 0.0f};
        outPacket.cameraEye = state3d_.player.pos + Vec3{0.0f, 4.2f, 6.2f};
    } else {
        outPacket.cameraTarget = state3d_.player.pos;
        outPacket.cameraEye = state3d_.player.pos + Vec3{0.0f, 7.0f, 8.5f};
    }
    return true;
}

void GameRuntimeSession::paint2DWorldOverlay(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::PatchDocument&,
    uint64_t,
    float elapsedSec) const
{
    if (!state2d_.active) return;
    const float w = std::max(1.0f, bounds.getWidth());
    const float h = std::max(1.0f, bounds.getHeight());
    const float tilePx = std::min(w / 16.0f, h / static_cast<float>(std::max(1u, state2d_.heightTiles)));
    const float camOffX = (state2d_.cameraPos.x - 8.0f) * tilePx;

    // 6-layer parallax backdrop
    const auto skyGrad = juce::ColourGradient(
        juce::Colour(0xff0b132b), bounds.getX(), bounds.getY(),
        juce::Colour(0xff1c2541), bounds.getX(), bounds.getBottom(), false);
    g.setGradientFill(skyGrad);
    g.fillRect(bounds);

    for (uint32_t layer = 0; layer < state2d_.parallaxLayers; ++layer) {
        const float pxOff = state2d_.sim.parallaxLayerOffset(layer, state2d_.cameraPos.x * state2d_.scrollSpeed);
        const float ridgeBase = bounds.getBottom() - (0.18f + 0.09f * static_cast<float>(layer)) * h;
        g.setColour(juce::Colour::fromFloatRGBA(0.14f + 0.03f * layer, 0.22f + 0.04f * layer, 0.38f, 0.35f));
        for (int b = -1; b < 7; ++b) {
            const float rx = bounds.getX() + std::fmod(pxOff * 18.0f + static_cast<float>(b) * (w * 0.24f), w * 1.4f);
            g.fillRoundedRectangle(rx, ridgeBase, w * 0.22f, bounds.getBottom() - ridgeBase, 6.0f);
        }
    }

    auto toPx = [&](Vec2 worldPos) -> juce::Point<float> {
        return {bounds.getX() + worldPos.x * tilePx - camOffX, bounds.getY() + worldPos.y * tilePx};
    };

    // Draw solid tiles, platforms, slopes, or sliced tileset atlas cells
    const int atlasCols = (tilesetAtlas_.isValid() && tilesetTilePx_ > 0)
        ? std::max(1, tilesetAtlas_.getWidth() / tilesetTilePx_) : 0;
    for (uint32_t ty = 0; ty < state2d_.heightTiles; ++ty) {
        for (uint32_t tx = 0; tx < state2d_.widthTiles; ++tx) {
            const uint8_t tv = state2d_.sim.getTile(tx, ty);
            if (tv == 0u) continue;
            const auto pt = toPx({static_cast<float>(tx), static_cast<float>(ty)});
            if (pt.x + tilePx < bounds.getX() || pt.x > bounds.getRight()) continue;
            if (atlasCols > 0) {
                const int cell = static_cast<int>(tv) - 1;
                const int sx = (cell % atlasCols) * tilesetTilePx_;
                const int sy = (cell / atlasCols) * tilesetTilePx_;
                if (sy + tilesetTilePx_ <= tilesetAtlas_.getHeight()) {
                    g.drawImage(tilesetAtlas_,
                                static_cast<int>(std::floor(pt.x)), static_cast<int>(std::floor(pt.y)),
                                static_cast<int>(std::ceil(tilePx)), static_cast<int>(std::ceil(tilePx)),
                                sx, sy, tilesetTilePx_, tilesetTilePx_);
                    continue;
                }
            }
            if (tv == 2u) {
                g.setColour(juce::Colour(0xff64748b));
                g.fillRoundedRectangle(pt.x, pt.y, tilePx - 1.0f, std::max(3.0f, tilePx * 0.28f), 2.0f);
            } else if (tv == 3u) {
                juce::Path sl;
                sl.addTriangle(pt.x, pt.y + tilePx, pt.x + tilePx, pt.y, pt.x + tilePx, pt.y + tilePx);
                g.setColour(juce::Colour(0xff475569));
                g.fillPath(sl);
            } else if (tv == 4u) {
                juce::Path sl;
                sl.addTriangle(pt.x, pt.y, pt.x, pt.y + tilePx, pt.x + tilePx, pt.y + tilePx);
                g.setColour(juce::Colour(0xff475569));
                g.fillPath(sl);
            } else {
                g.setColour(tv == 1u ? juce::Colour(0xff334155) : juce::Colour(0xff475569));
                g.fillRoundedRectangle(pt.x, pt.y, tilePx - 1.0f, tilePx - 1.0f, 3.0f);
            }
        }
    }

    // Hazards
    for (const auto& hz : state2d_.hazards) {
        const auto hp = toPx(hz);
        g.setColour(juce::Colour(0xffef4444));
        g.fillEllipse(hp.x - tilePx * 0.3f, hp.y - tilePx * 0.2f, tilePx * 0.6f, tilePx * 0.35f);
    }

    // Goal Portal
    {
        const auto gp = toPx(state2d_.goalPos);
        const float pulse = 1.0f + 0.12f * std::sin(elapsedSec * 4.0f);
        g.setColour(juce::Colour(0xff38bdf8));
        g.drawEllipse(gp.x - tilePx * 0.45f * pulse, gp.y - tilePx * 0.7f * pulse, tilePx * 0.9f * pulse, tilePx * 1.4f * pulse, 2.4f);
    }

    // Coins
    g.setColour(juce::Colour(0xfffacc15));
    for (const auto& c : state2d_.coins) {
        if (c.collected) continue;
        const auto cp = toPx(c.pos);
        g.fillEllipse(cp.x - tilePx * 0.24f, cp.y - tilePx * 0.24f, tilePx * 0.48f, tilePx * 0.48f);
    }

    // Enemies
    g.setColour(juce::Colour(0xfff43f5e));
    for (const auto& en : state2d_.enemies) {
        if (!en.state.alive) continue;
        const auto ep = toPx(en.state.pos);
        g.fillRoundedRectangle(ep.x - tilePx * 0.35f, ep.y - tilePx * 0.35f, tilePx * 0.7f, tilePx * 0.7f, 4.0f);
    }

    // Player (or custom PixelSpriteEngine buffer with 4-frame walk bob & facing flip)
    const int walkFrame = static_cast<int>(std::floor(state2d_.spriteAnimTime * 4.0f)) & 3;
    const float bobY = (walkFrame == 1 || walkFrame == 3) ? -2.0f : 0.0f;
    const auto pp = toPx(state2d_.player.pos);
    const juce::Rectangle<float> pRect(pp.x - tilePx * 0.4f, pp.y - tilePx * 0.4f + bobY, tilePx * 0.8f, tilePx * 0.8f);
    if (state2d_.hasCustomSprite && state2d_.playerSprite.gridSize > 0u && !state2d_.playerSprite.pixelsArgb.empty()) {
        const uint32_t gs = state2d_.playerSprite.gridSize;
        const float pxCell = pRect.getWidth() / static_cast<float>(gs);
        for (uint32_t sy = 0; sy < gs; ++sy) {
            for (uint32_t sx = 0; sx < gs; ++sx) {
                const uint32_t srcX = state2d_.facingRight ? sx : (gs - 1u - sx);
                const size_t idx = static_cast<size_t>(sy) * gs + srcX;
                if (idx >= state2d_.playerSprite.pixelsArgb.size()) continue;
                const uint32_t argb = state2d_.playerSprite.pixelsArgb[idx];
                if ((argb >> 24u) == 0u) continue;
                g.setColour(juce::Colour(argb));
                g.fillRect(pRect.getX() + sx * pxCell, pRect.getY() + sy * pxCell, pxCell + 0.5f, pxCell + 0.5f);
            }
        }
    } else {
        g.setColour(state2d_.invulnTimer > 0.0f ? juce::Colour(0xfffca5a5) : juce::Colour(0xff22c55e));
        g.fillRoundedRectangle(pRect, 4.0f);
    }

    // Top HUD Bar
    g.setColour(juce::Colour(0xb0090d14));
    g.fillRect(bounds.getX(), bounds.getY(), w, 20.0f);
    g.setColour(juce::Colours::white);
    g.setFont(11.5f);
    const auto hud = juce::String::formatted("HP:%d  SCORE:%d  LVL:%u/8%s",
        state2d_.player.hp, state2d_.player.score, state2d_.activeLevel,
        state2d_.gameOver ? "  [GAME OVER]" : (state2d_.levelWon ? "  [VICTORY!]" : ""));
    g.drawText(hud, bounds.getX() + 6.0f, bounds.getY(), w - 12.0f, 20.0f, juce::Justification::centredLeft);
}

bool GameRuntimeSession::loadTilesetAtlas(const juce::File& pngFile, int tilePx)
{
    if (!pngFile.existsAsFile()) return false;
    auto img = juce::ImageFileFormat::loadFrom(pngFile);
    if (!img.isValid()) return false;
    setTilesetAtlas(img, tilePx);
    return true;
}

void GameRuntimeSession::setTilesetAtlas(const juce::Image& atlas, int tilePx)
{
    tilesetAtlas_ = atlas;
    tilesetTilePx_ = std::max(4, tilePx);
}

bool GameRuntimeSession::handleGameMenuKey(
    int keyCode,
    std::vector<LiveScene2DRenderer::GameMenuItem>& items,
    int& selectedIdx,
    bool& outActivated)
{
    outActivated = false;
    if (items.empty()) return false;
    const int n = static_cast<int>(items.size());
    selectedIdx = std::clamp(selectedIdx, 0, n - 1);

    const bool isUp = (keyCode == juce::KeyPress::upKey || keyCode == 0x83 || keyCode == 38 || keyCode == 'W' || keyCode == 'w');
    const bool isDown = (keyCode == juce::KeyPress::downKey || keyCode == 0x84 || keyCode == 40 || keyCode == 'S' || keyCode == 's');
    const bool isLeft = (keyCode == juce::KeyPress::leftKey || keyCode == 0x81 || keyCode == 37 || keyCode == 'A' || keyCode == 'a');
    const bool isRight = (keyCode == juce::KeyPress::rightKey || keyCode == 0x82 || keyCode == 39 || keyCode == 'D' || keyCode == 'd');
    const bool isActivate = (keyCode == juce::KeyPress::returnKey || keyCode == ' ' || keyCode == '\n' || keyCode == '\r');

    if (isUp) {
        selectedIdx = (selectedIdx - 1 + n) % n;
        return true;
    }
    if (isDown) {
        selectedIdx = (selectedIdx + 1) % n;
        return true;
    }
    auto& item = items[static_cast<size_t>(selectedIdx)];
    if (isLeft || isRight) {
        const float dir = isRight ? 1.0f : -1.0f;
        if (item.kind == LiveScene2DRenderer::GameMenuItem::Kind::Range) {
            const float step = std::max(0.1f, (item.maxVal - item.minVal) * 0.1f);
            item.currentVal = std::clamp(item.currentVal + dir * step, item.minVal, item.maxVal);
            return true;
        }
        if (item.kind == LiveScene2DRenderer::GameMenuItem::Kind::Choice && !item.choices.empty()) {
            const int cn = static_cast<int>(item.choices.size());
            const int cur = std::clamp(static_cast<int>(std::lround(item.currentVal)), 0, cn - 1);
            item.currentVal = static_cast<float>((cur + (isRight ? 1 : cn - 1)) % cn);
            return true;
        }
    }
    if (isActivate) {
        if (item.kind == LiveScene2DRenderer::GameMenuItem::Kind::Choice && !item.choices.empty()) {
            const int cn = static_cast<int>(item.choices.size());
            const int cur = std::clamp(static_cast<int>(std::lround(item.currentVal)), 0, cn - 1);
            item.currentVal = static_cast<float>((cur + 1) % cn);
        }
        outActivated = true;
        return true;
    }
    return false;
}

} // namespace plugit::runtime
