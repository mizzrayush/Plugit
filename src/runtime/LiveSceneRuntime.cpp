#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

float readParam(const model::NodeModel& n, const char* id, float fallback) noexcept
{
    if (auto it = n.params.find(id); it != n.params.end())
        return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == id) return pd.defaultValue;
        }
    }
    return fallback;
}

uint64_t hashCombine64(uint64_t h, uint64_t v) noexcept
{
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h;
}

std::vector<uint64_t> collectUpstreamIds(
    const model::PatchDocument& doc,
    uint64_t dstNodeId,
    core::SignalType sigType,
    int dstPortFilter = -1)
{
    std::vector<uint64_t> res;
    for (const auto& c : doc.cables()) {
        if (c.dstNodeId != dstNodeId || c.signalType != sigType) continue;
        if (dstPortFilter >= 0 && static_cast<int>(c.dstPort) != dstPortFilter) continue;
        res.push_back(c.srcNodeId);
    }
    if (const auto* dst = doc.findNode(dstNodeId)) {
        if (dst->typeId == "scene.receive" || dst->typeId == "scene.sub_receive") {
            const float chan = readParam(*dst, "channel", 0.0f);
            for (const auto& n : doc.nodes()) {
                if (n.id == dstNodeId) continue;
                if (n.typeId == "scene.send" || n.typeId == "scene.sub_send") {
                    if (std::abs(readParam(n, "channel", 0.0f) - chan) < 0.25f) {
                        for (const auto& c : doc.cables()) {
                            if (c.dstNodeId == n.id && c.signalType == sigType)
                                res.push_back(c.srcNodeId);
                        }
                    }
                }
            }
        }
    }
    return res;
}

std::vector<uint64_t> collectScriptNodesForRoot(const model::PatchDocument& doc, uint64_t rootNodeId)
{
    std::vector<uint64_t> out;
    std::unordered_set<uint64_t> visited;
    std::vector<uint64_t> stack = {rootNodeId};
    while (!stack.empty()) {
        const uint64_t id = stack.back();
        stack.pop_back();
        if (!visited.insert(id).second) continue;
        const auto* n = doc.findNode(id);
        if (n == nullptr || n->bypassed) continue;
        if (n->typeId == "scene.script")
            out.push_back(n->id);
        for (uint64_t up : collectUpstreamIds(doc, id, core::SignalType::SceneObject))
            stack.push_back(up);
    }
    return out;
}

bool forwardPointerToScripts(
    PlugitAudioProcessor& proc,
    const std::vector<uint64_t>& scriptNodeIds,
    juce::Point<float> localPt,
    juce::Rectangle<float> bounds,
    std::string_view eventName,
    float wheelDelta = 0.0f,
    uint64_t* outHitScriptNodeId = nullptr,
    uint32_t* outHitCanvasIdx = nullptr,
    uint64_t* outHitElemId = nullptr)
{
    if (scriptNodeIds.empty() || !bounds.contains(localPt)) return false;
    std::lock_guard<std::mutex> lock(proc.modelMutex());
    const auto& doc = proc.patchDocument();
    bool handled = false;
    for (uint64_t sid : scriptNodeIds) {
        const auto* n = doc.findNode(sid);
        if (n == nullptr || n->bypassed) continue;
        auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n->processor.get());
        auto* worker = sn ? sn->asScriptWorker() : nullptr;
        if (worker == nullptr || worker->isBusy()) continue;
        auto& eng = worker->engine();
        for (uint32_t ci = 1; ci <= kMaxScriptCanvases; ++ci) {
            const auto& canvas = eng.canvas(ci);
            if (canvas.elements.empty()) continue;
            const uint64_t hitId = ScriptCanvasRenderer::hitTestElement(canvas, localPt, bounds);
            if (hitId != 0) {
                if (outHitScriptNodeId) *outHitScriptNodeId = sid;
                if (outHitCanvasIdx) *outHitCanvasIdx = ci;
                if (outHitElemId) *outHitElemId = hitId;
                const float lx = (localPt.x - bounds.getX()) * (canvas.width / std::max(1.0f, bounds.getWidth()));
                const float ly = (localPt.y - bounds.getY()) * (canvas.height / std::max(1.0f, bounds.getHeight()));
                if (eng.dispatchPointerEvent(ci, hitId, eventName, lx, ly, wheelDelta))
                    handled = true;
                if (eventName == "pointerDown")
                    eng.dispatchPointerEvent(ci, hitId, "click", lx, ly, 0.0f);
            }
        }
    }
    return handled;
}

bool forwardCapturedPointerToScript(
    PlugitAudioProcessor& proc,
    uint64_t scriptNodeId,
    uint32_t canvasIdx,
    uint64_t elemId,
    juce::Point<float> localPt,
    juce::Rectangle<float> bounds,
    std::string_view eventName)
{
    if (scriptNodeId == 0 || elemId == 0) return false;
    std::lock_guard<std::mutex> lock(proc.modelMutex());
    const auto* n = proc.patchDocument().findNode(scriptNodeId);
    if (n == nullptr || n->bypassed) return false;
    auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n->processor.get());
    auto* worker = sn ? sn->asScriptWorker() : nullptr;
    if (worker == nullptr || worker->isBusy()) return false;
    auto& eng = worker->engine();
    const auto& canvas = eng.canvas(canvasIdx);
    const float lx = (localPt.x - bounds.getX()) * (canvas.width / std::max(1.0f, bounds.getWidth()));
    const float ly = (localPt.y - bounds.getY()) * (canvas.height / std::max(1.0f, bounds.getHeight()));
    return eng.dispatchPointerEvent(canvasIdx, elemId, eventName, lx, ly, 0.0f);
}

ColorRgba modularPaletteColor(uint8_t idx) noexcept
{
    static constexpr ColorRgba kPal[8] = {
        {0.13f, 0.83f, 0.93f, 1.0f}, // 0 Cyan
        {0.96f, 0.62f, 0.04f, 1.0f}, // 1 Amber
        {0.98f, 0.44f, 0.34f, 1.0f}, // 2 Coral
        {0.13f, 0.77f, 0.37f, 1.0f}, // 3 Emerald
        {0.66f, 0.33f, 0.97f, 1.0f}, // 4 Violet
        {0.92f, 0.95f, 0.98f, 1.0f}, // 5 White
        {0.98f, 0.80f, 0.08f, 1.0f}, // 6 Gold
        {0.94f, 0.27f, 0.27f, 1.0f}, // 7 Red
    };
    return kPal[idx & 7u];
}

Ray3 computePacketCameraRay(const Scene3DRenderPacket& packet, float normX, float normY) noexcept
{
    const float w = static_cast<float>(std::max(1, packet.width));
    const float h = static_cast<float>(std::max(1, packet.height));
    const float aspect = w / h;
    const Vec3 fwd = (packet.cameraTarget - packet.cameraEye).normalized();
    Vec3 right = Vec3::cross(fwd, packet.cameraUp).normalized();
    if (right.lengthSq() < 1.0e-5f) right = {1.0f, 0.0f, 0.0f};
    const Vec3 up = Vec3::cross(right, fwd).normalized();
    const float ndcX = std::clamp(normX, 0.0f, 1.0f) * 2.0f - 1.0f;
    const float ndcY = 1.0f - std::clamp(normY, 0.0f, 1.0f) * 2.0f;

    Ray3 ray{};
    if (packet.orthographic) {
        ray.origin = packet.cameraEye
                   + right * (ndcX * packet.orthoHalfHeight * aspect)
                   + up * (ndcY * packet.orthoHalfHeight);
        ray.dir = fwd;
    } else {
        const float tanHalfFov = std::tan(std::clamp(packet.fovDeg, 5.0f, 170.0f) * kDegToRad * 0.5f);
        ray.origin = packet.cameraEye;
        ray.dir = (fwd + right * (ndcX * aspect * tanHalfFov) + up * (ndcY * tanHalfFov)).normalized();
    }
    return ray;
}

bool intersectRayWithPlane(const Ray3& ray, Vec3 planePt, Vec3 planeNormal, Vec3& outHit) noexcept
{
    const float denom = Vec3::dot(ray.dir, planeNormal);
    if (std::abs(denom) < 1.0e-5f)
        return false;
    const float t = Vec3::dot(planePt - ray.origin, planeNormal) / denom;
    if (t <= 0.01f || t > 200.0f)
        return false;
    outHit = ray.origin + ray.dir * t;
    return true;
}

float pointToRayDistance(Vec3 pt, const Ray3& ray) noexcept
{
    const Vec3 v = pt - ray.origin;
    const float proj = std::max(0.0f, Vec3::dot(v, ray.dir));
    return (v - ray.dir * proj).length();
}

} // namespace

LiveSceneRuntime::LiveSceneRuntime()
{
    for (int i = 0; i < 7; ++i)
        parametricMeshes_[static_cast<size_t>(i)] = MeshGenerator::createParametric(static_cast<Shape3DKind>(i), 0.5f, 18);
    knobMesh_ = MeshGenerator::createKnobPointerMesh(0.28f, 0.24f);
    jackMesh_ = MeshGenerator::createPatchJackMesh(0.14f, 0.12f);
    parametricReady_ = true;
}

LiveSceneRuntime::~LiveSceneRuntime() = default;

std::string LiveSceneRuntime::lastDiagnostic() const
{
    return lastDiagnostic_;
}

const juce::Image& LiveSceneRuntime::getSceneImage(uint64_t sceneNodeId) const noexcept
{
    if (auto it = renderedImages_.find(sceneNodeId); it != renderedImages_.end())
        return it->second;
    return primaryImage_;
}

void LiveSceneRuntime::publish3DSnapshot(const Scene3DRenderPacket& src)
{
    Scene3DRenderSnapshot snap;
    snap.packet = src;
    snap.packet.activeIbl = nullptr;
    snap.packet.particles = {};
    snap.objectMeshIndices.reserve(src.objects.size());

    std::unordered_map<const MeshData*, int> ptrToIdx;
    for (size_t i = 0; i < src.objects.size(); ++i) {
        const MeshData* m = src.objects[i].mesh;
        if (m == nullptr || !m->valid) {
            snap.objectMeshIndices.push_back(-1);
            snap.packet.objects[i].mesh = nullptr;
            continue;
        }
        auto [it, inserted] = ptrToIdx.emplace(m, static_cast<int>(snap.ownedMeshes.size()));
        if (inserted)
            snap.ownedMeshes.push_back(*m);
        snap.objectMeshIndices.push_back(it->second);
        snap.packet.objects[i].mesh = nullptr;
    }

    if (!src.particles.empty()) {
        snap.ownedParticles.assign(src.particles.begin(), src.particles.end());
    }

    std::lock_guard<std::mutex> lock(snapshotMutex_);
    snap.revision = ++snapshotRevision_;
    snapshot3D_ = std::move(snap);
}

bool LiveSceneRuntime::copy3DRenderSnapshot(Scene3DRenderSnapshot& out) const
{
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    if (snapshot3D_.revision == 0)
        return false;
    out = snapshot3D_;
    for (size_t i = 0; i < out.packet.objects.size() && i < out.objectMeshIndices.size(); ++i) {
        const int idx = out.objectMeshIndices[i];
        out.packet.objects[i].mesh = (idx >= 0 && static_cast<size_t>(idx) < out.ownedMeshes.size())
            ? &out.ownedMeshes[static_cast<size_t>(idx)]
            : nullptr;
    }
    out.packet.particles = out.ownedParticles;
    return true;
}

std::optional<SurfaceProgramDesc> LiveSceneRuntime::compileSurfaceForNode(
    const model::PatchDocument& doc,
    uint64_t surfaceOrMaterialNodeId)
{
    std::vector<uint64_t> ordered;
    std::unordered_set<uint64_t> visited;

    auto visit = [&](auto& self, uint64_t id, int depth) -> void {
        if (depth > 16 || !visited.insert(id).second) return;
        for (uint64_t up : collectUpstreamIds(doc, id, core::SignalType::SceneSurface))
            self(self, up, depth + 1);
        ordered.push_back(id);
    };
    visit(visit, surfaceOrMaterialNodeId, 0);

    SurfaceProgramDesc compiled{};
    std::unordered_map<uint64_t, uint8_t> regMap;

    for (uint64_t id : ordered) {
        const auto* n = doc.findNode(id);
        if (n == nullptr) continue;
        const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n->processor.get());
        if (sn == nullptr) continue;
        const auto* sp = sn->asSurfaceProgram();
        if (sp == nullptr || sp->opCount == 0) continue;

        if (compiled.opCount == 0 && sp->opCount > 0)
            compiled.coordSpace = sp->coordSpace;

        const auto ups = collectUpstreamIds(doc, id, core::SignalType::SceneSurface);
        for (uint8_t k = 0; k < sp->opCount && compiled.opCount < kMaxSurfaceOps; ++k) {
            SurfaceOp op = sp->ops[k];
            if (k == 0 && op.kind == SurfaceOpKind::Coords && regMap.empty()) {
                compiled.ops[compiled.opCount] = op;
                regMap[id] = compiled.opCount++;
                continue;
            }
            if (op.kind != SurfaceOpKind::Coords) {
                if (!ups.empty() && regMap.contains(ups[0]))
                    op.argA = regMap[ups[0]];
                else if (compiled.opCount > 0)
                    op.argA = static_cast<uint8_t>(compiled.opCount - 1);
                if (ups.size() > 1 && regMap.contains(ups[1]))
                    op.argB = regMap[ups[1]];
                if (ups.size() > 2 && regMap.contains(ups[2]))
                    op.argC = regMap[ups[2]];
                if (op.kind == SurfaceOpKind::TextureSample && compiled.textureCount < kMaxSurfaceTextures) {
                    const uint8_t texSlot = compiled.textureCount++;
                    op.argB = texSlot;
                    compiled.texturePaths[texSlot] = !sp->texturePaths[0].empty()
                        ? sp->texturePaths[0]
                        : std::string(sn->getProgramSource());
                }
                compiled.ops[compiled.opCount] = op;
                regMap[id] = compiled.opCount++;
            }
        }
    }

    if (compiled.opCount == 0) return std::nullopt;
    return compiled;
}

PbrMaterialDesc LiveSceneRuntime::resolveMaterialChain(
    const model::PatchDocument& doc,
    uint64_t shapeOrModelNodeId,
    std::optional<SurfaceProgramDesc>& outSurf) const
{
    const auto mats = collectUpstreamIds(doc, shapeOrModelNodeId, core::SignalType::SceneMaterial, 0);
    if (mats.empty())
        return calibratedPbrPreset(PbrMaterialPreset::Chrome);

    const uint64_t matId = mats.back();
    const auto* matNode = doc.findNode(matId);
    if (matNode == nullptr)
        return calibratedPbrPreset(PbrMaterialPreset::Chrome);

    PbrMaterialDesc out = calibratedPbrPreset(PbrMaterialPreset::Chrome);
    if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(matNode->processor.get())) {
        if (const auto* m = sn->asPbrMaterial())
            out = *m;
    }

    if (matNode->typeId == "scene3d.material_mix") {
        const auto mA = collectUpstreamIds(doc, matId, core::SignalType::SceneMaterial, 0);
        const auto mB = collectUpstreamIds(doc, matId, core::SignalType::SceneMaterial, 1);
        float rawMix = readParam(*matNode, "mix", 0.5f);
        if (const auto* msn = dynamic_cast<const nodes::SceneGraphNodeBase*>(matNode->processor.get()))
            rawMix += msn->liveCvModulation(0);
        const float mixAmt = std::clamp(rawMix, 0.0f, 1.0f);
        PbrMaterialDesc a = calibratedPbrPreset(PbrMaterialPreset::Chrome);
        PbrMaterialDesc b = calibratedPbrPreset(PbrMaterialPreset::Gold);
        if (!mA.empty()) {
            if (const auto* na = doc.findNode(mA[0])) {
                if (const auto* sa = dynamic_cast<const nodes::SceneGraphNodeBase*>(na->processor.get()))
                    if (sa->asPbrMaterial()) a = *sa->asPbrMaterial();
            }
        }
        if (!mB.empty()) {
            if (const auto* nb = doc.findNode(mB[0])) {
                if (const auto* sb = dynamic_cast<const nodes::SceneGraphNodeBase*>(nb->processor.get()))
                    if (sb->asPbrMaterial()) b = *sb->asPbrMaterial();
            }
        }
        out.albedo = ColorRgba::lerp(a.albedo, b.albedo, mixAmt);
        out.metallic = a.metallic + (b.metallic - a.metallic) * mixAmt;
        out.roughness = a.roughness + (b.roughness - a.roughness) * mixAmt;
        out.emission = ColorRgba::lerp(a.emission, b.emission, mixAmt);
        out.emissionIntensity = a.emissionIntensity + (b.emissionIntensity - a.emissionIntensity) * mixAmt;
    }

    outSurf = compileSurfaceForNode(doc, matId);
    return out;
}

const MeshData* LiveSceneRuntime::resolveMeshForNode(const model::PatchDocument& doc, uint64_t nodeId)
{
    const auto* n = doc.findNode(nodeId);
    if (n == nullptr) return nullptr;

    if (n->typeId == "scene3d.shape") {
        const int idx = std::clamp(static_cast<int>(std::round(readParam(*n, "shape", 0.0f))), 0, 6);
        return &parametricMeshes_[static_cast<size_t>(idx)];
    }
    if (n->typeId == "scene3d.model") {
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n->processor.get())) {
            if (const auto* lm = sn->asLoadedMesh(); lm != nullptr && lm->valid) {
                if (!lm->bones.empty() && !lm->clips.empty()) {
                    const float dur = std::max(0.01f, lm->clips[0].durationSec);
                    const float t = std::fmod(std::max(0.0f, elapsedSec_), dur);
                    derivedMeshes_[nodeId] = MeshGenerator::skinMeshToPose(*lm, 0u, t);
                    return &derivedMeshes_[nodeId];
                }
                return lm;
            }
        }
        return &parametricMeshes_[1];
    }
    if (n->typeId == "scene3d.subdivide") {
        const auto ups = collectUpstreamIds(doc, nodeId, core::SignalType::SceneObject);
        const MeshData* base = ups.empty() ? &parametricMeshes_[0] : resolveMeshForNode(doc, ups[0]);
        if (base == nullptr) return nullptr;
        const uint32_t lv = static_cast<uint32_t>(std::clamp(static_cast<int>(readParam(*n, "levels", 1.0f)), 0, 3));
        const uint64_t subHash = hashCombine64(static_cast<uint64_t>(lv), base->vertices.size() ^ (base->indices.size() << 16));
        auto& cached = derivedMeshes_[nodeId];
        if (!cached.valid || derivedMeshHashes_[nodeId] != subHash) {
            cached = MeshGenerator::subdivideCatmullClark(*base, lv);
            derivedMeshHashes_[nodeId] = subHash;
        }
        return &cached;
    }
    if (n->typeId == "scene3d.displace") {
        const auto ups = collectUpstreamIds(doc, nodeId, core::SignalType::SceneObject);
        const MeshData* base = ups.empty() ? &parametricMeshes_[1] : resolveMeshForNode(doc, ups[0]);
        if (base == nullptr) return nullptr;
        float strength = readParam(*n, "strength", 0.2f);
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n->processor.get()))
            strength += sn->liveCvModulation(0);
        const uint64_t dispHash = hashCombine64(static_cast<uint64_t>(std::lround(strength * 1000.0f)),
                                                base->vertices.size() ^ (base->indices.size() << 16));
        auto& cached = derivedMeshes_[nodeId];
        if (!cached.valid || derivedMeshHashes_[nodeId] != dispHash) {
            cached = *base;
            auto prog = compileSurfaceForNode(doc, nodeId).value_or(SurfaceProgramDesc{});
            MeshGenerator::displaceMeshBySurface(cached, prog, strength);
            derivedMeshHashes_[nodeId] = dispHash;
        }
        return &cached;
    }
    if (n->typeId == "scene3d.join") {
        const int op = std::clamp(static_cast<int>(readParam(*n, "op", 1.0f)), 0, 3);
        const float k = readParam(*n, "smoothK", 0.25f);
        auto primFromPort = [&](int portIdx, SdfPrimitive fallback) {
            const auto ups = collectUpstreamIds(doc, nodeId, core::SignalType::SceneObject, portIdx);
            if (!ups.empty()) {
                if (const auto* u = doc.findNode(ups[0])) {
                    if (u->typeId == "scene3d.shape") {
                        fallback.shape = static_cast<Shape3DKind>(std::clamp(static_cast<int>(std::round(readParam(*u, "shape", 1.0f))), 0, 6));
                        const float sc = std::clamp(readParam(*u, "scale", 1.0f), 0.1f, 6.0f);
                        fallback.center = {readParam(*u, "x", fallback.center.x), readParam(*u, "y", fallback.center.y), readParam(*u, "z", fallback.center.z)};
                        fallback.extents = {0.5f * sc, 0.5f * sc, 0.5f * sc};
                        fallback.radius = 0.5f * sc;
                    }
                }
            }
            return fallback;
        };
        const SdfPrimitive primA = primFromPort(0, SdfPrimitive{Shape3DKind::Sphere, {-0.35f, 0, 0}, {0.6f, 0.6f, 0.6f}, 0.6f});
        const SdfPrimitive primB = primFromPort(1, SdfPrimitive{Shape3DKind::Box,    { 0.35f, 0, 0}, {0.5f, 0.5f, 0.5f}, 0.5f});

        uint64_t jHash = hashCombine64(static_cast<uint64_t>(op), static_cast<uint64_t>(std::lround(k * 1000.0f)));
        auto mixPrim = [&](const SdfPrimitive& pr) {
            jHash = hashCombine64(jHash, static_cast<uint64_t>(pr.shape));
            jHash = hashCombine64(jHash, static_cast<uint64_t>(std::lround(pr.center.x * 100.0f)));
            jHash = hashCombine64(jHash, static_cast<uint64_t>(std::lround(pr.center.y * 100.0f)));
            jHash = hashCombine64(jHash, static_cast<uint64_t>(std::lround(pr.center.z * 100.0f)));
            jHash = hashCombine64(jHash, static_cast<uint64_t>(std::lround(pr.radius * 100.0f)));
        };
        mixPrim(primA);
        mixPrim(primB);

        auto& cached = derivedMeshes_[nodeId];
        if (pendingSdfNodeId_ == nodeId && !sdfJoinWorker_.isBusy()) {
            MeshData finished = sdfJoinWorker_.latestMesh();
            if (finished.valid) {
                cached = std::move(finished);
                derivedMeshHashes_[nodeId] = pendingSdfHash_;
            }
            pendingSdfNodeId_ = 0;
        }
        if (!cached.valid || derivedMeshHashes_[nodeId] != jHash) {
            if ((pendingSdfNodeId_ != nodeId || pendingSdfHash_ != jHash) && !sdfJoinWorker_.isBusy()) {
                sdfJoinWorker_.submitJob(primA, primB, static_cast<SdfJoinOp>(op), k, 14);
                pendingSdfNodeId_ = nodeId;
                pendingSdfHash_ = jHash;
            }
            if (!cached.valid)
                return &parametricMeshes_[static_cast<size_t>(primA.shape) % 7u];
        }
        return &cached;
    }
    return &parametricMeshes_[0];
}

void LiveSceneRuntime::rebuildPhysicsIfNeeded(PlugitAudioProcessor& proc)
{
    std::lock_guard<std::mutex> lock(proc.modelMutex());
    const auto& doc = proc.patchDocument();

    uint64_t h = 0x123456789ULL;
    float gravityY = -9.81f;
    bool hasPhysics = false;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene3d.physics") {
            hasPhysics = true;
            gravityY = readParam(n, "gravity", -9.81f);
            h = hashCombine64(h, n.id);
            for (const auto& [k, v] : n.params) {
                if (k == "gravity")
                    continue; // Applied dynamically without resetting rigid bodies
                h = hashCombine64(h, static_cast<uint64_t>(std::lround(v * 100.0f)));
            }
        } else if (n.typeId == "scene3d.body" || n.typeId == "scene3d.joint" || n.typeId == "scene3d.world") {
            hasPhysics = true;
            h = hashCombine64(h, n.id);
            for (const auto& [k, v] : n.params) {
                (void)k;
                h = hashCombine64(h, static_cast<uint64_t>(std::lround(v * 100.0f)));
            }
        }
    }
    for (const auto& c : doc.cables())
        h = hashCombine64(h, c.id ^ (c.srcNodeId << 12) ^ c.dstNodeId);

    if (hasPhysics)
        proc.physicsWorld().setGravity({0.0f, gravityY, 0.0f});

    if (h == physicsGraphHash_) return;
    physicsGraphHash_ = h;
    derivedMeshes_.clear();
    derivedMeshHashes_.clear();
    pendingSdfNodeId_ = 0;
    pendingSdfHash_ = 0;
    world3dCache_.clear();
    nodeToPhysicsBodyId_.clear();
    physicsLinks_.clear();

    auto& phys = proc.physicsWorld();
    phys.reset({0.0f, gravityY, 0.0f});
    phys.setEventRing(proc.spatialAudioEngine().physicsRing().get());
    if (!hasPhysics) return;

    // Auto-add static ground plane if any dynamic body exists without an explicit static floor
    bool hasStaticBody = false;
    bool hasDynamicBody = false;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene3d.body") {
            const int mot = static_cast<int>(std::round(readParam(n, "motion", 1.0f)));
            if (mot == 0) hasStaticBody = true;
            else hasDynamicBody = true;
        }
    }
    if (hasDynamicBody && !hasStaticBody) {
        PhysicsBodyDesc ground;
        ground.bodyId = 900001u;
        ground.motion = PhysicsBodyMotion::Static;
        ground.colliderShape = Shape3DKind::Box;
        ground.transform.position = {0.0f, -1.5f, 0.0f};
        ground.halfExtents = {24.0f, 0.5f, 24.0f};
        ground.restitution = 0.72f;
        phys.addBody(ground);
    }

    int dynIdx = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene3d.body") {
            PhysicsBodyDesc bd{};
            if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n.processor.get())) {
                if (const auto* pb = sn->asPhysicsBody()) bd = *pb;
            }
            bd.bodyId = n.id;
            const auto ups = collectUpstreamIds(doc, n.id, core::SignalType::SceneObject);
            uint64_t visId = ups.empty() ? n.id : ups[0];
            if (!ups.empty()) {
                if (const auto* shapeN = doc.findNode(ups[0])) {
                    const float fallbackX = (bd.motion == PhysicsBodyMotion::Dynamic)
                        ? (0.55f * ((dynIdx % 2 == 0) ? 1.0f : -1.0f)) : 0.0f;
                    const float fallbackY = (bd.motion == PhysicsBodyMotion::Static)
                        ? -1.2f : (1.8f + static_cast<float>(dynIdx) * 0.65f);
                    auto readExplicitOr = [&](const char* key, float defVal) noexcept {
                        const auto it = shapeN->params.find(key);
                        return (it != shapeN->params.end()) ? it->second : defVal;
                    };
                    bd.transform.position = {
                        readExplicitOr("x", fallbackX),
                        readExplicitOr("y", fallbackY),
                        readExplicitOr("z", 0.0f)
                    };
                    if (shapeN->typeId == "scene3d.shape") {
                        bd.colliderShape = static_cast<Shape3DKind>(std::clamp(static_cast<int>(readParam(*shapeN, "shape", 1.0f)), 0, 6));
                        const float sc = std::max(0.1f, readParam(*shapeN, "scale", 1.0f)) * 0.5f;
                        bd.radius = sc;
                        bd.halfExtents = {sc, sc, sc};
                    }
                }
            } else {
                bd.transform.position = {0.0f, 1.8f + static_cast<float>(dynIdx) * 0.6f, 0.0f};
            }
            ++dynIdx;

            const uint64_t jId = phys.addBody(bd);
            if (jId != 0) {
                if (auto* snMut = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    snMut->setSharedPhysicsRing(proc.spatialAudioEngine().physicsRing());
                    snMut->setRuntimeBodyId(jId);
                }
                nodeToPhysicsBodyId_[n.id] = jId;
                nodeToPhysicsBodyId_[visId] = jId;
                CachedBodyLink link{jId, visId, bd.motion, 0, false};
                for (const auto& c : doc.cables()) {
                    if (c.srcNodeId == n.id) {
                        if (const auto* dst = doc.findNode(c.dstNodeId)) {
                            if (dst->typeId == "scene3d.sound") {
                                link.hasSoundSlot = true;
                                link.soundSlot = static_cast<uint32_t>(std::clamp(static_cast<int>(readParam(*dst, "slot", 0.0f)), 0, 63));
                            }
                        }
                    }
                }
                physicsLinks_.push_back(link);
            }
        } else if (n.typeId == "scene3d.world") {
            const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n.processor.get());
            if (sn && sn->asWorld3DBlockMap()) {
                const auto& built = world3dCache_[n.id] = World3DGameSim::buildFromAscii(*sn->asWorld3DBlockMap(), readParam(n, "tileSize", 2.0f));
                for (const auto& colBody : built.staticColliders)
                    phys.addBody(colBody);
            }
        }
    }

    for (const auto& n : doc.nodes()) {
        if (n.typeId != "scene3d.joint") continue;
        PhysicsJointDesc jd{};
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n.processor.get())) {
            if (const auto* pjd = sn->asPhysicsJoint()) jd = *pjd;
        }
        const auto inA = collectUpstreamIds(doc, n.id, core::SignalType::SceneObject, 0);
        const auto inB = collectUpstreamIds(doc, n.id, core::SignalType::SceneObject, 1);
        if (!inA.empty() && nodeToPhysicsBodyId_.contains(inA[0]))
            jd.bodyA = nodeToPhysicsBodyId_[inA[0]];
        if (!inB.empty() && nodeToPhysicsBodyId_.contains(inB[0]))
            jd.bodyB = nodeToPhysicsBodyId_[inB[0]];
        if (jd.bodyA != 0) {
            Vec3 posA{}; Quat rotA{};
            Vec3 posB{}; Quat rotB{};
            if (phys.getBodyTransform(jd.bodyA, posA, rotA)) {
                if (jd.bodyB != 0 && phys.getBodyTransform(jd.bodyB, posB, rotB))
                    jd.anchorA = (posA + posB) * 0.5f;
                else
                    jd.anchorA = posA + Vec3{0.0f, jd.restLength, 0.0f};
            } else {
                jd.anchorA = {0.0f, 3.5f, 0.0f};
            }
            phys.addJoint(jd);
        }
    }
}

void LiveSceneRuntime::resetSimulation(PlugitAudioProcessor& proc)
{
    physicsGraphHash_ = 0;
    elapsedSec_ = 0.0f;
    particleSims_.clear();
    gameSession_.reset();
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& n : proc.patchDocument().nodes()) {
            if (n.typeId == "scene.script" && n.processor) {
                if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    if (auto* w = sn->asScriptWorker())
                        w->submitScript(std::string(sn->getProgramSource()), 0.0, 2000);
                }
            }
        }
    }
    rebuildPhysicsIfNeeded(proc);
}

void LiveSceneRuntime::append3DSubgraph(
    PlugitAudioProcessor& proc,
    uint64_t rootNodeId,
    const core::VisualTelemetryFrame& tele,
    Scene3DRenderPacket& packet,
    float dtSec)
{
    const auto& doc = proc.patchDocument();
    struct StackEntry {
        uint64_t id = 0;
        Mat4 parentMat = Mat4::identity();
    };
    if (!parametricReady_) {
        for (int i = 0; i < 7; ++i)
            parametricMeshes_[static_cast<size_t>(i)] = MeshGenerator::createParametric(static_cast<Shape3DKind>(i), 0.5f, 18);
        knobMesh_ = MeshGenerator::createKnobPointerMesh(0.28f, 0.24f);
        jackMesh_ = MeshGenerator::createPatchJackMesh(0.14f, 0.12f);
        parametricReady_ = true;
    }
    std::unordered_set<uint64_t> visited;
    std::vector<StackEntry> stack = {{rootNodeId, Mat4::identity()}};
    lastPacketObjNodeIds_.clear();
    mergedParticles_.clear();
    jackWorldInfos_.clear();
    rendered3DCableCount_ = 0;

    struct ExplicitCableReq {
        uint64_t nodeId = 0;
        uint64_t jackA = 0;
        uint64_t jackB = 0;
        Cable3DDesc desc{};
        PbrMaterialDesc mat{};
        bool hasCustomMat = false;
        std::optional<SurfaceProgramDesc> surf;
    };
    std::vector<ExplicitCableReq> explicitCables;

    while (!stack.empty()) {
        const auto entry = stack.back();
        const uint64_t id = entry.id;
        stack.pop_back();
        if (!visited.insert(id).second) continue;
        const auto* n = doc.findNode(id);
        if (n == nullptr || n->bypassed) continue;

        auto* snMut = dynamic_cast<nodes::SceneGraphNodeBase*>(n->processor.get());
        const auto* sn = snMut;
        Mat4 nextParent = entry.parentMat;

        if (n->typeId == "scene3d.view" && sn && sn->asPostProcess3D()) {
            packet.postProcess = *sn->asPostProcess3D();
            packet.orthographic = packet.postProcess.orthographic;
            packet.showLights = packet.postProcess.showLights;
        } else if (n->typeId == "scene3d.camera" && sn && sn->asCamera3D()) {
            const auto& cam = *sn->asCamera3D();
            packet.fovDeg = cam.fovDeg;
            Vec3 cTarget = packet.cameraTarget;
            const auto tgtUps = collectUpstreamIds(doc, n->id, core::SignalType::SceneObject, 0);
            if (!tgtUps.empty()) {
                if (auto bIt = nodeToPhysicsBodyId_.find(tgtUps[0]); bIt != nodeToPhysicsBodyId_.end()) {
                    Vec3 jp{}; Quat jq{};
                    if (proc.physicsWorld().getBodyTransform(bIt->second, jp, jq))
                        cTarget = jp;
                } else if (const auto* tn = doc.findNode(tgtUps[0])) {
                    cTarget = {readParam(*tn, "x", 0.0f), readParam(*tn, "y", 0.0f), readParam(*tn, "z", 0.0f)};
                }
            }
            const float effectiveYaw = cam.yawDeg + cam.turntableRadSec * elapsedSec_ * (180.0f / kPiF);
            const float effectivePitch = (cam.followMode == 2) ? std::max(cam.pitchDeg, 68.0f) : cam.pitchDeg;
            const float yaw = effectiveYaw * kDegToRad;
            const float pitch = std::clamp(effectivePitch, -85.0f, 85.0f) * kDegToRad;
            const float dist = std::max(0.5f, cam.distance);
            packet.cameraTarget = entry.parentMat.transformPoint(cTarget);
            packet.cameraEye = packet.cameraTarget + Vec3{
                std::cos(pitch) * std::sin(yaw) * dist,
                std::sin(pitch) * dist,
                std::cos(pitch) * std::cos(yaw) * dist
            };
            continue;
        } else if (n->typeId == "scene3d.group") {
            const float sc = std::max(0.01f, readParam(*n, "scale", 1.0f));
            const Mat4 gLocal = Mat4::fromTrs(
                {readParam(*n, "posX", 0.0f), readParam(*n, "posY", 0.0f), readParam(*n, "posZ", 0.0f)},
                {0.0f, readParam(*n, "rotY", 0.0f), 0.0f},
                {sc, sc, sc});
            nextParent = Mat4::multiply(entry.parentMat, gLocal);
        } else if (n->typeId == "scene3d.sky" && sn && sn->asSky()) {
            packet.sky = *sn->asSky();
            packet.sky.sunHeightDeg = std::clamp(packet.sky.sunHeightDeg + sn->liveCvModulation(0) * 45.0f, -45.0f, 90.0f);
        } else if (n->typeId == "scene3d.fog" && sn && sn->asFog()) {
            packet.fog = *sn->asFog();
            packet.fog.density = std::max(0.0f, packet.fog.density + sn->liveCvModulation(0) * 0.1f);
        } else if (n->typeId == "scene3d.env_map" && sn) {
            packet.envIntensity = readParam(*n, "exposure", 1.0f);
            packet.envRotationDeg = readParam(*n, "turn", 0.0f);
            packet.envBlur = readParam(*n, "blur", 0.2f);
            packet.envPreset = static_cast<BuiltinHdrPreset>(std::clamp(static_cast<int>(std::round(readParam(*n, "preset", 0.0f))), 0, 3));
            packet.showEnvBackdrop = (readParam(*n, "showBackdrop", 1.0f) >= 0.5f);
            const auto srcPath = sn->getProgramSource();
            if (!srcPath.empty())
                packet.envMapPath = std::string(srcPath);
        } else if (n->typeId == "scene3d.light" && sn && sn->asLight3D()) {
            if (packet.lights.size() < kMaxSceneLights) {
                auto l = *sn->asLight3D();
                l.intensity = std::max(0.0f, l.intensity + sn->liveCvModulation(0) * 4.0f);
                l.position = entry.parentMat.transformPoint(l.position);
                packet.lights.push_back(l);
            }
        } else if (n->typeId == "scene3d.particles" && sn && sn->asParticleEmitter()) {
            auto emDesc = *sn->asParticleEmitter();
            emDesc.emitRatePerSec = std::max(0.0f, emDesc.emitRatePerSec + sn->liveCvModulation(0) * 500.0f);
            packet.particleStyle = {emDesc.colorStart, emDesc.colorEnd, emDesc.particleSize, emDesc.shapeKind};
            auto& sim = particleSims_[n->id];
            if (sim.particles().empty()) {
                sim.prepare(std::min<uint32_t>(emDesc.maxParticles, 65536u));
                sim.burst(64u, emDesc);
            }
            if (snMut != nullptr) {
                const uint32_t trigBurst = snMut->consumePendingBurst();
                if (trigBurst > 0)
                    sim.burst(trigBurst, emDesc);
            }
            sim.step(dtSec, emDesc);
            for (const auto& pt : sim.particles()) {
                if (!pt.alive) continue;
                if (mergedParticles_.size() >= 65536u) break;
                auto pTransformed = pt;
                pTransformed.position = entry.parentMat.transformPoint(pt.position);
                mergedParticles_.push_back(pTransformed);
            }
        } else if (n->typeId == "scene3d.clones" && sn && sn->asCloneArray()) {
            const auto ups = collectUpstreamIds(doc, n->id, core::SignalType::SceneObject);
            const MeshData* baseMesh = ups.empty() ? &parametricMeshes_[0] : resolveMeshForNode(doc, ups[0]);
            std::optional<SurfaceProgramDesc> surf;
            const PbrMaterialDesc mat = ups.empty()
                ? calibratedPbrPreset(PbrMaterialPreset::Chrome)
                : resolveMaterialChain(doc, ups[0], surf);
            const auto mats = MeshGenerator::generateCloneTransforms(*sn->asCloneArray(), tele.spectrumBins);
            Scene3DInstancedBatch batch;
            batch.mesh = baseMesh;
            batch.material = mat;
            batch.surfaceProgram = std::move(surf);
            const size_t gpuLimit = std::min<size_t>(mats.size(), kMaxSceneClones);
            batch.instanceModels.reserve(gpuLimit);
            batch.instanceFft.reserve(gpuLimit);
            for (size_t i = 0; i < gpuLimit; ++i) {
                batch.instanceModels.push_back(Mat4::multiply(entry.parentMat, mats[i]));
                const size_t bin = (i * tele.spectrumBins.size()) / std::max<size_t>(1u, gpuLimit);
                const float fVal = (!tele.spectrumBins.empty() && sn->asCloneArray()->bindAudioSpectrum)
                    ? std::clamp(tele.spectrumBins[std::min(bin, tele.spectrumBins.size() - 1)], 0.0f, 1.0f)
                    : 0.0f;
                batch.instanceFft.push_back(fVal);
            }
            packet.instancedBatches.push_back(std::move(batch));
            continue;
        } else if (n->typeId == "scene3d.control") {
            const auto kind = static_cast<Control3DKind>(std::clamp(static_cast<int>(std::round(readParam(*n, "kind", 0.0f))), 0, 3));
            const float val = std::clamp(readParam(*n, "value", 0.5f), 0.0f, 1.0f);
            const Vec3 pos{readParam(*n, "x", 0.0f), readParam(*n, "y", 0.0f), readParam(*n, "z", 0.0f)};
            const Vec3 rot{readParam(*n, "rotX", 0.0f), readParam(*n, "rotY", 0.0f), readParam(*n, "rotZ", 0.0f)};
            const float sc = std::clamp(readParam(*n, "scale", 1.0f), 0.05f, 10.0f);
            const float travel = std::clamp(readParam(*n, "travel", 0.6f), 0.1f, 2.0f);
            const auto colorIdx = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(readParam(*n, "color", 0.0f))), 0, 7));
            const ColorRgba accent = modularPaletteColor(colorIdx);

            std::optional<SurfaceProgramDesc> surf;
            const bool hasMatIn = !collectUpstreamIds(doc, n->id, core::SignalType::SceneMaterial, 0).empty();
            PbrMaterialDesc mat = hasMatIn
                ? resolveMaterialChain(doc, n->id, surf)
                : calibratedPbrPreset(PbrMaterialPreset::Chrome);
            if (!hasMatIn) {
                mat.albedo = {0.16f, 0.19f, 0.24f, 1.0f};
                mat.metallic = 0.45f;
                mat.roughness = 0.36f;
                mat.emission = accent;
                mat.emissionIntensity = (active3DControlNodeId_ == n->id) ? 1.1f : (0.18f + 0.55f * val);
            }
            const Mat4 baseMat = Mat4::multiply(entry.parentMat, Mat4::fromTrs(pos, rot, {sc, sc, sc}));

            if (kind == Control3DKind::Knob) {
                const float angleDeg = 135.0f - val * 270.0f; // Clockwise around +Z for higher values
                const Mat4 model = Mat4::multiply(baseMat, Mat4::fromTrs({0, 0, 0}, {0, 0, angleDeg}, {1, 1, 1}));
                packet.objects.push_back({&knobMesh_, model, mat, surf, false, false});
                lastPacketObjNodeIds_.push_back(n->id);
            } else if (kind == Control3DKind::Slider) {
                PbrMaterialDesc railMat = calibratedPbrPreset(PbrMaterialPreset::Chrome);
                railMat.albedo = {0.07f, 0.08f, 0.11f, 1.0f};
                railMat.metallic = 0.2f;
                railMat.roughness = 0.65f;
                const Mat4 railM = Mat4::multiply(baseMat, Mat4::fromTrs({0, 0, 0.02f}, {0, 0, 0}, {0.10f, travel + 0.14f, 0.06f}));
                packet.objects.push_back({&parametricMeshes_[0], railM, railMat, std::nullopt, false, false});
                lastPacketObjNodeIds_.push_back(n->id);

                const float yOff = (val - 0.5f) * travel;
                const Mat4 capM = Mat4::multiply(baseMat, Mat4::fromTrs({0, yOff, 0.10f}, {0, 0, 0}, {0.26f, 0.16f, 0.18f}));
                packet.objects.push_back({&parametricMeshes_[0], capM, mat, surf, false, false});
                lastPacketObjNodeIds_.push_back(n->id);
            } else if (kind == Control3DKind::Button) {
                const float pressZ = (val >= 0.5f) ? 0.02f : 0.08f;
                mat.emissionIntensity = (val >= 0.5f) ? 1.4f : 0.15f;
                const Mat4 btnM = Mat4::multiply(baseMat, Mat4::fromTrs({0, 0, pressZ}, {0, 0, 0}, {0.32f, 0.32f, 0.14f}));
                packet.objects.push_back({&parametricMeshes_[0], btnM, mat, surf, false, false});
                lastPacketObjNodeIds_.push_back(n->id);
            } else { // Toggle
                const float tiltX = (val >= 0.5f) ? -28.0f : 28.0f;
                PbrMaterialDesc batMat = calibratedPbrPreset(PbrMaterialPreset::Chrome);
                batMat.emission = accent;
                batMat.emissionIntensity = (val >= 0.5f) ? 0.9f : 0.12f;
                const Mat4 batM = Mat4::multiply(baseMat, Mat4::fromTrs({0, 0, 0.14f}, {90.0f + tiltX, 0, 0}, {0.10f, 0.30f, 0.10f}));
                packet.objects.push_back({&parametricMeshes_[2], batM, batMat, surf, false, false});
                lastPacketObjNodeIds_.push_back(n->id);
            }
        } else if (n->typeId == "scene3d.jack") {
            const bool isOut = (readParam(*n, "direction", 0.0f) >= 0.5f);
            const auto sigKind = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(readParam(*n, "signalKind", 0.0f))), 0, 1));
            const Vec3 pos{readParam(*n, "x", 0.0f), readParam(*n, "y", 0.0f), readParam(*n, "z", 0.0f)};
            const Vec3 rot{readParam(*n, "rotX", 0.0f), readParam(*n, "rotY", 0.0f), readParam(*n, "rotZ", 0.0f)};
            const float sc = std::clamp(readParam(*n, "scale", 1.0f), 0.05f, 10.0f);
            const auto colorIdx = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(readParam(*n, "color", 1.0f))), 0, 7));
            const ColorRgba accent = modularPaletteColor(colorIdx);
            const float lvl = sn ? sn->liveSignalLevel() : 0.0f;

            std::optional<SurfaceProgramDesc> surf;
            const bool hasMatIn = !collectUpstreamIds(doc, n->id, core::SignalType::SceneMaterial, 0).empty();
            PbrMaterialDesc mat = hasMatIn
                ? resolveMaterialChain(doc, n->id, surf)
                : calibratedPbrPreset(PbrMaterialPreset::Chrome);
            const bool hi = (hovered3DJackDstId_ == n->id || dragging3DJackSrcId_ == n->id);
            if (!hasMatIn) {
                mat.albedo = isOut ? ColorRgba{0.78f, 0.80f, 0.84f, 1.0f} : ColorRgba{0.34f, 0.37f, 0.42f, 1.0f};
                mat.metallic = 0.88f;
                mat.roughness = 0.24f;
                mat.emission = accent;
                mat.emissionIntensity = hi ? 1.5f : (0.15f + 0.9f * lvl);
            }

            const Mat4 model = Mat4::multiply(entry.parentMat, Mat4::fromTrs(pos, rot, {sc, sc, sc}));
            packet.objects.push_back({&jackMesh_, model, mat, surf, false, false});
            lastPacketObjNodeIds_.push_back(n->id);

            const Vec3 worldPos = model.transformPoint({0.0f, 0.0f, 0.0f});
            const Vec3 worldNormal = (model.transformPoint({0.0f, 0.0f, 1.0f}) - worldPos).normalized();
            jackWorldInfos_[n->id] = {n->id, worldPos, worldNormal, isOut, sigKind, colorIdx, lvl};
        } else if (n->typeId == "scene3d.cable") {
            ExplicitCableReq req;
            req.nodeId = n->id;
            const auto inA = collectUpstreamIds(doc, n->id, core::SignalType::SceneObject, 0);
            const auto inB = collectUpstreamIds(doc, n->id, core::SignalType::SceneObject, 1);
            if (!inA.empty()) req.jackA = inA[0];
            if (!inB.empty()) req.jackB = inB[0];
            if (sn && sn->asCable3D())
                req.desc = *sn->asCable3D();
            req.hasCustomMat = !collectUpstreamIds(doc, n->id, core::SignalType::SceneMaterial, 0).empty();
            if (req.hasCustomMat)
                req.mat = resolveMaterialChain(doc, n->id, req.surf);
            explicitCables.push_back(std::move(req));
        } else if (n->typeId == "scene3d.shape" || n->typeId == "scene3d.model"
                   || n->typeId == "scene3d.subdivide" || n->typeId == "scene3d.displace"
                   || n->typeId == "scene3d.join")
        {
            const MeshData* mesh = resolveMeshForNode(doc, n->id);
            if (mesh != nullptr) {
                std::optional<SurfaceProgramDesc> surf;
                const PbrMaterialDesc mat = resolveMaterialChain(doc, n->id, surf);
                Vec3 pos{readParam(*n, "x", 0.0f), readParam(*n, "y", 0.0f), readParam(*n, "z", 0.0f)};
                if (sn != nullptr && n->typeId == "scene3d.shape") {
                    pos.x += sn->liveCvModulation(0);
                    pos.y += sn->liveCvModulation(1);
                    pos.z += sn->liveCvModulation(2);
                }
                Vec3 rot{readParam(*n, "rotX", 0.0f), readParam(*n, "rotY", 0.0f), readParam(*n, "rotZ", 0.0f)};
                const float sc = readParam(*n, "scale", 1.0f);
                Mat4 model = Mat4::fromTrs(pos, rot, {sc, sc, sc});

                if (auto bIt = nodeToPhysicsBodyId_.find(n->id); bIt != nodeToPhysicsBodyId_.end()) {
                    Vec3 jPos{};
                    Quat jRot{};
                    if (proc.physicsWorld().getBodyTransform(bIt->second, jPos, jRot)) {
                        model = Mat4::fromPosQuatScale(jPos, jRot, {sc, sc, sc});
                    }
                }
                model = Mat4::multiply(entry.parentMat, model);
                const bool isMirror = (n->typeId == "scene3d.shape" && static_cast<int>(std::round(readParam(*n, "shape", 0.0f))) == 6);
                packet.objects.push_back({mesh, model, mat, surf, isMirror, false});
                lastPacketObjNodeIds_.push_back(n->id);
            }
            if (n->typeId == "scene3d.subdivide" || n->typeId == "scene3d.displace" || n->typeId == "scene3d.join")
                continue;
        }

        for (uint64_t up : collectUpstreamIds(doc, id, core::SignalType::SceneObject))
            stack.push_back({up, nextParent});
    }

    packet.particles = mergedParticles_;

    // Post-pass: emit explicit scene3d.cable catenary tubes & live auto-cables between patched 3D jacks
    auto pairKey = [](uint64_t a, uint64_t b) noexcept -> uint64_t {
        const uint64_t lo = std::min(a, b);
        const uint64_t hi = std::max(a, b);
        return hashCombine64(lo, hi);
    };
    std::unordered_set<uint64_t> coveredPairs;

    for (const auto& req : explicitCables) {
        const auto itA = jackWorldInfos_.find(req.jackA);
        const auto itB = jackWorldInfos_.find(req.jackB);
        if (itA == jackWorldInfos_.end() || itB == jackWorldInfos_.end())
            continue;
        coveredPairs.insert(pairKey(req.jackA, req.jackB));
        const Vec3 pA = itA->second.worldPos + itA->second.worldNormal * 0.10f;
        const Vec3 pB = itB->second.worldPos + itB->second.worldNormal * 0.10f;
        auto& mesh = dynamicCableMeshes_[req.nodeId];
        mesh = MeshGenerator::createCatenaryTube(pA, pB, req.desc.sag, req.desc.thickness, req.desc.bowZ, req.desc.segments, 8u);
        PbrMaterialDesc mat = req.hasCustomMat ? req.mat : calibratedPbrPreset(PbrMaterialPreset::Chrome);
        if (!req.hasCustomMat) {
            const ColorRgba c = modularPaletteColor(req.desc.colorIndex);
            mat.albedo = c;
            mat.metallic = 0.08f;
            mat.roughness = 0.42f;
            mat.emission = c;
            mat.emissionIntensity = 0.12f + 0.5f * std::max(itA->second.liveLevel, itB->second.liveLevel);
        }
        packet.objects.push_back({&mesh, Mat4::identity(), mat, req.surf, false, false});
        lastPacketObjNodeIds_.push_back(0u); // Cables don't block picking jacks behind them
        ++rendered3DCableCount_;
    }

    for (const auto& c : doc.cables()) {
        if (c.signalType != core::SignalType::Audio && c.signalType != core::SignalType::CV)
            continue;
        const auto itSrc = jackWorldInfos_.find(c.srcNodeId);
        const auto itDst = jackWorldInfos_.find(c.dstNodeId);
        if (itSrc == jackWorldInfos_.end() || itDst == jackWorldInfos_.end())
            continue;
        if (coveredPairs.contains(pairKey(c.srcNodeId, c.dstNodeId)))
            continue;
        const Vec3 pA = itSrc->second.worldPos + itSrc->second.worldNormal * 0.10f;
        const Vec3 pB = itDst->second.worldPos + itDst->second.worldNormal * 0.10f;
        const uint64_t cacheKey = 0xCABA000000000000ULL ^ c.id;
        auto& mesh = dynamicCableMeshes_[cacheKey];
        mesh = MeshGenerator::createCatenaryTube(pA, pB, 0.48f, 0.032f, 0.24f, 18u, 8u);
        PbrMaterialDesc mat;
        const ColorRgba col = modularPaletteColor(c.signalType == core::SignalType::CV ? 0u : 1u);
        mat.albedo = col;
        mat.metallic = 0.06f;
        mat.roughness = 0.45f;
        mat.emission = col;
        mat.emissionIntensity = 0.10f + 0.65f * itSrc->second.liveLevel;
        packet.objects.push_back({&mesh, Mat4::identity(), mat, std::nullopt, false, false});
        lastPacketObjNodeIds_.push_back(0u);
        ++rendered3DCableCount_;
    }

    if (dragging3DJackSrcId_ != 0) {
        if (const auto itS = jackWorldInfos_.find(dragging3DJackSrcId_); itS != jackWorldInfos_.end()) {
            const Vec3 pStart = itS->second.worldPos + itS->second.worldNormal * 0.10f;
            Vec3 pEnd = dragCableEndWorld_;
            if (hovered3DJackDstId_ != 0) {
                if (const auto itD = jackWorldInfos_.find(hovered3DJackDstId_); itD != jackWorldInfos_.end())
                    pEnd = itD->second.worldPos + itD->second.worldNormal * 0.10f;
            }
            dragPreviewCableMesh_ = MeshGenerator::createCatenaryTube(pStart, pEnd, 0.35f, 0.034f, 0.20f, 18u, 8u);
            PbrMaterialDesc mat;
            const ColorRgba col = modularPaletteColor(dragging3DJackSignalKind_ == 1u ? 0u : 1u);
            mat.albedo = col;
            mat.metallic = 0.1f;
            mat.roughness = 0.35f;
            mat.emission = col;
            mat.emissionIntensity = (hovered3DJackDstId_ != 0) ? 1.35f : 0.65f;
            packet.objects.push_back({&dragPreviewCableMesh_, Mat4::identity(), mat, std::nullopt, false, false});
            lastPacketObjNodeIds_.push_back(0u);
            ++rendered3DCableCount_;
        }
    }

    if (packet.lights.empty()) {
        Light3DDesc defLight;
        defLight.kind = Light3DKind::Directional;
        defLight.direction = {-0.45f, -0.82f, -0.35f};
        defLight.intensity = 2.6f;
        packet.lights.push_back(defLight);
    }
}

void LiveSceneRuntime::tickAndRender(
    PlugitAudioProcessor& proc,
    const core::VisualTelemetryFrame& tele,
    int targetWidth,
    int targetHeight,
    float dtSec,
    bool skipSoftware3DRaster)
{
    elapsedSec_ += std::clamp(dtSec, 0.001f, 0.1f);
    rebuildPhysicsIfNeeded(proc);

    bool needsGamepad = false;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& n : proc.patchDocument().nodes()) {
            if (n.typeId == "util.gamepad" || n.typeId == "scene2d.character" || n.typeId == "scene3d.character") {
                needsGamepad = true;
                break;
            }
        }
    }
    gamepadPoller_.setEnabled(needsGamepad);
    if (needsGamepad)
        gamepadPoller_.pollInto(*proc.spatialAudioEngine().inputBank());

    if (!physicsLinks_.empty()) {
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            for (const auto& n : proc.patchDocument().nodes()) {
                if (n.typeId != "scene3d.body" || n.bypassed) continue;
                if (auto* snMut = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    const float imp = snMut->consumePendingImpulse();
                    if (imp > 0.001f && nodeToPhysicsBodyId_.contains(n.id))
                        proc.physicsWorld().applyImpulse(nodeToPhysicsBodyId_[n.id], {0.0f, imp * 6.0f, 0.0f});
                }
            }
        }
        proc.physicsWorld().step(std::clamp(dtSec, 1.0f / 120.0f, 1.0f / 20.0f));
        for (const auto& lnk : physicsLinks_) {
            if (lnk.hasSoundSlot) {
                Vec3 p{}; Quat q{};
                if (proc.physicsWorld().getBodyTransform(lnk.bodyId, p, q)) {
                    SpatialSoundDesc sDesc;
                    sDesc.sourceSlot = lnk.soundSlot;
                    sDesc.position = p;
                    sDesc.velocity = proc.physicsWorld().getBodyLinearVelocity(lnk.bodyId);
                    proc.spatialAudioEngine().upsertSource(lnk.soundSlot, sDesc);
                }
            }
        }
    }

    std::vector<uint64_t> sceneRoots;
    activeScriptNodeIds_.clear();
    bool next3D = false;
    bool nextWants60 = false;
    bool hasExplicitListener = false;
    bool nextNodeShowZones = false;
    std::vector<ZoneDesc> activeZoneDescs;
    std::string nextShaderCode;
    Vec3 explicitListenerPos{0.0f, 1.6f, 4.0f};
    Vec3 explicitListenerFwd{0.0f, 0.0f, -1.0f};
    std::array<bool, SpatialAudioStateBank::kMaxSources> physLinkedSoundSlots{};
    for (const auto& lnk : physicsLinks_) {
        if (lnk.hasSoundSlot && lnk.soundSlot < physLinkedSoundSlots.size())
            physLinkedSoundSlots[lnk.soundSlot] = true;
    }

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto& doc = proc.patchDocument();
        for (const auto& n : doc.nodes()) {
            if (auto* snMut = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get()))
                snMut->applyPendingUiUpdates();
            if (n.typeId == "scene.root" || n.typeId == "scene3d.view"
                || n.typeId == "scene2d.world" || n.typeId == "scene3d.world")
            {
                sceneRoots.push_back(n.id);
                if (n.typeId == "scene3d.view" || n.typeId == "scene3d.world")
                    next3D = true;
                if (n.typeId == "scene.root") {
                    if (readParam(n, "frameRate", 1.0f) >= 0.5f) nextWants60 = true;
                }
            }
            if (n.typeId == "scene.script" && !n.bypassed) {
                activeScriptNodeIds_.push_back(n.id);
                if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    const std::string diag = sn->lastCompileDiagnostic();
                    if (!diag.empty()) lastDiagnostic_ = diag;
                    if (auto* w = sn->asScriptWorker(); w != nullptr && !w->isBusy()) {
                        const float rms = 0.5f * (tele.rmsL + tele.rmsR);
                        const float peak = std::max(tele.peakL, tele.peakR);
                        const auto& bank = *proc.spatialAudioEngine().inputBank();
                        auto& eng = w->engine();
                        eng.setAudioSnapshot(rms, peak, elapsedSec_,
                                             static_cast<float>(proc.liveBeat()),
                                             static_cast<float>(proc.liveBpm()));
                        eng.setMouseSnapshot(bank.mouseX(), bank.mouseY(), bank.mouseDown() > 0.5f);
                        for (uint32_t pi = 0; pi < 4u; ++pi)
                            eng.setGamepadSnapshot(pi, bank.gamepads[pi]);
                        eng.stepAnimations(dtSec, rms, bank.mouseX(), bank.mouseY());
                        eng.stepTick(dtSec);
                        for (const auto& nev : eng.drainPendingNotes())
                            proc.pushEditorMidi(nev.status, nev.note, nev.velocity);
                    }
                }
            }
            if (n.typeId == "scene3d.shape" || n.typeId == "scene3d.clones"
                || n.typeId == "scene3d.particles" || n.typeId == "scene3d.body"
                || n.typeId == "scene3d.model" || n.typeId == "scene3d.join"
                || n.typeId == "scene3d.subdivide" || n.typeId == "scene3d.displace"
                || n.typeId == "scene3d.group" || n.typeId == "scene3d.control"
                || n.typeId == "scene3d.jack" || n.typeId == "scene3d.cable")
            {
                next3D = true;
            }
            if (!n.bypassed) {
                if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    if (const auto* rz = sn->asReverbZone())
                        proc.spatialAudioEngine().upsertReverbZone(rz->zoneSlot, *rz);
                    if (const auto* ss = sn->asSpatialSound()) {
                        if (ss->sourceSlot < physLinkedSoundSlots.size() && !physLinkedSoundSlots[ss->sourceSlot])
                            proc.spatialAudioEngine().upsertSource(ss->sourceSlot, *ss);
                    }
                    if (const auto* zd = sn->asZoneDesc()) {
                        activeZoneDescs.push_back(*zd);
                        if (zd->showZones)
                            nextNodeShowZones = true;
                    }
                }
                if (n.typeId == "scene3d.listener") {
                    hasExplicitListener = true;
                    explicitListenerPos = {readParam(n, "posX", 0.0f), readParam(n, "posY", 1.6f), readParam(n, "posZ", 4.0f)};
                    const float yRad = readParam(n, "yawDeg", 0.0f) * kDegToRad;
                    explicitListenerFwd = {std::sin(yRad), 0.0f, -std::cos(yRad)};
                }
            }
            if (n.typeId == "scene.shader_code" && !n.bypassed) {
                if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    const std::string diag = sn->lastCompileDiagnostic();
                    if (!diag.empty()) lastDiagnostic_ = diag;
                    if (nextShaderCode.empty())
                        nextShaderCode = std::string(sn->getProgramSource());
                }
            }
        }
        if (sceneRoots.empty() && !activeScriptNodeIds_.empty())
            sceneRoots = activeScriptNodeIds_;
        nodeShowZones_ = nextNodeShowZones;
        if (!activeZoneDescs.empty()) {
            std::sort(activeZoneDescs.begin(), activeZoneDescs.end(),
                      [](const ZoneDesc& a, const ZoneDesc& b) { return a.zoneIndex < b.zoneIndex; });
            uint64_t zSig = 14695981039346656037ULL;
            for (const auto& zd : activeZoneDescs) {
                zSig = hashCombine64(zSig, static_cast<uint64_t>(zd.zoneIndex));
                zSig = hashCombine64(zSig, static_cast<uint64_t>(zd.type));
                zSig = hashCombine64(zSig, static_cast<uint64_t>(std::lround(zd.x * 1000.0f)));
                zSig = hashCombine64(zSig, static_cast<uint64_t>(std::lround(zd.y * 1000.0f)));
                zSig = hashCombine64(zSig, static_cast<uint64_t>(std::lround(zd.w * 1000.0f)));
                zSig = hashCombine64(zSig, static_cast<uint64_t>(std::lround(zd.h * 1000.0f)));
                zSig = hashCombine64(zSig, static_cast<uint64_t>(std::lround(zd.defaultValue * 1000.0f)));
            }
            if (zSig != zoneDescHash_) {
                zoneDescHash_ = zSig;
                zones_.setFromZoneDescs(activeZoneDescs);
            }
        } else {
            zoneDescHash_ = 0;
        }
        zones_.publishToBank(*proc.spatialAudioEngine().inputBank());
    }
    {
        std::lock_guard<std::mutex> lock(shaderCodeMutex_);
        activeShaderCode_ = std::move(nextShaderCode);
    }

    hasLiveContent_ = !sceneRoots.empty();
    has3DContent_ = next3D;
    wants60Fps_ = nextWants60 || next3D;
    if (sceneRoots.empty()) return;

    const int rw = std::clamp(targetWidth, 96, 1920);
    const int rh = std::clamp(targetHeight, 64, 1080);
    lastViewportBounds_ = {0.0f, 0.0f, static_cast<float>(rw), static_cast<float>(rh)};

    std::lock_guard<std::mutex> lock(proc.modelMutex());
    const auto& doc = proc.patchDocument();
    const auto bankPtr = proc.spatialAudioEngine().inputBank();

    primarySceneNodeId_ = sceneRoots.front();
    for (uint64_t rootId : sceneRoots) {
        if (doc.findNode(rootId) && doc.findNode(rootId)->typeId == "scene.root") {
            primarySceneNodeId_ = rootId;
            break;
        }
    }
    if (auto it = std::find(sceneRoots.begin(), sceneRoots.end(), primarySceneNodeId_);
        it != sceneRoots.end() && it != sceneRoots.begin())
    {
        std::iter_swap(sceneRoots.begin(), it);
    }

    bool any2DGame = false;
    bool any3DGame = false;

    for (uint64_t rootId : sceneRoots) {
        auto& img = renderedImages_[rootId];
        if (!img.isValid() || img.getWidth() != rw || img.getHeight() != rh)
            img = juce::Image(juce::Image::ARGB, rw, rh, true);

        Scene3DRenderPacket packet;
        packet.width = rw;
        packet.height = rh;
        const float yaw = camYawDeg_ * kDegToRad;
        const float pitch = std::clamp(camPitchDeg_, -80.0f, 80.0f) * kDegToRad;
        packet.cameraTarget = camTarget_;
        packet.cameraEye = camTarget_ + Vec3{
            std::cos(pitch) * std::sin(yaw) * camDistance_,
            std::sin(pitch) * camDistance_,
            std::cos(pitch) * std::cos(yaw) * camDistance_
        };

        append3DSubgraph(proc, rootId, tele, packet, dtSec);
        bool has3DGame = false;
        if (bankPtr && !any3DGame) {
            has3DGame = gameSession_.step3D(doc, rootId, proc, *bankPtr, packet, dtSec, elapsedSec_);
            if (has3DGame) any3DGame = true;
        }
        const bool isPrimary = (rootId == primarySceneNodeId_);
        const bool has3DPkt = !packet.objects.empty() || !packet.particles.empty() || has3DGame
            || (doc.findNode(rootId) && (doc.findNode(rootId)->typeId == "scene3d.view" || doc.findNode(rootId)->typeId == "scene3d.world"));
        if (has3DPkt) {
            if (!(skipSoftware3DRaster && isPrimary)) {
                const int swW = std::min(rw, 220);
                const int swH = std::max(64, (swW * rh) / std::max(1, rw));
                if (!sw3dScratch_.isValid() || sw3dScratch_.getWidth() != swW || sw3dScratch_.getHeight() != swH)
                    sw3dScratch_ = juce::Image(juce::Image::ARGB, swW, swH, true);
                packet.width = swW;
                packet.height = swH;
                pbrRenderer_.renderPacketInto(packet, sw3dScratch_);
                packet.width = rw;
                packet.height = rh;
                juce::Graphics gScale(img);
                gScale.drawImage(sw3dScratch_, 0, 0, rw, rh, 0, 0, swW, swH);
            }
            if (isPrimary) {
                publish3DSnapshot(packet);
                lastPacket_ = std::move(packet);
            }
        } else {
            juce::Graphics g(img);
            g.fillAll(juce::Colour(0xff0b1018));
        }

        if (isPrimary) {
            if (!overlay2DImage_.isValid() || overlay2DImage_.getWidth() != rw || overlay2DImage_.getHeight() != rh)
                overlay2DImage_ = juce::Image(juce::Image::ARGB, rw, rh, true);
            else
                overlay2DImage_.clear(overlay2DImage_.getBounds(), juce::Colours::transparentBlack);
            has2DOverlay_ = false;
        }
        bool drewOverlayOnPrimary = false;

        const juce::Rectangle<float> fBounds{0.0f, 0.0f, static_cast<float>(rw), static_cast<float>(rh)};
        const bool has2DGameHere = (bankPtr && !any2DGame && gameSession_.step2D(doc, rootId, proc, *bankPtr, dtSec));
        if (has2DGameHere) {
            any2DGame = true;
            juce::Graphics gg(img);
            gameSession_.paint2DWorldOverlay(gg, fBounds, doc, rootId, elapsedSec_);
            if (isPrimary) {
                juce::Graphics ggo(overlay2DImage_);
                gameSession_.paint2DWorldOverlay(ggo, fBounds, doc, rootId, elapsedSec_);
                drewOverlayOnPrimary = true;
            }
        }

        if (renderer2d_.has2DOrGameContent(doc, rootId)) {
            const int gmRow = gameMenuSelectedIdx_;
            juce::Graphics g2(img);
            renderer2d_.paintSubgraph(g2, fBounds, doc, rootId, tele, bankPtr.get(), elapsedSec_,
                                      has2DGameHere, gmRow,
                                      gameMenuItems_.empty() ? nullptr : &gameMenuItems_);
            if (isPrimary) {
                juce::Graphics g2o(overlay2DImage_);
                renderer2d_.paintSubgraph(g2o, fBounds, doc, rootId, tele, bankPtr.get(), elapsedSec_,
                                          has2DGameHere, gmRow,
                                          gameMenuItems_.empty() ? nullptr : &gameMenuItems_);
                drewOverlayOnPrimary = true;
            }
        }

        const auto rootScripts = collectScriptNodesForRoot(doc, rootId);
        if (!rootScripts.empty()) {
            juce::Graphics gs(img);
            for (uint64_t sid : rootScripts) {
                const auto* snNode = doc.findNode(sid);
                if (!snNode || snNode->bypassed) continue;
                auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(snNode->processor.get());
                auto* w = sn ? sn->asScriptWorker() : nullptr;
                if (w == nullptr || w->isBusy()) continue;
                const auto& eng = w->engine();
                bool firstLayer = (!has3DPkt && rootId == sid);
                for (uint32_t ci = 1; ci <= kMaxScriptCanvases; ++ci) {
                    const auto& c = eng.canvas(ci);
                    if (c.elements.empty()) continue;
                    const juce::Image* bgOpt = has3DPkt ? &img : nullptr;
                    ScriptCanvasRenderer::paintCanvas(gs, fBounds, c, &tele, firstLayer, bgOpt, false);
                    if (isPrimary) {
                        juce::Graphics gso(overlay2DImage_);
                        ScriptCanvasRenderer::paintCanvas(
                            gso, fBounds, c, &tele, false, bgOpt, skipSoftware3DRaster);
                        drewOverlayOnPrimary = true;
                    }
                    firstLayer = false;
                }
            }
        }

        const bool drawZones = showZones_ || nodeShowZones_ || zones_.editZonesMode();
        if (drawZones && !zones_.zones().empty()) {
            juce::Graphics gz(img);
            zones_.paintZonesOverlay(gz, fBounds, drawZones, zones_.editZonesMode());
            if (isPrimary) {
                juce::Graphics gzo(overlay2DImage_);
                zones_.paintZonesOverlay(gzo, fBounds, drawZones, zones_.editZonesMode());
                drewOverlayOnPrimary = true;
            }
        }

        if (editObjectsMode_ && selected3DNodeId_ != 0 && has3DPkt) {
            if (const auto* selNode = doc.findNode(selected3DNodeId_)) {
                const Vec3 objPos{readParam(*selNode, "x", 0.0f), readParam(*selNode, "y", 0.0f), readParam(*selNode, "z", 0.0f)};
                const float aspect = static_cast<float>(rw) / static_cast<float>(std::max(1, rh));
                const Mat4 viewM = Mat4::lookAt(lastPacket_.cameraEye, lastPacket_.cameraTarget, {0, 1, 0});
                const Mat4 projM = Mat4::perspective(lastPacket_.fovDeg, aspect, lastPacket_.nearZ, lastPacket_.farZ);
                const Mat4 vp = Mat4::multiply(projM, viewM);
                const float cx = vp.m[0] * objPos.x + vp.m[4] * objPos.y + vp.m[8] * objPos.z + vp.m[12];
                const float cy = vp.m[1] * objPos.x + vp.m[5] * objPos.y + vp.m[9] * objPos.z + vp.m[13];
                const float cw = vp.m[3] * objPos.x + vp.m[7] * objPos.y + vp.m[11] * objPos.z + vp.m[15];
                const float sx = (cw > 0.01f) ? (0.5f + 0.5f * (cx / cw)) * static_cast<float>(rw) : static_cast<float>(rw) * 0.5f;
                const float sy = (cw > 0.01f) ? (0.5f - 0.5f * (cy / cw)) * static_cast<float>(rh) : static_cast<float>(rh) * 0.5f;

                auto drawGizmo = [&](juce::Graphics& gg) {
                    gg.setColour(juce::Colour(0xffef4444));
                    gg.drawLine(sx, sy, sx + 34.0f, sy, 2.4f);
                    gg.setColour(juce::Colour(0xff22c55e));
                    gg.drawLine(sx, sy, sx, sy - 34.0f, 2.4f);
                    gg.setColour(juce::Colour(0xff38bdf8));
                    gg.drawLine(sx, sy, sx - 22.0f, sy + 20.0f, 2.2f);
                    if (editTool_ == EditObjectTool::RotateX || editTool_ == EditObjectTool::RotateY || editTool_ == EditObjectTool::RotateZ) {
                        gg.setColour(juce::Colour(0xfffacc15));
                        gg.drawEllipse(sx - 26.0f, sy - 26.0f, 52.0f, 52.0f, 1.8f);
                    } else if (editTool_ == EditObjectTool::Scale) {
                        gg.setColour(juce::Colour(0xff22d3ee));
                        gg.fillRect(sx + 30.0f, sy - 4.0f, 8.0f, 8.0f);
                        gg.fillRect(sx - 4.0f, sy - 38.0f, 8.0f, 8.0f);
                    }
                };
                juce::Graphics gg(img);
                drawGizmo(gg);
                if (isPrimary) {
                    juce::Graphics ggo(overlay2DImage_);
                    drawGizmo(ggo);
                    drewOverlayOnPrimary = true;
                }
            }
        }
        if (isPrimary)
            has2DOverlay_ = drewOverlayOnPrimary;
    }

    gameSession_.setInactiveFlags(any2DGame, any3DGame);
    primaryImage_ = renderedImages_[primarySceneNodeId_];
    if (hasExplicitListener) {
        proc.spatialAudioEngine().setListener(explicitListenerPos, explicitListenerFwd, {0.0f, 1.0f, 0.0f});
    } else if (has3DContent_) {
        proc.spatialAudioEngine().setListener(
            lastPacket_.cameraEye,
            (lastPacket_.cameraTarget - lastPacket_.cameraEye).normalized(),
            lastPacket_.cameraUp);
    }
}

juce::Image LiveSceneRuntime::renderMaterialSpherePreview(
    const PbrMaterialDesc& mat,
    std::optional<SurfaceProgramDesc> surf,
    int sizePx,
    float yawDeg,
    float envIntensity)
{
    const int s = std::clamp(sizePx, 48, 256);
    if (!parametricReady_) {
        for (int i = 0; i < 7; ++i)
            parametricMeshes_[static_cast<size_t>(i)] = MeshGenerator::createParametric(static_cast<Shape3DKind>(i), 0.5f, 18);
        knobMesh_ = MeshGenerator::createKnobPointerMesh(0.28f, 0.24f);
        jackMesh_ = MeshGenerator::createPatchJackMesh(0.14f, 0.12f);
        parametricReady_ = true;
    }

    Scene3DRenderPacket pkt;
    pkt.width = s;
    pkt.height = s;
    pkt.cameraEye = {std::sin(yawDeg * kDegToRad) * 1.9f, 0.55f, std::cos(yawDeg * kDegToRad) * 1.9f};
    pkt.cameraTarget = {0.0f, 0.0f, 0.0f};
    pkt.sky.sunHeightDeg = 42.0f;
    pkt.objects.push_back({&parametricMeshes_[static_cast<size_t>(Shape3DKind::Sphere)], Mat4::identity(), mat, surf, false, false});

    Light3DDesc l0;
    l0.kind = Light3DKind::Directional;
    l0.direction = {-0.5f, -0.7f, -0.4f};
    l0.intensity = 2.8f * envIntensity;
    pkt.lights.push_back(l0);

    juce::Image img(juce::Image::ARGB, s, s, true);
    pbrRenderer_.renderPacketInto(pkt, img);
    return img;
}

bool LiveSceneRuntime::handleMouseMove(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds)
{
    if (!bounds.contains(localPt)) return false;
    const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ny = (bounds.getBottom() - localPt.y) / std::max(1.0f, bounds.getHeight());
    proc.spatialAudioEngine().inputBank()->setMouseState(nx, ny, false, 0.0f);
    bool handled = forwardPointerToScripts(proc, activeScriptNodeIds_, localPt, bounds, "pointerMove");
    if (zones_.onMouseMove(localPt, bounds)) {
        zones_.publishToBank(*proc.spatialAudioEngine().inputBank());
        return true;
    }
    return handled;
}

Vec2 LiveSceneRuntime::toRenderSpace2D(juce::Point<float> pt, juce::Rectangle<float> bounds) const noexcept
{
    const float rx = (pt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ry = (pt.y - bounds.getY()) / std::max(1.0f, bounds.getHeight());
    return {
        lastViewportBounds_.getX() + rx * lastViewportBounds_.getWidth(),
        lastViewportBounds_.getY() + ry * lastViewportBounds_.getHeight()
    };
}

bool LiveSceneRuntime::handleMouseDown(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds, bool rightClick, bool)
{
    if (!bounds.contains(localPt)) return false;
    lastDragPt_ = localPt;
    lastDragVel_ = {0.0f, 0.0f};
    const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ny = (bounds.getBottom() - localPt.y) / std::max(1.0f, bounds.getHeight());
    proc.spatialAudioEngine().inputBank()->setMouseState(nx, ny, !rightClick, 0.0f);

    if (zones_.onMouseDown(localPt, bounds, rightClick)) {
        zones_.publishToBank(*proc.spatialAudioEngine().inputBank());
        return true;
    }

    const float topNormY = (localPt.y - bounds.getY()) / std::max(1.0f, bounds.getHeight());

    // Interactive 3D Modular Jacks & Physical Controls (twist/slide/click/patch before camera orbit)
    if (!editObjectsMode_ && !lastPacket_.objects.empty()) {
        size_t hitIdx = 0;
        float hitDist = 0.0f;
        if (pbrRenderer_.pickObjectRay(lastPacket_, nx, topNormY, hitIdx, hitDist) && hitIdx < lastPacketObjNodeIds_.size()) {
            const uint64_t pickedNodeId = lastPacketObjNodeIds_[hitIdx];
            if (pickedNodeId != 0) {
                std::string pickedType;
                bool jackIsOut = false;
                uint8_t jackSigKind = 0;
                uint64_t existingSrcId = 0;
                uint64_t existingCableId = 0;
                Control3DKind ctrlKind = Control3DKind::Knob;
                float ctrlVal = 0.5f;
                bool didMutateGraph = false;
                {
                    std::lock_guard<std::mutex> lock(proc.modelMutex());
                    auto& doc = proc.patchDocument();
                    if (const auto* n = doc.findNode(pickedNodeId)) {
                        pickedType = n->typeId;
                        if (pickedType == "scene3d.jack") {
                            jackIsOut = (readParam(*n, "direction", 0.0f) >= 0.5f);
                            jackSigKind = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(readParam(*n, "signalKind", 0.0f))), 0, 1));
                            if (rightClick) {
                                std::vector<uint64_t> toRemove;
                                for (const auto& c : doc.cables()) {
                                    if ((c.dstNodeId == pickedNodeId || c.srcNodeId == pickedNodeId)
                                        && (c.signalType == core::SignalType::Audio || c.signalType == core::SignalType::CV)
                                        && jackWorldInfos_.contains(c.srcNodeId) && jackWorldInfos_.contains(c.dstNodeId))
                                    {
                                        toRemove.push_back(c.id);
                                    }
                                }
                                if (!toRemove.empty()) {
                                    doc.commitHistoryCheckpoint("Disconnect 3D Patch Cable");
                                    for (uint64_t cid : toRemove)
                                        doc.removeCable(cid, false);
                                    didMutateGraph = true;
                                }
                            } else if (!jackIsOut) {
                                for (const auto& c : doc.cables()) {
                                    if (c.dstNodeId == pickedNodeId
                                        && (c.signalType == core::SignalType::Audio || c.signalType == core::SignalType::CV)
                                        && jackWorldInfos_.contains(c.srcNodeId))
                                    {
                                        existingCableId = c.id;
                                        existingSrcId = c.srcNodeId;
                                        jackSigKind = (c.signalType == core::SignalType::CV) ? 1u : 0u;
                                        break;
                                    }
                                }
                                if (existingCableId != 0) {
                                    doc.commitHistoryCheckpoint("Move 3D Patch Cable");
                                    doc.removeCable(existingCableId, false);
                                    didMutateGraph = true;
                                }
                            }
                        } else if (pickedType == "scene3d.control" && !rightClick) {
                            ctrlKind = static_cast<Control3DKind>(std::clamp(static_cast<int>(std::round(readParam(*n, "kind", 0.0f))), 0, 3));
                            ctrlVal = std::clamp(readParam(*n, "value", 0.5f), 0.0f, 1.0f);
                            if (ctrlKind == Control3DKind::Toggle) {
                                doc.commitHistoryCheckpoint("Toggle 3D Control");
                                doc.setNodeParam(pickedNodeId, "value", (ctrlVal >= 0.5f) ? 0.0f : 1.0f, false);
                            } else if (ctrlKind == Control3DKind::Button) {
                                doc.setNodeParam(pickedNodeId, "value", 1.0f, false);
                            } else {
                                doc.commitHistoryCheckpoint("Adjust 3D Control");
                            }
                        }
                    }
                }
                if (didMutateGraph)
                    proc.recompileGraph();
                if (pickedType == "scene3d.jack") {
                    lastPicked3DNodeId_ = pickedNodeId;
                    ++pickTriggerCount_;
                    if (rightClick)
                        return true;
                    if (existingSrcId != 0) {
                        dragging3DJackSrcId_ = existingSrcId;
                        dragging3DJackSrcIsOutput_ = true;
                        dragging3DJackMovingCableId_ = existingCableId;
                    } else {
                        dragging3DJackSrcId_ = pickedNodeId;
                        dragging3DJackSrcIsOutput_ = jackIsOut;
                        dragging3DJackMovingCableId_ = 0;
                    }
                    dragging3DJackSignalKind_ = jackSigKind;
                    hovered3DJackDstId_ = 0;
                    if (const auto it = jackWorldInfos_.find(pickedNodeId); it != jackWorldInfos_.end())
                        dragCableEndWorld_ = it->second.worldPos;
                    return true;
                }
                if (pickedType == "scene3d.control" && !rightClick) {
                    lastPicked3DNodeId_ = pickedNodeId;
                    ++pickTriggerCount_;
                    if (ctrlKind != Control3DKind::Toggle) {
                        active3DControlNodeId_ = pickedNodeId;
                        active3DControlKind_ = ctrlKind;
                        active3DControlStartVal_ = ctrlVal;
                    }
                    return true;
                }
            }
        }
    }

    if (rightClick) return false;

    const Vec2 rPt = toRenderSpace2D(localPt, bounds);
    const auto& ctrlRects = renderer2d_.lastControlRects();
    for (auto it = ctrlRects.rbegin(); it != ctrlRects.rend(); ++it) {
        const auto& c = *it;
        if (!c.rect.contains(rPt.x, rPt.y)) continue;
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        const auto* n = doc.findNode(c.nodeId);
        if (n == nullptr) continue;

        activeControlNodeId_ = c.nodeId;
        activeControlKind_ = c.kind;
        activeControlRect_ = c.rect;
        activeControlStartVal_ = readParam(*n, "value", 0.5f);

        if (c.kind == SceneControlKind::Slider) {
            const float v = std::clamp((rPt.x - c.rect.getX()) / std::max(1.0f, c.rect.getWidth()), 0.0f, 1.0f);
            doc.setNodeParam(c.nodeId, "value", v, false);
        } else if (c.kind == SceneControlKind::XyPad) {
            const float vx = std::clamp((rPt.x - c.rect.getX()) / std::max(1.0f, c.rect.getWidth()), 0.0f, 1.0f);
            const float vy = std::clamp(1.0f - (rPt.y - c.rect.getY()) / std::max(1.0f, c.rect.getHeight()), 0.0f, 1.0f);
            doc.setNodeParam(c.nodeId, "value", vx, false);
            doc.setNodeParam(c.nodeId, "valueY", vy, false);
        } else if (c.kind == SceneControlKind::Toggle) {
            doc.setNodeParam(c.nodeId, "value", (activeControlStartVal_ >= 0.5f) ? 0.0f : 1.0f, false);
        } else if (c.kind == SceneControlKind::Button) {
            doc.setNodeParam(c.nodeId, "value", 1.0f, false);
        } else if (c.kind == SceneControlKind::Menu) {
            float next = activeControlStartVal_ + 0.25f;
            if (next > 1.01f) next = 0.0f;
            doc.setNodeParam(c.nodeId, "value", std::clamp(next, 0.0f, 1.0f), false);
        } else if (c.kind == SceneControlKind::GameMenu) {
            if (activeGameMenuNodeId_ != c.nodeId || activeGameMenuSpec_ != c.menuSpec || gameMenuItems_.empty()) {
                gameMenuItems_ = LiveScene2DRenderer::parseGameMenuSpec(c.menuSpec);
                activeGameMenuNodeId_ = c.nodeId;
                activeGameMenuSpec_ = c.menuSpec;
            }
            if (!gameMenuItems_.empty()) {
                const float rowH = std::min(26.0f, (c.rect.getHeight() - 16.0f) / static_cast<float>(std::max<size_t>(1, gameMenuItems_.size())));
                const int row = std::clamp(static_cast<int>((rPt.y - (c.rect.getY() + 8.0f)) / std::max(1.0f, rowH)),
                                           0, static_cast<int>(gameMenuItems_.size()) - 1);
                gameMenuSelectedIdx_ = row;
                bool dummyAct = false;
                auto& item = gameMenuItems_[static_cast<size_t>(row)];
                if (item.kind == LiveScene2DRenderer::GameMenuItem::Kind::Choice && !item.choices.empty()) {
                    const int cn = static_cast<int>(item.choices.size());
                    const int cur = std::clamp(static_cast<int>(std::lround(item.currentVal)), 0, cn - 1);
                    item.currentVal = static_cast<float>((cur + 1) % cn);
                } else if (item.kind == LiveScene2DRenderer::GameMenuItem::Kind::Range) {
                    const float normR = std::clamp((rPt.x - c.rect.getX()) / std::max(1.0f, c.rect.getWidth()), 0.0f, 1.0f);
                    item.currentVal = item.minVal + normR * (item.maxVal - item.minVal);
                }
                (void)dummyAct;
                doc.setNodeParam(c.nodeId, "value", static_cast<float>(row), false);
            }
        }
        return true;
    }
    capturedScriptNodeId_ = 0;
    capturedScriptCanvasIdx_ = 1;
    capturedScriptElemId_ = 0;
    uint64_t hitSid = 0, hitEid = 0;
    uint32_t hitCid = 1;
    if (forwardPointerToScripts(proc, activeScriptNodeIds_, localPt, bounds, "pointerDown", 0.0f,
                                &hitSid, &hitCid, &hitEid))
    {
        capturedScriptNodeId_ = hitSid;
        capturedScriptCanvasIdx_ = hitCid;
        capturedScriptElemId_ = hitEid;
        return true;
    }
    if (hitEid != 0) {
        capturedScriptNodeId_ = hitSid;
        capturedScriptCanvasIdx_ = hitCid;
        capturedScriptElemId_ = hitEid;
    }

    // Runtime 3D Object Ray-Pick -> DSP Parameter Binding (MNodes / Viewport3D)
    if (!editObjectsMode_ && !lastPacket_.objects.empty()) {
        size_t hitIdx = 0;
        float hitDist = 0.0f;
        if (pbrRenderer_.pickObjectRay(lastPacket_, nx, topNormY, hitIdx, hitDist) && hitIdx < lastPacketObjNodeIds_.size()) {
            const uint64_t pickedNodeId = lastPacketObjNodeIds_[hitIdx];
            lastPicked3DNodeId_ = pickedNodeId;
            ++pickTriggerCount_;
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            for (const auto& sw : doc.scene().widgets) {
                if (sw.pickParamNodeId != 0 && !sw.pickParamName.empty()) {
                    const float nextVal = (lastPacketObjNodeIds_.size() > 1)
                        ? static_cast<float>(hitIdx) / static_cast<float>(lastPacketObjNodeIds_.size() - 1)
                        : 1.0f;
                    doc.setNodeParam(sw.pickParamNodeId, sw.pickParamName, nextVal, true);
                }
            }
        }
    }

    if (editObjectsMode_ && !lastPacket_.objects.empty()) {
        size_t hitIdx = 0;
        float hitDist = 0.0f;
        if (pbrRenderer_.pickObjectRay(lastPacket_, nx, topNormY, hitIdx, hitDist) && hitIdx < lastPacketObjNodeIds_.size()) {
            selected3DNodeId_ = lastPacketObjNodeIds_[hitIdx];
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            if (const auto* n = doc.findNode(selected3DNodeId_)) {
                editStartPos_ = {readParam(*n, "x", 0.0f), readParam(*n, "y", 0.0f), readParam(*n, "z", 0.0f)};
                editStartRot_ = {readParam(*n, "rotX", 0.0f), readParam(*n, "rotY", 0.0f), readParam(*n, "rotZ", 0.0f)};
                editStartRotDeg_ = editStartRot_.y;
                editStartScale_ = readParam(*n, "scale", 1.0f);
                doc.commitHistoryCheckpoint("Edit 3D Object Transform");
                editDragActive_ = true;
            }
            return true;
        }
        selected3DNodeId_ = 0;
        editDragActive_ = false;
        return false;
    }

    if (has3DContent_) {
        const float aspect = static_cast<float>(std::max(1, lastPacket_.width)) / static_cast<float>(std::max(1, lastPacket_.height));
        const Vec3 fwd = (lastPacket_.cameraTarget - lastPacket_.cameraEye).normalized();
        const Vec3 right = Vec3::cross(fwd, {0, 1, 0}).normalized();
        const Vec3 up = Vec3::cross(right, fwd).normalized();
        const float ndcX = nx * 2.0f - 1.0f;
        const float ndcY = 1.0f - topNormY * 2.0f;
        const float tanHalf = std::tan(lastPacket_.fovDeg * kDegToRad * 0.5f);
        const Ray3 ray{lastPacket_.cameraEye, (fwd + right * (ndcX * aspect * tanHalf) + up * (ndcY * tanHalf)).normalized()};

        uint64_t hitB = 0;
        if (proc.physicsWorld().grabBody(ray, 50.0f, hitB)) {
            grabbedBodyId_ = hitB;
            return true;
        }
        orbitingCamera_ = true;
        return true;
    }
    return false;
}

bool LiveSceneRuntime::handleMouseDrag(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds, bool shiftDown)
{
    const auto delta = localPt - lastDragPt_;
    lastDragVel_ = delta;
    lastDragPt_ = localPt;

    const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ny = (bounds.getBottom() - localPt.y) / std::max(1.0f, bounds.getHeight());
    proc.spatialAudioEngine().inputBank()->setMouseState(nx, ny, true, 0.0f);

    if (zones_.onMouseDrag(localPt, bounds, shiftDown)) {
        zones_.publishToBank(*proc.spatialAudioEngine().inputBank());
        return true;
    }

    if (activeControlNodeId_ != 0) {
        const Vec2 rPt = toRenderSpace2D(localPt, bounds);
        const float fine = shiftDown ? 0.25f : 1.0f;
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        if (const auto* n = doc.findNode(activeControlNodeId_)) {
            if (activeControlKind_ == SceneControlKind::Knob) {
                const float cur = readParam(*n, "value", activeControlStartVal_);
                const float next = std::clamp(cur - delta.y * 0.005f * fine, 0.0f, 1.0f);
                doc.setNodeParam(activeControlNodeId_, "value", next, false);
            } else if (activeControlKind_ == SceneControlKind::Slider) {
                const float next = std::clamp((rPt.x - activeControlRect_.getX()) / std::max(1.0f, activeControlRect_.getWidth()), 0.0f, 1.0f);
                doc.setNodeParam(activeControlNodeId_, "value", next, false);
            } else if (activeControlKind_ == SceneControlKind::XyPad) {
                const float nx = std::clamp((rPt.x - activeControlRect_.getX()) / std::max(1.0f, activeControlRect_.getWidth()), 0.0f, 1.0f);
                const float ny = std::clamp(1.0f - (rPt.y - activeControlRect_.getY()) / std::max(1.0f, activeControlRect_.getHeight()), 0.0f, 1.0f);
                doc.setNodeParam(activeControlNodeId_, "value", nx, false);
                doc.setNodeParam(activeControlNodeId_, "valueY", ny, false);
            }
        }
        return true;
    }

    if (capturedScriptNodeId_ != 0 && capturedScriptElemId_ != 0) {
        if (forwardCapturedPointerToScript(proc, capturedScriptNodeId_, capturedScriptCanvasIdx_, capturedScriptElemId_,
                                           localPt, bounds, "drag"))
        {
            return true;
        }
    } else if (forwardPointerToScripts(proc, activeScriptNodeIds_, localPt, bounds, "drag")) {
        return true;
    }

    const float fine = shiftDown ? 0.2f : 1.0f;
    if (active3DControlNodeId_ != 0 && (active3DControlKind_ == Control3DKind::Knob || active3DControlKind_ == Control3DKind::Slider)) {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        if (const auto* n = doc.findNode(active3DControlNodeId_)) {
            const float cur = readParam(*n, "value", active3DControlStartVal_);
            const float next = std::clamp(cur - delta.y * 0.005f * fine, 0.0f, 1.0f);
            doc.setNodeParam(active3DControlNodeId_, "value", next, false);
        }
        return true;
    }
    if (dragging3DJackSrcId_ != 0 && !lastPacket_.objects.empty()) {
        const float topNormY = (localPt.y - bounds.getY()) / std::max(1.0f, bounds.getHeight());
        const Ray3 ray = computePacketCameraRay(lastPacket_, nx, topNormY);
        if (const auto itS = jackWorldInfos_.find(dragging3DJackSrcId_); itS != jackWorldInfos_.end()) {
            Vec3 hitPlane{};
            if (intersectRayWithPlane(ray, itS->second.worldPos, itS->second.worldNormal, hitPlane))
                dragCableEndWorld_ = hitPlane;
            else
                dragCableEndWorld_ = ray.origin + ray.dir * 4.0f;
        }
        hovered3DJackDstId_ = 0;
        size_t hitIdx = 0;
        float hitDist = 0.0f;
        if (pbrRenderer_.pickObjectRay(lastPacket_, nx, topNormY, hitIdx, hitDist) && hitIdx < lastPacketObjNodeIds_.size()) {
            const uint64_t cand = lastPacketObjNodeIds_[hitIdx];
            if (cand != 0 && cand != dragging3DJackSrcId_) {
                if (const auto itD = jackWorldInfos_.find(cand); itD != jackWorldInfos_.end()) {
                    if (itD->second.isOutput != dragging3DJackSrcIsOutput_ && itD->second.signalKind == dragging3DJackSignalKind_)
                        hovered3DJackDstId_ = cand;
                }
            }
        }
        if (hovered3DJackDstId_ == 0) {
            float bestD = 0.38f;
            for (const auto& [jid, info] : jackWorldInfos_) {
                if (jid == dragging3DJackSrcId_) continue;
                if (info.isOutput == dragging3DJackSrcIsOutput_ || info.signalKind != dragging3DJackSignalKind_) continue;
                const float d = pointToRayDistance(info.worldPos, ray);
                if (d < bestD) {
                    bestD = d;
                    hovered3DJackDstId_ = jid;
                }
            }
        }
        return true;
    }
    if (editObjectsMode_ && selected3DNodeId_ != 0) {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        if (editTool_ == EditObjectTool::Scale) {
            const float cur = readParam(*doc.findNode(selected3DNodeId_), "scale", editStartScale_);
            const float next = std::clamp(cur * std::max(0.2f, 1.0f + (delta.x - delta.y) * 0.006f * fine), 0.05f, 20.0f);
            doc.setNodeParam(selected3DNodeId_, "scale", next, false);
        } else if (editTool_ == EditObjectTool::RotateX || editTool_ == EditObjectTool::RotateY || editTool_ == EditObjectTool::RotateZ) {
            const char* pName = (editTool_ == EditObjectTool::RotateX) ? "rotX" : ((editTool_ == EditObjectTool::RotateZ) ? "rotZ" : "rotY");
            const float cur = readParam(*doc.findNode(selected3DNodeId_), pName, 0.0f);
            doc.setNodeParam(selected3DNodeId_, pName, cur + delta.x * 0.8f * fine, false);
        } else {
            const auto* n = doc.findNode(selected3DNodeId_);
            const float cx = (n ? readParam(*n, "x", editStartPos_.x) : editStartPos_.x) + delta.x * 0.02f * fine;
            const float cy = (n ? readParam(*n, "y", editStartPos_.y) : editStartPos_.y) - delta.y * 0.02f * fine;
            doc.setNodeParam(selected3DNodeId_, "x", cx, false);
            doc.setNodeParam(selected3DNodeId_, "y", cy, false);
        }
        return true;
    }

    if (capturedScriptNodeId_ != 0 && capturedScriptElemId_ != 0) {
        (void)forwardCapturedPointerToScript(
            proc, capturedScriptNodeId_, capturedScriptCanvasIdx_, capturedScriptElemId_,
            lastDragPt_, lastViewportBounds_, "pointerUp");
        capturedScriptNodeId_ = 0;
        capturedScriptElemId_ = 0;
    }

    if (grabbedBodyId_ != 0) {
        proc.physicsWorld().applyImpulse(grabbedBodyId_, {delta.x * 0.12f, -delta.y * 0.12f, 0.0f});
        return true;
    }

    if (orbitingCamera_) {
        if (shiftDown) {
            camTarget_.x -= delta.x * 0.015f;
            camTarget_.y += delta.y * 0.015f;
        } else {
            camYawDeg_ -= delta.x * 0.45f;
            camPitchDeg_ = std::clamp(camPitchDeg_ + delta.y * 0.4f, -85.0f, 85.0f);
        }
        return true;
    }
    return false;
}

void LiveSceneRuntime::handleMouseUp(PlugitAudioProcessor& proc, bool cancelEscape)
{
    proc.spatialAudioEngine().inputBank()->setMouseState(
        proc.spatialAudioEngine().inputBank()->mouseX(),
        proc.spatialAudioEngine().inputBank()->mouseY(), false, 0.0f);
    zones_.onMouseUp(cancelEscape);
    zones_.publishToBank(*proc.spatialAudioEngine().inputBank());

    if (activeControlNodeId_ != 0) {
        if (activeControlKind_ == SceneControlKind::Button) {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            proc.patchDocument().setNodeParam(activeControlNodeId_, "value", 0.0f, false);
        }
        activeControlNodeId_ = 0;
    }

    if (cancelEscape && editDragActive_ && selected3DNodeId_ != 0) {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.setNodeParam(selected3DNodeId_, "x", editStartPos_.x, false);
        doc.setNodeParam(selected3DNodeId_, "y", editStartPos_.y, false);
        doc.setNodeParam(selected3DNodeId_, "z", editStartPos_.z, false);
        doc.setNodeParam(selected3DNodeId_, "rotX", editStartRot_.x, false);
        doc.setNodeParam(selected3DNodeId_, "rotY", editStartRot_.y, false);
        doc.setNodeParam(selected3DNodeId_, "rotZ", editStartRot_.z, false);
        doc.setNodeParam(selected3DNodeId_, "scale", editStartScale_, false);
    }
    editDragActive_ = false;

    if (capturedScriptNodeId_ != 0 && capturedScriptElemId_ != 0) {
        (void)forwardCapturedPointerToScript(
            proc, capturedScriptNodeId_, capturedScriptCanvasIdx_, capturedScriptElemId_,
            lastDragPt_, lastViewportBounds_, "pointerUp");
        capturedScriptNodeId_ = 0;
        capturedScriptElemId_ = 0;
    }

    if (active3DControlNodeId_ != 0) {
        if (active3DControlKind_ == Control3DKind::Button) {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            proc.patchDocument().setNodeParam(active3DControlNodeId_, "value", 0.0f, false);
        }
        active3DControlNodeId_ = 0;
    }

    if (dragging3DJackSrcId_ != 0) {
        bool needRecompile = false;
        if (!cancelEscape && hovered3DJackDstId_ != 0 && hovered3DJackDstId_ != dragging3DJackSrcId_) {
            const uint64_t outId = dragging3DJackSrcIsOutput_ ? dragging3DJackSrcId_ : hovered3DJackDstId_;
            const uint64_t inId  = dragging3DJackSrcIsOutput_ ? hovered3DJackDstId_ : dragging3DJackSrcId_;
            const bool isCv = (dragging3DJackSignalKind_ == 1u);
            const core::SignalType sigType = isCv ? core::SignalType::CV : core::SignalType::Audio;
            const uint32_t srcPort = isCv ? 2u : 1u; // scene3d.jack: out 1=signalOut(Audio), 2=cvOut(CV)
            const uint32_t dstPort = isCv ? 1u : 0u; // scene3d.jack: in  0=signalIn(Audio),  1=cvIn(CV)
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            bool exists = false;
            for (const auto& c : doc.cables()) {
                if (c.signalType == sigType && c.srcNodeId == outId && c.srcPort == srcPort
                    && c.dstNodeId == inId && c.dstPort == dstPort)
                {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                doc.commitHistoryCheckpoint("Patch 3D Cable");
                doc.addCable(sigType, outId, srcPort, inId, dstPort, false);
                needRecompile = true;
            }
        }
        dragging3DJackSrcId_ = 0;
        hovered3DJackDstId_ = 0;
        dragging3DJackMovingCableId_ = 0;
        if (needRecompile)
            proc.recompileGraph();
    }

    if (grabbedBodyId_ != 0) {
        const float velLen = std::hypot(lastDragVel_.x, lastDragVel_.y);
        proc.physicsWorld().flickBody(grabbedBodyId_, {lastDragVel_.x * 0.45f, -lastDragVel_.y * 0.45f, -velLen * 0.2f});
        grabbedBodyId_ = 0;
    }
    orbitingCamera_ = false;
}

bool LiveSceneRuntime::handleMouseDoubleClick(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds)
{
    if (zones_.onMouseDoubleClick(localPt, bounds))
        return true;
    if (!editObjectsMode_ && !lastPacket_.objects.empty() && bounds.contains(localPt)) {
        const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
        const float topNormY = (localPt.y - bounds.getY()) / std::max(1.0f, bounds.getHeight());
        size_t hitIdx = 0;
        float hitDist = 0.0f;
        if (pbrRenderer_.pickObjectRay(lastPacket_, nx, topNormY, hitIdx, hitDist) && hitIdx < lastPacketObjNodeIds_.size()) {
            const uint64_t pickedId = lastPacketObjNodeIds_[hitIdx];
            if (pickedId != 0) {
                std::lock_guard<std::mutex> lock(proc.modelMutex());
                auto& doc = proc.patchDocument();
                if (const auto* n = doc.findNode(pickedId); n && n->typeId == "scene3d.control") {
                    const auto kind = static_cast<Control3DKind>(std::clamp(static_cast<int>(std::round(readParam(*n, "kind", 0.0f))), 0, 3));
                    const float defVal = (kind == Control3DKind::Knob || kind == Control3DKind::Slider) ? 0.5f : 0.0f;
                    doc.commitHistoryCheckpoint("Reset 3D Control");
                    doc.setNodeParam(pickedId, "value", defVal, false);
                    return true;
                }
            }
        }
    }
    return false;
}

bool LiveSceneRuntime::handleMouseWheel(PlugitAudioProcessor& proc, juce::Point<float> localPt, juce::Rectangle<float> bounds, float wheelDeltaY, bool shiftDown)
{
    if (zones_.onMouseWheel(localPt, bounds, wheelDeltaY, shiftDown))
        return true;
    if (forwardPointerToScripts(proc, activeScriptNodeIds_, localPt, bounds, "wheel", wheelDeltaY))
        return true;
    if (has3DContent_ && bounds.contains(localPt)) {
        if (!editObjectsMode_ && !lastPacket_.objects.empty()) {
            const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
            const float topNormY = (localPt.y - bounds.getY()) / std::max(1.0f, bounds.getHeight());
            size_t hitIdx = 0;
            float hitDist = 0.0f;
            if (pbrRenderer_.pickObjectRay(lastPacket_, nx, topNormY, hitIdx, hitDist) && hitIdx < lastPacketObjNodeIds_.size()) {
                const uint64_t pickedId = lastPacketObjNodeIds_[hitIdx];
                if (pickedId != 0) {
                    std::lock_guard<std::mutex> lock(proc.modelMutex());
                    auto& doc = proc.patchDocument();
                    if (const auto* n = doc.findNode(pickedId); n && n->typeId == "scene3d.control") {
                        const auto kind = static_cast<Control3DKind>(std::clamp(static_cast<int>(std::round(readParam(*n, "kind", 0.0f))), 0, 3));
                        if (kind == Control3DKind::Knob || kind == Control3DKind::Slider) {
                            const float cur = readParam(*n, "value", 0.5f);
                            const float step = (wheelDeltaY > 0.0f ? 0.04f : -0.04f) * (shiftDown ? 0.25f : 1.0f);
                            doc.setNodeParam(pickedId, "value", std::clamp(cur + step, 0.0f, 1.0f), false);
                            return true;
                        }
                    }
                }
            }
        }
        camDistance_ = std::clamp(camDistance_ * (wheelDeltaY > 0.0f ? 0.9f : 1.1f), 0.5f, 80.0f);
        proc.spatialAudioEngine().inputBank()->setMouseState(
            proc.spatialAudioEngine().inputBank()->mouseX(),
            proc.spatialAudioEngine().inputBank()->mouseY(), false, wheelDeltaY);
        return true;
    }
    return false;
}

std::string LiveSceneRuntime::getActiveShaderCode() const
{
    std::lock_guard<std::mutex> lock(shaderCodeMutex_);
    return activeShaderCode_;
}

bool LiveSceneRuntime::handleKeyEvent(PlugitAudioProcessor& proc, int keyCode, bool isDown)
{
    if (isDown) {
        for (const auto& c : renderer2d_.lastControlRects()) {
            if (c.kind != SceneControlKind::GameMenu) continue;
            if (activeGameMenuNodeId_ != c.nodeId || activeGameMenuSpec_ != c.menuSpec || gameMenuItems_.empty()) {
                gameMenuItems_ = LiveScene2DRenderer::parseGameMenuSpec(c.menuSpec);
                activeGameMenuNodeId_ = c.nodeId;
                activeGameMenuSpec_ = c.menuSpec;
            }
            bool activated = false;
            if (GameRuntimeSession::handleGameMenuKey(keyCode, gameMenuItems_, gameMenuSelectedIdx_, activated)) {
                std::lock_guard<std::mutex> lock(proc.modelMutex());
                const float v = (activated && !gameMenuItems_.empty())
                    ? gameMenuItems_[static_cast<size_t>(gameMenuSelectedIdx_)].currentVal
                    : static_cast<float>(gameMenuSelectedIdx_);
                proc.patchDocument().setNodeParam(c.nodeId, "value", v, false);
                return true;
            }
            break;
        }
    }

    if (editObjectsMode_ && isDown) {
        if (keyCode == 'W' || keyCode == 'w') { editTool_ = EditObjectTool::Move; return true; }
        if (keyCode == 'E' || keyCode == 'e') { editTool_ = EditObjectTool::RotateY; return true; }
        if (keyCode == 'R' || keyCode == 'r') { editTool_ = EditObjectTool::Scale; return true; }
    }

    int mapped = -1;
    if (keyCode >= 0 && keyCode < 256) mapped = keyCode;
    else if (keyCode == juce::KeyPress::leftKey) mapped = 0x81;
    else if (keyCode == juce::KeyPress::rightKey) mapped = 0x82;
    else if (keyCode == juce::KeyPress::upKey) mapped = 0x83;
    else if (keyCode == juce::KeyPress::downKey) mapped = 0x84;

    if (mapped >= 0) {
        const uint8_t kc = static_cast<uint8_t>(mapped);
        proc.spatialAudioEngine().inputBank()->setKeyDown(kc, isDown);
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (uint64_t sid : activeScriptNodeIds_) {
            if (const auto* n = proc.patchDocument().findNode(sid)) {
                if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n->processor.get())) {
                    if (auto* w = sn->asScriptWorker(); w != nullptr && !w->isBusy()) {
                        w->engine().setKeyDown(kc, isDown);
                        (void)w->engine().dispatchInputEvent(isDown ? "keyDown" : "keyUp", mapped, 0.0f, 0.0f, isDown);
                    }
                }
            }
        }
    }
    return hasLiveContent_;
}

} // namespace plugit::runtime
