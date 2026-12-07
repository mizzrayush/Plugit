#include "plugit/core/scene/MeshGeometry.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <unordered_map>

namespace plugit::core::scene {

namespace {

uint32_t readU32Le(const uint8_t* p) noexcept
{
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8u)
         | (static_cast<uint32_t>(p[2]) << 16u)
         | (static_cast<uint32_t>(p[3]) << 24u);
}

uint16_t readU16Le(const uint8_t* p) noexcept
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u);
}

float readF32Le(const uint8_t* p) noexcept
{
    float f = 0.0f;
    const uint32_t bits = readU32Le(p);
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

std::vector<uint8_t> decodeBase64(std::string_view input)
{
    static constexpr int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((input.size() * 3) / 4);
    uint32_t val = 0;
    int valb = -8;
    for (unsigned char c : input) {
        if (c == '=') break;
        const int8_t d = kDec[c];
        if (d < 0) continue;
        val = (val << 6) + static_cast<uint32_t>(d);
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFFu));
            valb -= 8;
        }
    }
    return out;
}

Vec3 quatToEulerDeg(float qx, float qy, float qz, float qw) noexcept
{
    const float sinrCosp = 2.0f * (qw * qx + qy * qz);
    const float cosrCosp = 1.0f - 2.0f * (qx * qx + qy * qy);
    const float sinp = std::clamp(2.0f * (qw * qy - qz * qx), -1.0f, 1.0f);
    const float sinyCosp = 2.0f * (qw * qz + qx * qy);
    const float cosyCosp = 1.0f - 2.0f * (qy * qy + qz * qz);
    const float radToDeg = 180.0f / kPiF;
    return {
        std::atan2(sinrCosp, cosrCosp) * radToDeg,
        std::asin(sinp) * radToDeg,
        std::atan2(sinyCosp, cosyCosp) * radToDeg
    };
}

Transform3D extractNodeTrs(const nlohmann::json& node)
{
    Transform3D tr{};
    if (node.contains("translation") && node["translation"].size() >= 3) {
        tr.position = {
            node["translation"][0].get<float>(),
            node["translation"][1].get<float>(),
            node["translation"][2].get<float>()
        };
    }
    if (node.contains("rotation") && node["rotation"].size() >= 4) {
        tr.rotationDeg = quatToEulerDeg(
            node["rotation"][0].get<float>(), node["rotation"][1].get<float>(),
            node["rotation"][2].get<float>(), node["rotation"][3].get<float>());
    }
    if (node.contains("scale") && node["scale"].size() >= 3) {
        tr.scale = {
            node["scale"][0].get<float>(),
            node["scale"][1].get<float>(),
            node["scale"][2].get<float>()
        };
    }
    return tr;
}

Mat4 mat4FromGltfNode(const nlohmann::json& node)
{
    if (node.contains("matrix") && node["matrix"].is_array() && node["matrix"].size() >= 16) {
        Mat4 m{};
        for (size_t k = 0; k < 16; ++k)
            m.m[k] = node["matrix"][k].get<float>();
        return m;
    }
    Vec3 pos{0.0f, 0.0f, 0.0f};
    if (node.contains("translation") && node["translation"].size() >= 3) {
        pos = {
            node["translation"][0].get<float>(),
            node["translation"][1].get<float>(),
            node["translation"][2].get<float>()
        };
    }
    Quat q{0.0f, 0.0f, 0.0f, 1.0f};
    if (node.contains("rotation") && node["rotation"].size() >= 4) {
        q = {
            node["rotation"][0].get<float>(), node["rotation"][1].get<float>(),
            node["rotation"][2].get<float>(), node["rotation"][3].get<float>()
        };
    }
    Vec3 scl{1.0f, 1.0f, 1.0f};
    if (node.contains("scale") && node["scale"].size() >= 3) {
        scl = {
            node["scale"][0].get<float>(),
            node["scale"][1].get<float>(),
            node["scale"][2].get<float>()
        };
    }
    return Mat4::fromPosQuatScale(pos, q, scl);
}

Vec3 transformDir(const Mat4& m, Vec3 v) noexcept
{
    const Vec3 out{
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z
    };
    const float len = std::sqrt(out.x * out.x + out.y * out.y + out.z * out.z);
    return (len > 1.0e-6f) ? Vec3{out.x / len, out.y / len, out.z / len} : Vec3{0.0f, 1.0f, 0.0f};
}

struct GltfBufferSpan {
    const uint8_t* ptr = nullptr;
    size_t count = 0;
    size_t stride = 0;
    int componentType = 5126;
};

GltfBufferSpan resolveAccessor(
    const nlohmann::json& j,
    int accessorIdx,
    const std::vector<std::vector<uint8_t>>& buffers)
{
    GltfBufferSpan sp{};
    if (!j.contains("accessors") || !j.contains("bufferViews")) return sp;
    if (accessorIdx < 0 || accessorIdx >= static_cast<int>(j["accessors"].size())) return sp;
    const auto& acc = j["accessors"][static_cast<size_t>(accessorIdx)];
    const int bvIdx = acc.value("bufferView", -1);
    if (bvIdx < 0 || bvIdx >= static_cast<int>(j["bufferViews"].size())) return sp;
    const auto& bv = j["bufferViews"][static_cast<size_t>(bvIdx)];
    const int bufIdx = bv.value("buffer", 0);
    if (bufIdx < 0 || bufIdx >= static_cast<int>(buffers.size())) return sp;
    const auto& bin = buffers[static_cast<size_t>(bufIdx)];
    const size_t offset = bv.value("byteOffset", size_t{0}) + acc.value("byteOffset", size_t{0});
    if (offset >= bin.size()) return sp;
    sp.ptr = bin.data() + offset;
    sp.count = acc.value("count", size_t{0});
    sp.componentType = acc.value("componentType", 5126);
    const std::string t = acc.value("type", "SCALAR");
    size_t elemSize = (sp.componentType == 5123 || sp.componentType == 5122) ? 2u : (sp.componentType == 5121 ? 1u : 4u);
    size_t comps = 1;
    if (t == "VEC2") comps = 2;
    else if (t == "VEC3") comps = 3;
    else if (t == "VEC4") comps = 4;
    else if (t == "MAT4") comps = 16;
    sp.stride = std::max(elemSize * comps, bv.value("byteStride", size_t{0}));
    const size_t avail = (bin.size() - offset) / std::max<size_t>(1, sp.stride);
    sp.count = std::min(sp.count, avail);
    return sp;
}

MeshData parseGltfDocument(const nlohmann::json& j, const std::vector<std::vector<uint8_t>>& buffers)
{
    MeshData mesh;
    if (j.contains("materials") && j["materials"].is_array() && !j["materials"].empty()) {
        const auto& mat0 = j["materials"][0];
        if (mat0.contains("pbrMetallicRoughness")) {
            const auto& pbr = mat0["pbrMetallicRoughness"];
            if (pbr.contains("baseColorFactor") && pbr["baseColorFactor"].size() >= 4) {
                mesh.defaultMaterial.albedo = {
                    pbr["baseColorFactor"][0].get<float>(),
                    pbr["baseColorFactor"][1].get<float>(),
                    pbr["baseColorFactor"][2].get<float>(),
                    pbr["baseColorFactor"][3].get<float>(),
                };
            }
            mesh.defaultMaterial.metallic = pbr.value("metallicFactor", 0.5f);
            mesh.defaultMaterial.roughness = pbr.value("roughnessFactor", 0.5f);
            if (pbr.contains("baseColorTexture") && pbr["baseColorTexture"].is_object()) {
                const int texIdx = pbr["baseColorTexture"].value("index", -1);
                if (texIdx >= 0 && j.contains("textures") && j["textures"].is_array()
                    && static_cast<size_t>(texIdx) < j["textures"].size())
                {
                    const int imgIdx = j["textures"][static_cast<size_t>(texIdx)].value("source", -1);
                    if (imgIdx >= 0 && j.contains("images") && j["images"].is_array()
                        && static_cast<size_t>(imgIdx) < j["images"].size())
                    {
                        const auto& img = j["images"][static_cast<size_t>(imgIdx)];
                        if (img.contains("uri") && img["uri"].is_string())
                            mesh.defaultMaterial.albedoTexPath = img["uri"].get<std::string>();
                    }
                }
            }
        }
        if (mat0.contains("emissiveFactor") && mat0["emissiveFactor"].is_array() && mat0["emissiveFactor"].size() >= 3) {
            const float er = mat0["emissiveFactor"][0].get<float>();
            const float eg = mat0["emissiveFactor"][1].get<float>();
            const float eb = mat0["emissiveFactor"][2].get<float>();
            mesh.defaultMaterial.emission = {er, eg, eb, 1.0f};
            if (er > 0.0f || eg > 0.0f || eb > 0.0f)
                mesh.defaultMaterial.emissionIntensity = 1.0f;
        }
    }

    const size_t nodeCount = (j.contains("nodes") && j["nodes"].is_array()) ? j["nodes"].size() : 0u;
    std::vector<int> nodeParents(nodeCount, -1);
    std::vector<Mat4> nodeLocal(nodeCount, Mat4::identity());
    std::vector<Mat4> nodeWorld(nodeCount, Mat4::identity());
    std::vector<uint8_t> nodeState(nodeCount, 0);

    for (size_t ni = 0; ni < nodeCount; ++ni) {
        const auto& node = j["nodes"][ni];
        nodeLocal[ni] = mat4FromGltfNode(node);
        if (node.contains("children") && node["children"].is_array()) {
            for (const auto& ch : node["children"]) {
                const int ci = ch.get<int>();
                if (ci >= 0 && ci < static_cast<int>(nodeCount) && ci != static_cast<int>(ni))
                    nodeParents[static_cast<size_t>(ci)] = static_cast<int>(ni);
            }
        }
    }

    std::function<Mat4(size_t)> evalNodeWorld = [&](size_t ni) -> Mat4 {
        if (nodeState[ni] == 2) return nodeWorld[ni];
        if (nodeState[ni] == 1) return nodeLocal[ni];
        nodeState[ni] = 1;
        const int p = nodeParents[ni];
        nodeWorld[ni] = (p >= 0) ? Mat4::multiply(evalNodeWorld(static_cast<size_t>(p)), nodeLocal[ni]) : nodeLocal[ni];
        nodeState[ni] = 2;
        return nodeWorld[ni];
    };

    struct MeshInstance {
        int meshIdx = -1;
        Mat4 world = Mat4::identity();
        bool applyWorld = false;
    };
    std::vector<MeshInstance> meshInstances;
    for (size_t ni = 0; ni < nodeCount; ++ni) {
        const auto& node = j["nodes"][ni];
        if (node.contains("mesh") && node["mesh"].is_number_integer()) {
            const bool isSkinned = node.contains("skin");
            meshInstances.push_back({node["mesh"].get<int>(), evalNodeWorld(ni), !isSkinned});
        }
    }
    if (meshInstances.empty() && j.contains("meshes") && j["meshes"].is_array()) {
        for (size_t mi = 0; mi < j["meshes"].size(); ++mi)
            meshInstances.push_back({static_cast<int>(mi), Mat4::identity(), false});
    }

    bool missingNormals = false;
    if (j.contains("meshes") && j["meshes"].is_array()) {
        for (const auto& inst : meshInstances) {
            if (inst.meshIdx < 0 || inst.meshIdx >= static_cast<int>(j["meshes"].size())) continue;
            const auto& gMesh = j["meshes"][static_cast<size_t>(inst.meshIdx)];
            if (!gMesh.contains("primitives") || !gMesh["primitives"].is_array()) continue;
            for (const auto& pr : gMesh["primitives"]) {
                if (!pr.contains("attributes")) continue;
                const auto& attrs = pr["attributes"];
                const auto posSp = resolveAccessor(j, attrs.value("POSITION", -1), buffers);
                if (posSp.count == 0) continue;
                const auto nrmSp = resolveAccessor(j, attrs.value("NORMAL", -1), buffers);
                const auto uvSp  = resolveAccessor(j, attrs.value("TEXCOORD_0", -1), buffers);
                const auto jntSp = resolveAccessor(j, attrs.value("JOINTS_0", -1), buffers);
                const auto wgtSp = resolveAccessor(j, attrs.value("WEIGHTS_0", -1), buffers);
                if (nrmSp.count == 0) missingNormals = true;

                const uint32_t baseVertex = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.resize(baseVertex + posSp.count);
                for (size_t i = 0; i < posSp.count; ++i) {
                    auto& dst = mesh.vertices[baseVertex + i];
                    const uint8_t* pp = posSp.ptr + i * posSp.stride;
                    Vec3 p{readF32Le(pp), readF32Le(pp + 4), readF32Le(pp + 8)};
                    dst.pos = inst.applyWorld ? inst.world.transformPoint(p) : p;
                    if (i < nrmSp.count) {
                        const uint8_t* np = nrmSp.ptr + i * nrmSp.stride;
                        Vec3 n{readF32Le(np), readF32Le(np + 4), readF32Le(np + 8)};
                        dst.normal = inst.applyWorld ? transformDir(inst.world, n) : n;
                    }
                    if (i < uvSp.count) {
                        const uint8_t* up = uvSp.ptr + i * uvSp.stride;
                        dst.uv = {readF32Le(up), readF32Le(up + 4)};
                    }
                    if (i < jntSp.count) {
                        const uint8_t* jp = jntSp.ptr + i * jntSp.stride;
                        if (jntSp.componentType == 5121) {
                            dst.boneIndices = {jp[0], jp[1], jp[2], jp[3]};
                        } else {
                            dst.boneIndices = {readU16Le(jp), readU16Le(jp + 2), readU16Le(jp + 4), readU16Le(jp + 6)};
                        }
                    }
                    if (i < wgtSp.count) {
                        const uint8_t* wp = wgtSp.ptr + i * wgtSp.stride;
                        dst.boneWeights = {readF32Le(wp), readF32Le(wp + 4), readF32Le(wp + 8), readF32Le(wp + 12)};
                    }
                }

                if (pr.contains("indices")) {
                    const auto idxSp = resolveAccessor(j, pr["indices"].get<int>(), buffers);
                    mesh.indices.reserve(mesh.indices.size() + idxSp.count);
                    for (size_t i = 0; i < idxSp.count; ++i) {
                        const uint8_t* ip = idxSp.ptr + i * idxSp.stride;
                        uint32_t idx = 0;
                        if (idxSp.componentType == 5123) idx = readU16Le(ip);
                        else if (idxSp.componentType == 5121) idx = *ip;
                        else idx = readU32Le(ip);
                        mesh.indices.push_back(baseVertex + idx);
                    }
                } else {
                    for (uint32_t i = 0; i < static_cast<uint32_t>(posSp.count); ++i)
                        mesh.indices.push_back(baseVertex + i);
                }
            }
        }
    }

    if (missingNormals && !mesh.indices.empty())
        mesh.computeSmoothNormals();

    std::unordered_map<int, uint32_t> nodeToBone;
    if (j.contains("skins") && j["skins"].is_array() && !j["skins"].empty()) {
        const auto& sk = j["skins"][0];
        if (sk.contains("joints") && sk["joints"].is_array()) {
            const auto ibmSp = resolveAccessor(j, sk.value("inverseBindMatrices", -1), buffers);
            const size_t nJ = sk["joints"].size();
            mesh.bones.resize(nJ);
            for (size_t bi = 0; bi < nJ; ++bi) {
                const int nodeIdx = sk["joints"][bi].get<int>();
                nodeToBone[nodeIdx] = static_cast<uint32_t>(bi);
                if (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeCount)) {
                    const auto& bNode = j["nodes"][static_cast<size_t>(nodeIdx)];
                    mesh.bones[bi].name = bNode.value("name", "Bone_" + std::to_string(bi));
                    mesh.bones[bi].bindLocal = extractNodeTrs(bNode);
                } else {
                    mesh.bones[bi].name = "Bone_" + std::to_string(bi);
                }
                mesh.bones[bi].parentIndex = -1;
                if (bi < ibmSp.count) {
                    const uint8_t* mp = ibmSp.ptr + bi * ibmSp.stride;
                    for (size_t k = 0; k < 16; ++k)
                        mesh.bones[bi].inverseBindMatrix.m[k] = readF32Le(mp + k * 4);
                }
            }
            for (size_t bi = 0; bi < nJ; ++bi) {
                const int nodeIdx = sk["joints"][bi].get<int>();
                int p = (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeCount)) ? nodeParents[static_cast<size_t>(nodeIdx)] : -1;
                while (p >= 0) {
                    if (auto it = nodeToBone.find(p); it != nodeToBone.end()) {
                        mesh.bones[bi].parentIndex = static_cast<int32_t>(it->second);
                        break;
                    }
                    p = (p < static_cast<int>(nodeCount)) ? nodeParents[static_cast<size_t>(p)] : -1;
                }
            }
        }
    }

    if (j.contains("animations") && j["animations"].is_array()) {
        for (const auto& anim : j["animations"]) {
            AnimClip clip;
            clip.name = anim.value("name", "Clip");
            float maxTime = 0.0f;

            if (anim.contains("channels") && anim.contains("samplers")
                && anim["channels"].is_array() && anim["samplers"].is_array())
            {
                const auto& samplers = anim["samplers"];
                std::unordered_map<uint32_t, BoneAnimChannel> boneChannels;
                for (const auto& ch : anim["channels"]) {
                    const int samplerIdx = ch.value("sampler", -1);
                    if (samplerIdx < 0 || samplerIdx >= static_cast<int>(samplers.size())) continue;
                    if (!ch.contains("target")) continue;
                    const int targetNode = ch["target"].value("node", -1);
                    const std::string path = ch["target"].value("path", "");

                    uint32_t boneIdx = 0;
                    if (auto it = nodeToBone.find(targetNode); it != nodeToBone.end())
                        boneIdx = it->second;
                    else if (mesh.bones.empty())
                        continue;

                    const auto& samp = samplers[static_cast<size_t>(samplerIdx)];
                    const auto inSp = resolveAccessor(j, samp.value("input", -1), buffers);
                    const auto outSp = resolveAccessor(j, samp.value("output", -1), buffers);
                    const size_t keyCount = std::min(inSp.count, outSp.count);
                    if (keyCount == 0) continue;

                    auto& bch = boneChannels[boneIdx];
                    bch.boneIndex = boneIdx;
                    if (bch.keys.size() < keyCount)
                        bch.keys.resize(keyCount);
                    for (size_t k = 0; k < keyCount; ++k) {
                        const float t = readF32Le(inSp.ptr + k * inSp.stride);
                        maxTime = std::max(maxTime, t);
                        bch.keys[k].timeSec = t;
                        const uint8_t* op = outSp.ptr + k * outSp.stride;
                        if (path == "translation" && outSp.stride >= 12) {
                            bch.keys[k].translation = {readF32Le(op), readF32Le(op + 4), readF32Le(op + 8)};
                        } else if (path == "scale" && outSp.stride >= 12) {
                            bch.keys[k].scale = {readF32Le(op), readF32Le(op + 4), readF32Le(op + 8)};
                        } else if (path == "rotation" && outSp.stride >= 16) {
                            bch.keys[k].rotationDeg = quatToEulerDeg(
                                readF32Le(op), readF32Le(op + 4), readF32Le(op + 8), readF32Le(op + 12));
                        }
                    }
                }
                for (auto& [bi, bch] : boneChannels) {
                    (void)bi;
                    clip.channels.push_back(std::move(bch));
                }
            }

            clip.durationSec = std::max(anim.value("duration", 0.0f), std::max(0.01f, maxTime));
            mesh.clips.push_back(std::move(clip));
        }
    }

    mesh.computeBounds();
    mesh.valid = !mesh.vertices.empty() && !mesh.indices.empty();
    return mesh;
}

} // namespace

MeshData MeshGenerator::loadObjFromString(std::string_view objText)
{
    MeshData mesh;
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;

    std::istringstream iss{std::string(objText)};
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string op;
        ls >> op;
        if (op == "v") {
            Vec3 p; ls >> p.x >> p.y >> p.z;
            positions.push_back(p);
        } else if (op == "vt") {
            Vec2 t; ls >> t.x >> t.y;
            uvs.push_back(t);
        } else if (op == "vn") {
            Vec3 n; ls >> n.x >> n.y >> n.z;
            normals.push_back(n);
        } else if (op == "f") {
            std::vector<uint32_t> faceIdx;
            std::string tok;
            while (ls >> tok) {
                int vi = 0, vti = 0, vni = 0;
                const size_t s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vi = std::stoi(tok);
                } else {
                    vi = std::stoi(tok.substr(0, s1));
                    const size_t s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        if (s1 + 1 < tok.size()) vti = std::stoi(tok.substr(s1 + 1));
                    } else {
                        if (s2 > s1 + 1) vti = std::stoi(tok.substr(s1 + 1, s2 - s1 - 1));
                        if (s2 + 1 < tok.size()) vni = std::stoi(tok.substr(s2 + 1));
                    }
                }
                auto resolveIdx = [](int idx, size_t sz) -> size_t {
                    if (idx > 0) return static_cast<size_t>(idx - 1);
                    if (idx < 0 && static_cast<size_t>(-idx) <= sz) return sz - static_cast<size_t>(-idx);
                    return sz;
                };
                const size_t pIdx = resolveIdx(vi, positions.size());
                if (pIdx >= positions.size()) continue;
                MeshVertex mv{};
                mv.pos = positions[pIdx];
                if (vti != 0) {
                    const size_t ti = resolveIdx(vti, uvs.size());
                    if (ti < uvs.size()) mv.uv = uvs[ti];
                }
                if (vni != 0) {
                    const size_t ni = resolveIdx(vni, normals.size());
                    if (ni < normals.size()) mv.normal = normals[ni];
                }
                faceIdx.push_back(static_cast<uint32_t>(mesh.vertices.size()));
                mesh.vertices.push_back(mv);
            }
            for (size_t k = 1; k + 1 < faceIdx.size(); ++k) {
                mesh.indices.push_back(faceIdx[0]);
                mesh.indices.push_back(faceIdx[k]);
                mesh.indices.push_back(faceIdx[k + 1]);
            }
        }
    }

    if (normals.empty())
        mesh.computeSmoothNormals();
    mesh.computeBounds();
    mesh.valid = !mesh.vertices.empty() && !mesh.indices.empty();
    if (!mesh.valid) mesh.diagnostic = "Empty or invalid OBJ geometry";
    return mesh;
}

MeshData MeshGenerator::loadObjFromFile(const std::string& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        MeshData m; m.diagnostic = "Unable to open OBJ file: " + path; return m;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return loadObjFromString(ss.str());
}

MeshData MeshGenerator::loadGlbFromBytes(std::span<const uint8_t> glbBytes)
{
    MeshData mesh;
    if (glbBytes.size() < 20) {
        mesh.diagnostic = "GLB header too short";
        return mesh;
    }
    const uint32_t magic = readU32Le(glbBytes.data());
    if (magic != 0x46546C67u) { // "glTF"
        mesh.diagnostic = "Invalid GLB magic";
        return mesh;
    }

    size_t offset = 12;
    std::string jsonChunk;
    std::span<const uint8_t> binChunk;
    while (offset + 8 <= glbBytes.size()) {
        const uint32_t chunkLen = readU32Le(glbBytes.data() + offset);
        const uint32_t chunkType = readU32Le(glbBytes.data() + offset + 4);
        offset += 8;
        if (offset + chunkLen > glbBytes.size()) break;
        if (chunkType == 0x4E4F534Au) { // "JSON"
            jsonChunk.assign(reinterpret_cast<const char*>(glbBytes.data() + offset), chunkLen);
        } else if (chunkType == 0x004E4942u) { // "BIN\0"
            binChunk = glbBytes.subspan(offset, chunkLen);
        }
        offset += chunkLen;
    }

    if (jsonChunk.empty()) {
        mesh.diagnostic = "Missing JSON chunk in GLB";
        return mesh;
    }

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(jsonChunk);
    } catch (...) {
        mesh.diagnostic = "Failed to parse glTF JSON chunk";
        return mesh;
    }

    std::vector<std::vector<uint8_t>> buffers;
    buffers.emplace_back(binChunk.begin(), binChunk.end());
    return parseGltfDocument(j, buffers);
}

MeshData MeshGenerator::loadGltfFromFile(const std::string& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        MeshData m; m.diagnostic = "Unable to open glTF/GLB file: " + path; return m;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (bytes.size() >= 4 && readU32Le(bytes.data()) == 0x46546C67u)
        return loadGlbFromBytes(bytes);

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(bytes.begin(), bytes.end());
    } catch (...) {
        MeshData m; m.diagnostic = "Failed to parse ASCII glTF JSON: " + path; return m;
    }

    const std::filesystem::path baseDir = std::filesystem::path(path).parent_path();
    std::vector<std::vector<uint8_t>> buffers;
    if (j.contains("buffers") && j["buffers"].is_array()) {
        for (const auto& b : j["buffers"]) {
            std::vector<uint8_t> bufData;
            const std::string uri = b.value("uri", "");
            if (uri.rfind("data:", 0) == 0) {
                const size_t b64Pos = uri.find(";base64,");
                if (b64Pos != std::string::npos)
                    bufData = decodeBase64(std::string_view(uri).substr(b64Pos + 8));
            } else if (!uri.empty()) {
                std::ifstream bfs(baseDir / uri, std::ios::binary);
                if (bfs)
                    bufData.assign((std::istreambuf_iterator<char>(bfs)), std::istreambuf_iterator<char>());
            }
            buffers.push_back(std::move(bufData));
        }
    }
    return parseGltfDocument(j, buffers);
}

} // namespace plugit::core::scene
