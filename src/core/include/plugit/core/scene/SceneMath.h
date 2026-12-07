#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace plugit::core::scene {

inline constexpr float kPiF = 3.14159265358979323846f;
inline constexpr float kTauF = 6.28318530717958647692f;
inline constexpr float kDegToRad = kPiF / 180.0f;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
    constexpr Vec2 operator+(Vec2 r) const noexcept { return {x + r.x, y + r.y}; }
    constexpr Vec2 operator-(Vec2 r) const noexcept { return {x - r.x, y - r.y}; }
    constexpr Vec2 operator*(float s) const noexcept { return {x * s, y * s}; }
    [[nodiscard]] float length() const noexcept { return std::hypot(x, y); }
    [[nodiscard]] Vec2 normalized() const noexcept
    {
        const float l = length();
        return (l > 1.0e-7f) ? Vec2{x / l, y / l} : Vec2{0.0f, 0.0f};
    }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    constexpr Vec3 operator+(Vec3 r) const noexcept { return {x + r.x, y + r.y, z + r.z}; }
    constexpr Vec3 operator-(Vec3 r) const noexcept { return {x - r.x, y - r.y, z - r.z}; }
    constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator*(Vec3 r) const noexcept { return {x * r.x, y * r.y, z * r.z}; }
    [[nodiscard]] static constexpr float dot(Vec3 a, Vec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
    [[nodiscard]] static constexpr Vec3 cross(Vec3 a, Vec3 b) noexcept
    {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    }
    [[nodiscard]] float lengthSq() const noexcept { return dot(*this, *this); }
    [[nodiscard]] float length() const noexcept { return std::sqrt(lengthSq()); }
    [[nodiscard]] Vec3 normalized() const noexcept
    {
        const float l = length();
        return (l > 1.0e-7f) ? Vec3{x / l, y / l, z / l} : Vec3{0.0f, 0.0f, 0.0f};
    }
    [[nodiscard]] static constexpr Vec3 lerp(Vec3 a, Vec3 b, float t) noexcept
    {
        return a + (b - a) * t;
    }
};

struct Vec4 {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f;
};

struct ColorRgba {
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;

    [[nodiscard]] static constexpr ColorRgba fromArgb(uint32_t argb) noexcept
    {
        return {
            static_cast<float>((argb >> 16) & 0xffu) / 255.0f,
            static_cast<float>((argb >> 8) & 0xffu) / 255.0f,
            static_cast<float>(argb & 0xffu) / 255.0f,
            static_cast<float>((argb >> 24) & 0xffu) / 255.0f,
        };
    }

    [[nodiscard]] uint32_t toArgb() const noexcept
    {
        auto q = [](float v) noexcept -> uint32_t {
            return static_cast<uint32_t>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
        };
        return (q(a) << 24) | (q(r) << 16) | (q(g) << 8) | q(b);
    }

    [[nodiscard]] static constexpr ColorRgba lerp(ColorRgba c0, ColorRgba c1, float t) noexcept
    {
        return {
            c0.r + (c1.r - c0.r) * t,
            c0.g + (c1.g - c0.g) * t,
            c0.b + (c1.b - c0.b) * t,
            c0.a + (c1.a - c0.a) * t,
        };
    }
};

struct Quat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;

    [[nodiscard]] static Quat fromEulerDeg(Vec3 eulerDeg) noexcept
    {
        const float hx = eulerDeg.x * kDegToRad * 0.5f;
        const float hy = eulerDeg.y * kDegToRad * 0.5f;
        const float hz = eulerDeg.z * kDegToRad * 0.5f;
        const float cx = std::cos(hx), sx = std::sin(hx);
        const float cy = std::cos(hy), sy = std::sin(hy);
        const float cz = std::cos(hz), sz = std::sin(hz);
        return {
            sx * cy * cz - cx * sy * sz,
            cx * sy * cz + sx * cy * sz,
            cx * cy * sz - sx * sy * cz,
            cx * cy * cz + sx * sy * sz,
        };
    }

    [[nodiscard]] Vec3 rotate(Vec3 v) const noexcept
    {
        const Vec3 u{x, y, z};
        const float s = w;
        const Vec3 uv = Vec3::cross(u, v);
        const Vec3 uuv = Vec3::cross(u, uv);
        return v + (uv * (2.0f * s)) + (uuv * 2.0f);
    }
};

struct Mat4 {
    std::array<float, 16> m{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    [[nodiscard]] static Mat4 identity() noexcept { return Mat4{}; }

    [[nodiscard]] static Mat4 fromPosQuatScale(Vec3 pos, Quat q, Vec3 scale) noexcept
    {
        const Vec3 ax = q.rotate({scale.x, 0.0f, 0.0f});
        const Vec3 ay = q.rotate({0.0f, scale.y, 0.0f});
        const Vec3 az = q.rotate({0.0f, 0.0f, scale.z});
        Mat4 out;
        out.m = {
            ax.x, ax.y, ax.z, 0.0f,
            ay.x, ay.y, ay.z, 0.0f,
            az.x, az.y, az.z, 0.0f,
            pos.x, pos.y, pos.z, 1.0f
        };
        return out;
    }

    [[nodiscard]] static Mat4 fromTrs(Vec3 pos, Vec3 eulerDeg, Vec3 scale) noexcept
    {
        return fromPosQuatScale(pos, Quat::fromEulerDeg(eulerDeg), scale);
    }

    [[nodiscard]] static Mat4 multiply(const Mat4& a, const Mat4& b) noexcept
    {
        Mat4 r;
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k)
                    sum += a.m[static_cast<size_t>(k * 4 + row)] * b.m[static_cast<size_t>(col * 4 + k)];
                r.m[static_cast<size_t>(col * 4 + row)] = sum;
            }
        }
        return r;
    }

    [[nodiscard]] static Mat4 perspective(float fovDeg, float aspect, float nearZ, float farZ) noexcept
    {
        const float f = 1.0f / std::tan(std::clamp(fovDeg, 5.0f, 170.0f) * kDegToRad * 0.5f);
        const float invDepth = 1.0f / std::max(1.0e-4f, farZ - nearZ);
        Mat4 r{};
        r.m = {
            f / std::max(1.0e-3f, aspect), 0.0f, 0.0f, 0.0f,
            0.0f, f, 0.0f, 0.0f,
            0.0f, 0.0f, -(farZ + nearZ) * invDepth, -1.0f,
            0.0f, 0.0f, -(2.0f * farZ * nearZ) * invDepth, 0.0f
        };
        return r;
    }

    [[nodiscard]] static Mat4 orthographic(
        float left, float right, float bottom, float top, float nearZ, float farZ) noexcept
    {
        const float dx = std::max(1.0e-4f, right - left);
        const float dy = std::max(1.0e-4f, top - bottom);
        const float dz = std::max(1.0e-4f, farZ - nearZ);
        Mat4 r{};
        r.m = {
            2.0f / dx, 0.0f, 0.0f, 0.0f,
            0.0f, 2.0f / dy, 0.0f, 0.0f,
            0.0f, 0.0f, -2.0f / dz, 0.0f,
            -(right + left) / dx, -(top + bottom) / dy, -(farZ + nearZ) / dz, 1.0f
        };
        return r;
    }

    [[nodiscard]] static Mat4 lookAt(Vec3 eye, Vec3 target, Vec3 up) noexcept
    {
        const Vec3 f = (target - eye).normalized();
        Vec3 s = Vec3::cross(f, up).normalized();
        if (s.lengthSq() < 1.0e-6f) s = {1.0f, 0.0f, 0.0f};
        const Vec3 u = Vec3::cross(s, f);
        Mat4 r{};
        r.m = {
            s.x, u.x, -f.x, 0.0f,
            s.y, u.y, -f.y, 0.0f,
            s.z, u.z, -f.z, 0.0f,
            -Vec3::dot(s, eye), -Vec3::dot(u, eye), Vec3::dot(f, eye), 1.0f
        };
        return r;
    }

    [[nodiscard]] Vec3 transformPoint(Vec3 p) const noexcept
    {
        const float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        const float invW = (std::abs(w) > 1.0e-6f) ? (1.0f / w) : 1.0f;
        return {
            (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) * invW,
            (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) * invW,
            (m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]) * invW,
        };
    }
};

struct Transform3D {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotationDeg{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    [[nodiscard]] Mat4 toMatrix() const noexcept { return Mat4::fromTrs(position, rotationDeg, scale); }
};

struct Ray3 {
    Vec3 origin;
    Vec3 dir{0.0f, 0.0f, -1.0f};
};

struct Aabb3 {
    Vec3 minPt{-0.5f, -0.5f, -0.5f};
    Vec3 maxPt{0.5f, 0.5f, 0.5f};
};

// All 18 standard easing functions shared between Retained-Mode Script animations & Scene tweens (5.81)
enum class EasingKind : uint8_t {
    Linear = 0,
    InQuad, OutQuad, InOutQuad,
    InCubic, OutCubic, InOutCubic,
    InQuart, OutQuart, InOutQuart,
    InSine, OutSine, InOutSine,
    InExpo, OutExpo,
    InBack, OutBack,
    OutBounce,
    Count
};

[[nodiscard]] inline float evalEasing(EasingKind kind, float rawT) noexcept
{
    const float t = std::clamp(rawT, 0.0f, 1.0f);
    switch (kind) {
    case EasingKind::Linear:     return t;
    case EasingKind::InQuad:     return t * t;
    case EasingKind::OutQuad:    return t * (2.0f - t);
    case EasingKind::InOutQuad:  return t < 0.5f ? (2.0f * t * t) : (-1.0f + (4.0f - 2.0f * t) * t);
    case EasingKind::InCubic:    return t * t * t;
    case EasingKind::OutCubic:   { const float u = t - 1.0f; return u * u * u + 1.0f; }
    case EasingKind::InOutCubic: return t < 0.5f ? (4.0f * t * t * t) : ((t - 1.0f) * (2.0f * t - 2.0f) * (2.0f * t - 2.0f) + 1.0f);
    case EasingKind::InQuart:    return t * t * t * t;
    case EasingKind::OutQuart:   { const float u = t - 1.0f; return 1.0f - u * u * u * u; }
    case EasingKind::InOutQuart: { const float u = t - 1.0f; return t < 0.5f ? (8.0f * t * t * t * t) : (1.0f - 8.0f * u * u * u * u); }
    case EasingKind::InSine:     return 1.0f - std::cos(t * kPiF * 0.5f);
    case EasingKind::OutSine:    return std::sin(t * kPiF * 0.5f);
    case EasingKind::InOutSine:  return 0.5f * (1.0f - std::cos(kPiF * t));
    case EasingKind::InExpo:     return (t <= 0.0f) ? 0.0f : std::pow(2.0f, 10.0f * (t - 1.0f));
    case EasingKind::OutExpo:    return (t >= 1.0f) ? 1.0f : (1.0f - std::pow(2.0f, -10.0f * t));
    case EasingKind::InBack:     { constexpr float c = 1.70158f; return t * t * ((c + 1.0f) * t - c); }
    case EasingKind::OutBack:    { constexpr float c = 1.70158f; const float u = t - 1.0f; return 1.0f + u * u * ((c + 1.0f) * u + c); }
    case EasingKind::OutBounce: {
        constexpr float n1 = 7.5625f, d1 = 2.75f;
        if (t < 1.0f / d1) return n1 * t * t;
        if (t < 2.0f / d1) { const float u = t - 1.5f / d1; return n1 * u * u + 0.75f; }
        if (t < 2.5f / d1) { const float u = t - 2.25f / d1; return n1 * u * u + 0.9375f; }
        const float u = t - 2.625f / d1; return n1 * u * u + 0.984375f;
    }
    default: return t;
    }
}

[[nodiscard]] inline EasingKind parseEasingName(std::string_view s) noexcept
{
    if (s == "inQuad" || s == "easeInQuad")       return EasingKind::InQuad;
    if (s == "outQuad" || s == "easeOutQuad")     return EasingKind::OutQuad;
    if (s == "inOutQuad" || s == "easeInOutQuad") return EasingKind::InOutQuad;
    if (s == "inCubic")    return EasingKind::InCubic;
    if (s == "outCubic")   return EasingKind::OutCubic;
    if (s == "inOutCubic") return EasingKind::InOutCubic;
    if (s == "inQuart")    return EasingKind::InQuart;
    if (s == "outQuart")   return EasingKind::OutQuart;
    if (s == "inOutQuart") return EasingKind::InOutQuart;
    if (s == "inSine")     return EasingKind::InSine;
    if (s == "outSine")    return EasingKind::OutSine;
    if (s == "inOutSine")  return EasingKind::InOutSine;
    if (s == "inExpo")     return EasingKind::InExpo;
    if (s == "outExpo")    return EasingKind::OutExpo;
    if (s == "inBack")     return EasingKind::InBack;
    if (s == "outBack")    return EasingKind::OutBack;
    if (s == "outBounce" || s == "bounce") return EasingKind::OutBounce;
    return EasingKind::Linear;
}

} // namespace plugit::core::scene
