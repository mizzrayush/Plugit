#include "plugit/core/scene/GameWorldEngine.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include <sstream>

namespace plugit::core::scene {

// -----------------------------------------------------------------------------
// PixelSpriteEngine
// -----------------------------------------------------------------------------
void PixelSpriteEngine::resize(uint32_t gridSize)
{
    desc_.gridSize = (gridSize >= 24u) ? 32u : 16u;
    desc_.pixelsArgb.assign(static_cast<size_t>(desc_.gridSize) * desc_.gridSize, 0x00000000u);
}

void PixelSpriteEngine::loadTemplate(std::string_view templateKind)
{
    if (desc_.pixelsArgb.empty()) resize(desc_.gridSize);
    desc_.templateKind = std::string(templateKind.empty() ? "Hero" : templateKind);
    clear(0x00000000u);

    uint32_t primary = 0xff38bdf8u;
    uint32_t accent = 0xfffbbf24u;
    uint32_t dark = 0xff0f172au;
    if (templateKind == "Knight") { primary = 0xff94a3b8u; accent = 0xffef4444u; }
    else if (templateKind == "Wizard") { primary = 0xff6366f1u; accent = 0xfffde047u; }
    else if (templateKind == "Slime") { primary = 0xff22c55eu; accent = 0xffbbf7d0u; }
    else if (templateKind == "Robot") { primary = 0xff64748bu; accent = 0xff22d3eeu; }
    else if (templateKind == "Cat") { primary = 0xfff97316u; accent = 0xfffef08au; }

    const int n = static_cast<int>(desc_.gridSize);
    const int cx = n / 2;
    const int rad = std::max(3, n / 3);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const int dx = x - cx;
            const int dy = y - cx;
            const int d2 = dx * dx + dy * dy;
            if (d2 <= rad * rad) {
                if (templateKind == "Cat" && y < cx - 2 && std::abs(dx) >= 2 && std::abs(dx) <= 4) {
                    setPixel(x, y, accent);
                } else {
                    setPixel(x, y, primary);
                }
            } else if (d2 <= (rad + 1) * (rad + 1)) {
                setPixel(x, y, dark);
            }
        }
    }
    // Eyes + belt/crest detail
    const int eyeY = std::clamp(cx - n / 8, 1, n - 2);
    const int eyeOff = std::max(1, n / 8);
    setPixel(cx - eyeOff, eyeY, accent);
    setPixel(cx + eyeOff, eyeY, accent);
    if (cx + 1 < n) {
        for (int x = cx - rad + 2; x <= cx + rad - 2; ++x)
            setPixel(x, cx + n / 6, accent);
    }
}

void PixelSpriteEngine::setPixel(int x, int y, uint32_t argb)
{
    const int n = static_cast<int>(desc_.gridSize);
    if (desc_.pixelsArgb.size() != static_cast<size_t>(n) * static_cast<size_t>(n))
        resize(desc_.gridSize);
    if (x < 0 || x >= n || y < 0 || y >= n) return;
    desc_.pixelsArgb[static_cast<size_t>(y) * static_cast<size_t>(n) + static_cast<size_t>(x)] = argb;
}

uint32_t PixelSpriteEngine::getPixel(int x, int y) const noexcept
{
    const int n = static_cast<int>(desc_.gridSize);
    if (x < 0 || x >= n || y < 0 || y >= n) return 0u;
    const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(n) + static_cast<size_t>(x);
    return (idx < desc_.pixelsArgb.size()) ? desc_.pixelsArgb[idx] : 0u;
}

void PixelSpriteEngine::floodFill(int startX, int startY, uint32_t replacementArgb)
{
    const int n = static_cast<int>(desc_.gridSize);
    if (startX < 0 || startX >= n || startY < 0 || startY >= n) return;
    const uint32_t target = getPixel(startX, startY);
    if (target == replacementArgb) return;

    std::queue<std::pair<int, int>> q;
    q.push({startX, startY});
    while (!q.empty()) {
        const auto [px, py] = q.front();
        q.pop();
        if (px < 0 || px >= n || py < 0 || py >= n) continue;
        if (getPixel(px, py) != target) continue;
        setPixel(px, py, replacementArgb);
        q.push({px + 1, py});
        q.push({px - 1, py});
        q.push({px, py + 1});
        q.push({px, py - 1});
    }
}

void PixelSpriteEngine::mirrorHorizontal()
{
    const int n = static_cast<int>(desc_.gridSize);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n / 2; ++x) {
            const uint32_t left = getPixel(x, y);
            const uint32_t right = getPixel(n - 1 - x, y);
            if (left != 0u && right == 0u)
                setPixel(n - 1 - x, y, left);
            else if (right != 0u && left == 0u)
                setPixel(x, y, right);
        }
    }
}

void PixelSpriteEngine::clear(uint32_t argb)
{
    if (desc_.pixelsArgb.empty()) resize(desc_.gridSize);
    std::fill(desc_.pixelsArgb.begin(), desc_.pixelsArgb.end(), argb);
}

// -----------------------------------------------------------------------------
// World2DSim
// -----------------------------------------------------------------------------
void World2DSim::configure(const World2DDesc& desc)
{
    desc_ = desc;
    desc_.widthTiles = std::clamp(desc_.widthTiles, 8u, 256u);
    desc_.heightTiles = std::clamp(desc_.heightTiles, 8u, 128u);
    desc_.activeLevel = std::clamp(desc_.activeLevel, 1u, 8u);
    desc_.parallaxLayers = std::clamp(desc_.parallaxLayers, 1u, 6u);
    tiles_.assign(static_cast<size_t>(desc_.widthTiles) * desc_.heightTiles, 0u);
    // Floor row solid by default
    for (uint32_t x = 0; x < desc_.widthTiles; ++x)
        setTile(x, desc_.heightTiles - 1u, 1u);
}

void World2DSim::setTile(uint32_t tx, uint32_t ty, uint8_t tileValue)
{
    if (tiles_.empty()) configure(desc_);
    if (tx >= desc_.widthTiles || ty >= desc_.heightTiles) return;
    tiles_[static_cast<size_t>(ty) * desc_.widthTiles + tx] = tileValue;
}

uint8_t World2DSim::getTile(uint32_t tx, uint32_t ty) const noexcept
{
    if (tx >= desc_.widthTiles || ty >= desc_.heightTiles) return 0u;
    const size_t idx = static_cast<size_t>(ty) * desc_.widthTiles + tx;
    return (idx < tiles_.size()) ? tiles_[idx] : 0u;
}

bool World2DSim::isSolidTile(uint32_t tx, uint32_t ty) const noexcept
{
    return getTile(tx, ty) != 0u;
}

void World2DSim::stepCharacter(Actor2DState& actor, float moveInputX, bool jumpPressed, bool dashPressed, float dtSec) const noexcept
{
    const float dt = std::clamp(dtSec, 0.0f, 0.05f);
    if (dashPressed && actor.dashTimer <= 0.0f) {
        actor.dashTimer = 0.18f;
        const float dir = (std::abs(moveInputX) > 0.1f) ? (moveInputX > 0 ? 1.0f : -1.0f) : 1.0f;
        actor.vel.x = dir * 16.0f;
        actor.vel.y = 0.0f;
    }

    if (actor.dashTimer > 0.0f) {
        actor.dashTimer = std::max(0.0f, actor.dashTimer - dt);
    } else {
        actor.vel.x = std::clamp(moveInputX, -1.0f, 1.0f) * 7.5f;
        actor.vel.y += desc_.gravity * dt;
        if (actor.wallTouching && actor.vel.y > 2.5f)
            actor.vel.y = 2.5f; // Wall slide cap
    }

    if (actor.grounded) actor.coyoteTimer = 0.12f;
    else actor.coyoteTimer = std::max(0.0f, actor.coyoteTimer - dt);

    if (jumpPressed && (actor.grounded || actor.coyoteTimer > 0.0f || actor.wallTouching)) {
        actor.vel.y = -11.5f;
        actor.grounded = false;
        actor.coyoteTimer = 0.0f;
    }

    actor.wallTouching = false;
    const int maxTx = static_cast<int>(std::max(1u, desc_.widthTiles)) - 1;
    const int maxTy = static_cast<int>(std::max(1u, desc_.heightTiles)) - 1;
    auto isBlockTile = [&](int tx, int ty) noexcept -> bool {
        if (tx < 0 || tx > maxTx || ty < 0 || ty > maxTy) return false;
        return getTile(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty)) == 1u;
    };

    // 1. Horizontal step & wall AABB collision
    actor.pos.x += actor.vel.x * dt;
    const float maxX = static_cast<float>(std::max(1u, desc_.widthTiles)) - 0.5f;
    if (actor.pos.x <= 0.5f) { actor.pos.x = 0.5f; actor.wallTouching = true; actor.vel.x = std::max(0.0f, actor.vel.x); }
    if (actor.pos.x >= maxX) { actor.pos.x = maxX; actor.wallTouching = true; actor.vel.x = std::min(0.0f, actor.vel.x); }

    const float halfW = 0.42f;
    const float halfH = 0.44f;
    const int topRow = std::clamp(static_cast<int>(std::floor(actor.pos.y - halfH + 0.05f)), 0, maxTy);
    const int botRow = std::clamp(static_cast<int>(std::floor(actor.pos.y + halfH - 0.05f)), 0, maxTy);
    if (actor.vel.x > 0.0f) {
        const int rightCol = static_cast<int>(std::floor(actor.pos.x + halfW));
        for (int r = topRow; r <= botRow; ++r) {
            if (isBlockTile(rightCol, r)) {
                actor.pos.x = static_cast<float>(rightCol) - halfW;
                actor.vel.x = 0.0f;
                actor.wallTouching = true;
                break;
            }
        }
    } else if (actor.vel.x < 0.0f) {
        const int leftCol = static_cast<int>(std::floor(actor.pos.x - halfW));
        for (int r = topRow; r <= botRow; ++r) {
            if (isBlockTile(leftCol, r)) {
                actor.pos.x = static_cast<float>(leftCol) + 1.0f + halfW;
                actor.vel.x = 0.0f;
                actor.wallTouching = true;
                break;
            }
        }
    }

    // 2. Vertical step: ceiling, slopes ('/' = 3, '\' = 4), solid (1), and one-way platforms (2)
    const float prevBottom = actor.pos.y + 0.5f;
    actor.pos.y += actor.vel.y * dt;
    actor.grounded = false;

    const int leftCol = std::clamp(static_cast<int>(std::floor(actor.pos.x - 0.35f)), 0, maxTx);
    const int rightCol = std::clamp(static_cast<int>(std::floor(actor.pos.x + 0.35f)), 0, maxTx);
    const int centerCol = std::clamp(static_cast<int>(std::floor(actor.pos.x)), 0, maxTx);

    if (actor.vel.y < 0.0f) {
        const int headRow = static_cast<int>(std::floor(actor.pos.y - 0.5f));
        for (int c = leftCol; c <= rightCol; ++c) {
            if (isBlockTile(c, headRow)) {
                actor.pos.y = static_cast<float>(headRow) + 1.5f;
                actor.vel.y = 0.0f;
                break;
            }
        }
    } else {
        const int footRow = std::clamp(static_cast<int>(std::floor(actor.pos.y + 0.5f)), 0, maxTy);
        const int midRow = std::clamp(static_cast<int>(std::floor(actor.pos.y)), 0, maxTy);
        bool landedSlope = false;
        for (int rowCandidate : {midRow, footRow}) {
            const uint8_t st = getTile(static_cast<uint32_t>(centerCol), static_cast<uint32_t>(rowCandidate));
            if (st == 3u || st == 4u) {
                const float fracX = std::clamp(actor.pos.x - static_cast<float>(centerCol), 0.0f, 1.0f);
                const float surfaceY = (st == 3u)
                    ? (static_cast<float>(rowCandidate) + 1.0f - fracX)
                    : (static_cast<float>(rowCandidate) + fracX);
                if (actor.pos.y + 0.5f >= surfaceY - 0.14f) {
                    actor.pos.y = surfaceY - 0.5f;
                    actor.vel.y = 0.0f;
                    actor.grounded = true;
                    landedSlope = true;
                    break;
                }
            }
        }
        if (!landedSlope) {
            for (int c = leftCol; c <= rightCol; ++c) {
                const uint8_t t = getTile(static_cast<uint32_t>(c), static_cast<uint32_t>(footRow));
                if (t == 1u) {
                    actor.pos.y = static_cast<float>(footRow) - 0.5f;
                    actor.vel.y = 0.0f;
                    actor.grounded = true;
                    break;
                }
                if (t == 2u && prevBottom <= static_cast<float>(footRow) + 0.18f) {
                    actor.pos.y = static_cast<float>(footRow) - 0.5f;
                    actor.vel.y = 0.0f;
                    actor.grounded = true;
                    break;
                }
            }
        }
    }
}

void World2DSim::stepEnemyPatrol(Actor2DState& enemy, const Actor2DState& player, float patrolMinX, float patrolMaxX, float dtSec) const noexcept
{
    if (!enemy.alive) return;
    const float dt = std::clamp(dtSec, 0.0f, 0.05f);
    if (std::abs(enemy.vel.x) < 0.1f) enemy.vel.x = 2.4f;
    const float distToPlayer = (player.pos - enemy.pos).length();
    if (distToPlayer < 4.5f) {
        enemy.vel.x = (player.pos.x > enemy.pos.x) ? 3.2f : -3.2f;
    }
    enemy.pos.x += enemy.vel.x * dt;
    if (enemy.pos.x <= patrolMinX) { enemy.pos.x = patrolMinX; enemy.vel.x = std::abs(enemy.vel.x); }
    if (enemy.pos.x >= patrolMaxX) { enemy.pos.x = patrolMaxX; enemy.vel.x = -std::abs(enemy.vel.x); }
}

Vec2 World2DSim::updateFollowCamera(Vec2 currentCam, Vec2 targetPos, float& shakeAmplitude, float dtSec) const noexcept
{
    const float dt = std::clamp(dtSec, 0.0f, 0.05f);
    const float alpha = 1.0f - std::exp(-8.0f * dt);
    Vec2 cam{
        currentCam.x + (targetPos.x - currentCam.x) * alpha,
        currentCam.y + (targetPos.y - currentCam.y) * alpha
    };
    if (shakeAmplitude > 1.0e-3f) {
        cam.x += std::sin(shakeAmplitude * 73.0f) * shakeAmplitude;
        cam.y += std::cos(shakeAmplitude * 97.0f) * shakeAmplitude;
        shakeAmplitude *= std::max(0.0f, 1.0f - dt * 6.0f);
    }
    return cam;
}

float World2DSim::parallaxLayerOffset(uint32_t layerIdx, float cameraX) const noexcept
{
    const float factor = static_cast<float>(std::min(layerIdx, 5u) + 1u) / 6.0f;
    return -cameraX * factor;
}

bool World2DSim::applySerializedTilemap(World2DSim& sim, std::string_view spec)
{
    if (spec.empty()) return false;
    const size_t pipePos = spec.find('|');
    const std::string_view mainPart = (pipePos == std::string_view::npos) ? spec : spec.substr(0, pipePos);
    const size_t c1 = mainPart.find(':');
    const size_t c2 = (c1 != std::string_view::npos) ? mainPart.find(':', c1 + 1) : std::string_view::npos;
    if (c1 == std::string_view::npos || c2 == std::string_view::npos) return false;

    const uint32_t cols = static_cast<uint32_t>(std::clamp(std::atoi(std::string(mainPart.substr(0, c1)).c_str()), 1, 64));
    const uint32_t rows = static_cast<uint32_t>(std::clamp(std::atoi(std::string(mainPart.substr(c1 + 1, c2 - c1 - 1)).c_str()), 1, 32));
    World2DDesc nd = sim.desc();
    nd.widthTiles = std::max(nd.widthTiles, cols);
    nd.heightTiles = std::max(nd.heightTiles, rows);
    sim.configure(nd);

    std::string_view rest = mainPart.substr(c2 + 1);
    uint32_t idx = 0;
    const uint32_t limit = cols * rows;
    while (!rest.empty() && idx < limit) {
        const size_t cm = rest.find(',');
        const std::string_view tok = (cm == std::string_view::npos) ? rest : rest.substr(0, cm);
        const uint8_t val = static_cast<uint8_t>(std::clamp(std::atoi(std::string(tok).c_str()), 0, 15));
        sim.setTile(idx % cols, idx / cols, val);
        ++idx;
        if (cm == std::string_view::npos) break;
        rest.remove_prefix(cm + 1);
    }
    return idx > 0;
}

// -----------------------------------------------------------------------------
// World3DGameSim
// -----------------------------------------------------------------------------
int World3DGameSim::glyphIndex(char c) noexcept
{
    static constexpr std::string_view kGlyphs = ".#/\\AV=~I^oGCP";
    // Wait: order of 15 glyphs: '.', '#', '/', '\', 'A', 'V', '=', '~', 'I', 'S', '^', 'o', 'G', 'C', 'P'
    switch (c) {
    case '.':  return 0;
    case '#':  return 1;
    case '/':  return 2;
    case '\\': return 3;
    case 'A':  return 4;
    case 'V':  return 5;
    case '=':  return 6;
    case '~':  return 7;
    case 'I':  return 8;
    case 'S':  return 9;
    case '^':  return 10;
    case 'o':  return 11;
    case 'G':  return 12;
    case 'C':  return 13;
    case 'P':  return 14;
    default:   return -1;
    }
    (void)kGlyphs;
}

BuiltWorld3D World3DGameSim::buildFromAscii(const World3DBlockMapDesc& mapDesc, float tileSize)
{
    BuiltWorld3D out;
    const float ts = std::max(0.5f, tileSize);
    std::vector<std::string> rows;
    {
        std::istringstream iss(mapDesc.asciiLayout);
        std::string line;
        while (std::getline(iss, line) && rows.size() < 256u) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) rows.push_back(std::move(line));
        }
    }
    if (rows.empty()) rows.push_back("#P..C..G#");

    out.parsedDepth = static_cast<uint32_t>(rows.size());
    for (const auto& r : rows)
        out.parsedWidth = std::max(out.parsedWidth, static_cast<uint32_t>(std::min<size_t>(r.size(), 256u)));

    auto appendBox = [&](Vec3 center, Vec3 halfExt) {
        const uint32_t base = static_cast<uint32_t>(out.geometry.vertices.size());
        const Vec3 pts[8] = {
            center + Vec3{-halfExt.x, -halfExt.y,  halfExt.z},
            center + Vec3{ halfExt.x, -halfExt.y,  halfExt.z},
            center + Vec3{ halfExt.x,  halfExt.y,  halfExt.z},
            center + Vec3{-halfExt.x,  halfExt.y,  halfExt.z},
            center + Vec3{-halfExt.x, -halfExt.y, -halfExt.z},
            center + Vec3{ halfExt.x, -halfExt.y, -halfExt.z},
            center + Vec3{ halfExt.x,  halfExt.y, -halfExt.z},
            center + Vec3{-halfExt.x,  halfExt.y, -halfExt.z},
        };
        const Vec3 nrms[6] = {{0,0,1},{1,0,0},{0,0,-1},{-1,0,0},{0,1,0},{0,-1,0}};
        const uint32_t q[6][4] = {{0,1,2,3},{1,5,6,2},{5,4,7,6},{4,0,3,7},{3,2,6,7},{4,5,1,0}};
        for (int f = 0; f < 6; ++f) {
            const uint32_t vb = base + static_cast<uint32_t>(f * 4);
            out.geometry.vertices.push_back({pts[q[f][0]], nrms[f], {0, 0}});
            out.geometry.vertices.push_back({pts[q[f][1]], nrms[f], {1, 0}});
            out.geometry.vertices.push_back({pts[q[f][2]], nrms[f], {1, 1}});
            out.geometry.vertices.push_back({pts[q[f][3]], nrms[f], {0, 1}});
            out.geometry.indices.push_back(vb + 0);
            out.geometry.indices.push_back(vb + 1);
            out.geometry.indices.push_back(vb + 2);
            out.geometry.indices.push_back(vb + 0);
            out.geometry.indices.push_back(vb + 2);
            out.geometry.indices.push_back(vb + 3);
        }
    };

    for (uint32_t z = 0; z < rows.size(); ++z) {
        const auto& line = rows[z];
        const size_t cols = std::min<size_t>(line.size(), 256u);
        for (uint32_t x = 0; x < cols; ++x) {
            const char ch = line[x];
            const int gi = glyphIndex(ch);
            if (gi >= 0) out.glyphCounts[static_cast<size_t>(gi)]++;

            const Vec3 pos{static_cast<float>(x) * ts, 0.0f, static_cast<float>(z) * ts};
            if (ch == '#' || ch == '/' || ch == '\\' || ch == 'A' || ch == 'V' || ch == '=') {
                const float h = (ch == '#') ? ts : ts * 0.45f;
                const float yCenter = (ch == 'A') ? (ts * 1.1f) : (h * 0.5f);
                appendBox({pos.x, yCenter, pos.z}, {ts * 0.5f, h * 0.5f, ts * 0.5f});

                PhysicsBodyDesc b;
                b.motion = PhysicsBodyMotion::Static;
                b.colliderShape = Shape3DKind::Box;
                b.transform.position = {pos.x, yCenter, pos.z};
                b.halfExtents = {ts * 0.5f, h * 0.5f, ts * 0.5f};
                out.staticColliders.push_back(b);
            } else if (ch >= '1' && ch <= '9') {
                const float h = ts * 0.5f * static_cast<float>(ch - '0');
                const float yCenter = h * 0.5f;
                appendBox({pos.x, yCenter, pos.z}, {ts * 0.5f, h * 0.5f, ts * 0.5f});

                PhysicsBodyDesc hb;
                hb.motion = PhysicsBodyMotion::Static;
                hb.colliderShape = Shape3DKind::Box;
                hb.transform.position = {pos.x, yCenter, pos.z};
                hb.halfExtents = {ts * 0.5f, h * 0.5f, ts * 0.5f};
                out.staticColliders.push_back(hb);
            } else if (ch == '~' || ch == 'I' || ch == 'S' || ch == '^') {
                appendBox({pos.x, -0.12f, pos.z}, {ts * 0.5f, 0.12f, ts * 0.5f});
                PhysicsBodyDesc pad;
                pad.motion = PhysicsBodyMotion::Static;
                pad.colliderShape = Shape3DKind::Box;
                pad.transform.position = {pos.x, -0.12f, pos.z};
                pad.halfExtents = {ts * 0.5f, 0.12f, ts * 0.5f};
                pad.friction = (ch == 'I') ? 0.03f : 0.5f;
                pad.isSensor = (ch == 'S' || ch == '^');
                out.staticColliders.push_back(pad);
                if (ch == '^')
                    out.hazardPositions.push_back({pos.x, 0.5f, pos.z});
            } else if (ch == 'P') {
                out.playerSpawn = {pos.x, 1.2f, pos.z};
            } else if (ch == 'G') {
                out.goalPosition = {pos.x, 1.0f, pos.z};
            } else if (ch == 'o') {
                out.coinPositions.push_back({pos.x, 1.0f, pos.z});
            } else if (ch == 'C') {
                out.checkpointPositions.push_back({pos.x, 1.0f, pos.z});
            } else if (ch == 'E') {
                out.enemyPositions.push_back({pos.x, 0.9f, pos.z});
            }
        }
    }

    if (out.geometry.vertices.empty())
        appendBox({0.0f, -0.25f, 0.0f}, {8.0f, 0.25f, 8.0f});
    out.geometry.computeBounds();
    out.geometry.valid = true;
    return out;
}

void World3DGameSim::stepCharacter3D(
    Actor3DState& actor,
    Char3DCameraMode mode,
    float moveX,
    float moveZ,
    bool jumpPressed,
    bool sprint,
    float floorHeightY,
    float dtSec) noexcept
{
    const float dt = std::clamp(dtSec, 0.0f, 0.05f);
    const float spd = sprint ? 11.0f : 6.5f;
    actor.vel.x = std::clamp(moveX, -1.0f, 1.0f) * spd;
    actor.vel.z = std::clamp(moveZ, -1.0f, 1.0f) * spd;

    if (mode == Char3DCameraMode::FreeFly) {
        actor.vel.y = jumpPressed ? spd * 0.7f : 0.0f;
    } else {
        actor.vel.y -= 18.0f * dt;
        if (jumpPressed && actor.jumpsRemaining > 0) {
            actor.vel.y = 8.5f;
            actor.grounded = false;
            --actor.jumpsRemaining;
        }
    }

    actor.pos = actor.pos + actor.vel * dt;
    if (mode != Char3DCameraMode::FreeFly && actor.pos.y <= floorHeightY) {
        actor.pos.y = floorHeightY;
        actor.vel.y = 0.0f;
        actor.grounded = true;
        actor.jumpsRemaining = 2;
    }
}

void World3DGameSim::stepEnemy3D(Actor3DState& enemy, Vec3 playerPos, float speed, float dtSec) noexcept
{
    const float dt = std::clamp(dtSec, 0.0f, 0.05f);
    const Vec3 delta{playerPos.x - enemy.pos.x, 0.0f, playerPos.z - enemy.pos.z};
    const float dist = delta.length();
    if (dist > 0.2f && dist < 24.0f) {
        const Vec3 stepVec = (delta * (1.0f / dist)) * (speed * dt);
        enemy.pos.x += stepVec.x;
        enemy.pos.z += stepVec.z;
    }
}

} // namespace plugit::core::scene
