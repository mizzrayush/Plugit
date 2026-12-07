#include "plugit/nodes/SceneNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>

namespace plugit::nodes {

namespace {

inline void emitSurfaceToken(core::PortView& dst, double token) noexcept
{
    if (dst.dataCount != nullptr && !dst.dataEvents.empty()) {
        dst.dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Float, token, 0u};
        *dst.dataCount = 1;
    }
}

class ComposableSurfaceNode final : public SceneGraphNodeBase {
public:
    ComposableSurfaceNode(std::string typeId, core::scene::SurfaceOpKind kind)
        : typeId_(std::move(typeId)), kind_(kind)
    {
        prog_.opCount = 2;
        prog_.ops[0] = core::scene::SurfaceOp{core::scene::SurfaceOpKind::Coords};
        prog_.ops[1] = core::scene::SurfaceOp{kind, 0, 0, 0, 1.0f, 1.0f, 1.0f, 1.0f};
    }

    const char* getTypeId() const noexcept override { return typeId_.c_str(); }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        if (kind_ == core::scene::SurfaceOpKind::MathAdd || kind_ == core::scene::SurfaceOpKind::Mix) {
            static constexpr core::PortDescriptor kMixPorts[] = {
                {"inA",        core::SignalType::SceneSurface, false},
                {"inB",        core::SignalType::SceneSurface, false},
                {"modCv",      core::SignalType::CV,           false},
                {"surfaceOut", core::SignalType::SceneSurface, true},
            };
            return kMixPorts;
        }
        static constexpr core::PortDescriptor kStdPorts[] = {
            {"surfaceIn",  core::SignalType::SceneSurface, false},
            {"surfaceOut", core::SignalType::SceneSurface, true},
        };
        return kStdPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        if (kind_ == core::scene::SurfaceOpKind::Noise) {
            static constexpr core::ParameterDescriptor kNoiseP[] = {
                {"kernel", "Kernel", 0.0f, 5.0f, 1.0f, 1.0f, "", "Value|FBM|Ridged|VoronoiDist|VoronoiCells|VoronoiEdges", 1.0f},
                {"scale",  "Scale",  0.1f, 32.0f, 3.0f, 0.5f, ""},
            };
            return kNoiseP;
        }
        if (kind_ == core::scene::SurfaceOpKind::Coords) {
            static constexpr core::ParameterDescriptor kCoordP[] = {
                {"space", "Space", 0.0f, 4.0f, 2.0f, 1.0f, "", "UV|Local|World|Normal|View", 1.0f},
            };
            return kCoordP;
        }
        if (kind_ == core::scene::SurfaceOpKind::MathAdd) {
            static constexpr core::ParameterDescriptor kMathP[] = {
                {"paramA", "Param A", 0.0f, 10.0f, 1.0f, 1.0f, ""},
                {"paramB", "Param B", 0.0f, 10.0f, 0.5f, 1.0f, ""},
                {"mode",   "Mode",    0.0f,  8.0f, 0.0f, 1.0f, "", "Add|Multiply|Subtract|Divide|Min|Max|Abs|Invert|Clamp", 1.0f},
            };
            return kMathP;
        }
        static constexpr core::ParameterDescriptor kGenP[] = {
            {"paramA", "Param A", 0.0f, 10.0f, 1.0f, 1.0f, ""},
            {"paramB", "Param B", 0.0f, 10.0f, 0.5f, 1.0f, ""},
        };
        return kGenP;
    }

    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (kind_ == core::scene::SurfaceOpKind::Noise) {
            if (idx == 0) {
                prog_.noiseKind = static_cast<core::scene::SurfaceNoiseKind>(std::clamp(static_cast<int>(v), 0, 5));
                prog_.ops[1].argB = static_cast<uint8_t>(prog_.noiseKind);
            } else if (idx == 1) {
                prog_.ops[1].p0 = std::max(0.05f, v);
            }
        } else if (kind_ == core::scene::SurfaceOpKind::Coords) {
            if (idx == 0) prog_.coordSpace = static_cast<core::scene::SurfaceCoordSpace>(std::clamp(static_cast<int>(v), 0, 4));
        } else if (kind_ == core::scene::SurfaceOpKind::MathAdd && idx == 2) {
            static constexpr std::array<core::scene::SurfaceOpKind, 9> kMathModes = {
                core::scene::SurfaceOpKind::MathAdd,
                core::scene::SurfaceOpKind::MathMul,
                core::scene::SurfaceOpKind::MathSub,
                core::scene::SurfaceOpKind::MathDiv,
                core::scene::SurfaceOpKind::MathMin,
                core::scene::SurfaceOpKind::MathMax,
                core::scene::SurfaceOpKind::MathAbs,
                core::scene::SurfaceOpKind::MathInvert,
                core::scene::SurfaceOpKind::MathClamp
            };
            const int m = std::clamp(static_cast<int>(std::lround(v)), 0, 8);
            prog_.ops[1].kind = kMathModes[static_cast<size_t>(m)];
        } else {
            if (idx == 0) prog_.ops[1].p0 = v;
            else if (idx == 1) prog_.ops[1].p1 = v;
        }
    }
    [[nodiscard]] const core::scene::SurfaceProgramDesc* asSurfaceProgram() const noexcept override { return &prog_; }

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override
    {
        (void)errOut;
        texPath_ = std::string(source);
        if (kind_ == core::scene::SurfaceOpKind::TextureSample) {
            prog_.texturePaths[0] = texPath_;
            prog_.textureCount = texPath_.empty() ? 0u : 1u;
        }
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return texPath_; }

    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitSurfaceToken(outputs[0], 4000.0 + static_cast<double>(kind_));
    }

private:
    std::string typeId_;
    core::scene::SurfaceOpKind kind_;
    core::scene::SurfaceProgramDesc prog_{};
    std::string texPath_;
};

} // namespace

#define PLUGIT_DEFINE_SURFACE_REG(fnName, typeStr, enumVal) \
void fnName(NodeRegistry& registry) { \
    ComposableSurfaceNode proto(typeStr, enumVal); \
    registry.registerNode({typeStr, typeStr, "Scene Surface", \
        std::vector<core::PortDescriptor>(proto.getPorts().begin(), proto.getPorts().end()), \
        std::vector<core::ParameterDescriptor>(proto.getParameters().begin(), proto.getParameters().end())}, \
        []() { return std::make_unique<ComposableSurfaceNode>(typeStr, enumVal); }); \
}

PLUGIT_DEFINE_SURFACE_REG(register_surface_value,   "surface.value",   core::scene::SurfaceOpKind::ConstScalar)
PLUGIT_DEFINE_SURFACE_REG(register_surface_coords,  "surface.coords",  core::scene::SurfaceOpKind::Coords)
PLUGIT_DEFINE_SURFACE_REG(register_surface_mapping, "surface.mapping", core::scene::SurfaceOpKind::Mapping)
PLUGIT_DEFINE_SURFACE_REG(register_surface_texture, "surface.texture", core::scene::SurfaceOpKind::TextureSample)
PLUGIT_DEFINE_SURFACE_REG(register_surface_fresnel, "surface.fresnel", core::scene::SurfaceOpKind::Fresnel)
PLUGIT_DEFINE_SURFACE_REG(register_surface_noise,   "surface.noise",   core::scene::SurfaceOpKind::Noise)
PLUGIT_DEFINE_SURFACE_REG(register_surface_math,    "surface.math",    core::scene::SurfaceOpKind::MathAdd)
PLUGIT_DEFINE_SURFACE_REG(register_surface_mix,     "surface.mix",     core::scene::SurfaceOpKind::Mix)

void registerSceneNodesSurface(NodeRegistry& r)
{
    register_surface_value(r);
    register_surface_coords(r);
    register_surface_mapping(r);
    register_surface_texture(r);
    register_surface_fresnel(r);
    register_surface_noise(r);
    register_surface_math(r);
    register_surface_mix(r);
}

} // namespace plugit::nodes
