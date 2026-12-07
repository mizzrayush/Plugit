#include "plugit/core/scene/SvgPathTessellator.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace plugit::core::scene {

namespace {

bool isCmdChar(char c) noexcept
{
    switch (c) {
    case 'M': case 'm': case 'L': case 'l':
    case 'H': case 'h': case 'V': case 'v':
    case 'C': case 'c': case 'S': case 's':
    case 'Q': case 'q': case 'T': case 't':
    case 'A': case 'a': case 'Z': case 'z':
        return true;
    default: return false;
    }
}

void skipSep(std::string_view s, size_t& i) noexcept
{
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n' || s[i] == ','))
        ++i;
}

bool readNumber(std::string_view s, size_t& i, float& out) noexcept
{
    skipSep(s, i);
    if (i >= s.size() || isCmdChar(s[i])) return false;
    const size_t start = i;
    if (s[i] == '+' || s[i] == '-') ++i;
    bool anyDigit = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') { anyDigit = true; ++i; }
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { anyDigit = true; ++i; }
    }
    if (!anyDigit) { i = start; return false; }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        const size_t expPos = i++;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        bool expDigit = false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { expDigit = true; ++i; }
        if (!expDigit) i = expPos;
    }
    try {
        out = std::stof(std::string(s.substr(start, i - start)));
        return true;
    } catch (...) {
        return false;
    }
}

bool readFlag(std::string_view s, size_t& i, float& out) noexcept
{
    skipSep(s, i);
    if (i < s.size() && (s[i] == '0' || s[i] == '1')) {
        out = (s[i] == '1') ? 1.0f : 0.0f;
        ++i;
        return true;
    }
    return readNumber(s, i, out);
}

void addPointDedup(std::vector<Vec2>& pts, Vec2 p)
{
    if (pts.empty() || (pts.back() - p).length() > 1.0e-4f)
        pts.push_back(p);
}

void flattenCubic(std::vector<Vec2>& pts, Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3, float tol, int depth = 0)
{
    const float chord = (p3 - p0).length();
    const float poly = (p1 - p0).length() + (p2 - p1).length() + (p3 - p2).length();
    if (depth >= 8 || (poly - chord) <= tol * 0.25f) {
        addPointDedup(pts, p3);
        return;
    }
    const Vec2 p01 = (p0 + p1) * 0.5f;
    const Vec2 p12 = (p1 + p2) * 0.5f;
    const Vec2 p23 = (p2 + p3) * 0.5f;
    const Vec2 p012 = (p01 + p12) * 0.5f;
    const Vec2 p123 = (p12 + p23) * 0.5f;
    const Vec2 p0123 = (p012 + p123) * 0.5f;
    flattenCubic(pts, p0, p01, p012, p0123, tol, depth + 1);
    flattenCubic(pts, p0123, p123, p23, p3, tol, depth + 1);
}

void flattenQuad(std::vector<Vec2>& pts, Vec2 p0, Vec2 p1, Vec2 p2, float tol)
{
    const Vec2 c1 = p0 + (p1 - p0) * (2.0f / 3.0f);
    const Vec2 c2 = p2 + (p1 - p2) * (2.0f / 3.0f);
    flattenCubic(pts, p0, c1, c2, p2, tol);
}

void flattenArc(std::vector<Vec2>& pts, Vec2 p0, float rx, float ry, float xAxisRotDeg, bool largeArc, bool sweep, Vec2 p1)
{
    if ((p1 - p0).length() < 1.0e-5f) return;
    if (rx <= 1.0e-5f || ry <= 1.0e-5f) { addPointDedup(pts, p1); return; }
    rx = std::abs(rx);
    ry = std::abs(ry);
    const float phi = xAxisRotDeg * kDegToRad;
    const float cosP = std::cos(phi), sinP = std::sin(phi);
    const Vec2 mid = (p0 - p1) * 0.5f;
    const float x1p = cosP * mid.x + sinP * mid.y;
    const float y1p = -sinP * mid.x + cosP * mid.y;

    const float lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1.0f) {
        const float s = std::sqrt(lam);
        rx *= s;
        ry *= s;
    }

    const float rx2 = rx * rx, ry2 = ry * ry, x1p2 = x1p * x1p, y1p2 = y1p * y1p;
    const float num = std::max(0.0f, rx2 * ry2 - rx2 * y1p2 - ry2 * x1p2);
    const float den = std::max(1.0e-8f, rx2 * y1p2 + ry2 * x1p2);
    const float coef = ((largeArc == sweep) ? -1.0f : 1.0f) * std::sqrt(num / den);
    const float cxp = coef * (rx * y1p) / ry;
    const float cyp = coef * (-ry * x1p) / rx;

    const Vec2 center = {
        cosP * cxp - sinP * cyp + (p0.x + p1.x) * 0.5f,
        sinP * cxp + cosP * cyp + (p0.y + p1.y) * 0.5f
    };

    auto vecAng = [](Vec2 u, Vec2 v) noexcept -> float {
        const float d = std::clamp(u.x * v.x + u.y * v.y, -1.0f, 1.0f);
        const float sign = (u.x * v.y - u.y * v.x) < 0.0f ? -1.0f : 1.0f;
        return sign * std::acos(d);
    };

    const Vec2 v1 = Vec2{(x1p - cxp) / rx, (y1p - cyp) / ry}.normalized();
    const Vec2 v2 = Vec2{(-x1p - cxp) / rx, (-y1p - cyp) / ry}.normalized();
    const float theta1 = vecAng({1.0f, 0.0f}, v1);
    float dTheta = vecAng(v1, v2);
    if (!sweep && dTheta > 0.0f) dTheta -= kTauF;
    if (sweep && dTheta < 0.0f) dTheta += kTauF;

    const int segs = std::clamp(static_cast<int>(std::ceil(std::abs(dTheta) / (kPiF / 10.0f))), 2, 32);
    for (int s = 1; s <= segs; ++s) {
        const float th = theta1 + dTheta * (static_cast<float>(s) / static_cast<float>(segs));
        const float ex = rx * std::cos(th), ey = ry * std::sin(th);
        addPointDedup(pts, {
            center.x + cosP * ex - sinP * ey,
            center.y + sinP * ex + cosP * ey
        });
    }
}

void triangulateSubpath(const SvgSubpath& sp, std::vector<Vec2>& outTris)
{
    std::vector<Vec2> poly = sp.points;
    if (poly.size() >= 2 && (poly.front() - poly.back()).length() < 1.0e-4f)
        poly.pop_back();
    if (poly.size() < 3) return;

    float signedArea = 0.0f;
    for (size_t i = 0; i < poly.size(); ++i) {
        const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
        signedArea += (a.x * b.y - b.x * a.y);
    }
    if (signedArea < 0.0f)
        std::reverse(poly.begin(), poly.end());

    auto cross2 = [](Vec2 a, Vec2 b, Vec2 c) noexcept {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    auto inTri = [&](Vec2 p, Vec2 a, Vec2 b, Vec2 c) noexcept {
        return cross2(a, b, p) >= 0.0f && cross2(b, c, p) >= 0.0f && cross2(c, a, p) >= 0.0f;
    };

    std::vector<size_t> idx(poly.size());
    for (size_t i = 0; i < poly.size(); ++i) idx[i] = i;

    size_t guard = poly.size() * 4u;
    size_t i = 0;
    while (idx.size() > 3 && guard-- > 0) {
        const size_t n = idx.size();
        const size_t ia = idx[i % n], ib = idx[(i + 1) % n], ic = idx[(i + 2) % n];
        const Vec2 a = poly[ia], b = poly[ib], c = poly[ic];
        bool isEar = cross2(a, b, c) > 1.0e-6f;
        if (isEar) {
            for (size_t k = 0; k < n; ++k) {
                const size_t ik = idx[k];
                if (ik == ia || ik == ib || ik == ic) continue;
                if (inTri(poly[ik], a, b, c)) { isEar = false; break; }
            }
        }
        if (isEar) {
            outTris.push_back(a);
            outTris.push_back(b);
            outTris.push_back(c);
            idx.erase(idx.begin() + static_cast<std::ptrdiff_t>((i + 1) % n));
        } else {
            ++i;
        }
    }
    if (idx.size() == 3) {
        outTris.push_back(poly[idx[0]]);
        outTris.push_back(poly[idx[1]]);
        outTris.push_back(poly[idx[2]]);
    }
}

} // namespace

SvgTessellationResult SvgPathTessellator::tessellate(std::string_view d, float tolPx)
{
    SvgTessellationResult res;
    size_t i = 0;
    char cmd = 0;
    Vec2 cur{0.0f, 0.0f}, start{0.0f, 0.0f}, lastCubicCtrl{0.0f, 0.0f}, lastQuadCtrl{0.0f, 0.0f};
    char prevCmd = 0;
    SvgSubpath active;

    auto flush = [&](bool close) {
        if (close) active.closed = true;
        if (!active.points.empty()) {
            res.subpaths.push_back(std::move(active));
            active = SvgSubpath{};
        }
    };

    while (true) {
        skipSep(d, i);
        if (i >= d.size()) break;
        if (isCmdChar(d[i])) {
            cmd = d[i++];
        } else if (cmd == 0) {
            break;
        }

        const bool rel = (cmd >= 'a' && cmd <= 'z');
        const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        auto absPt = [&](float x, float y) noexcept -> Vec2 { return rel ? Vec2{cur.x + x, cur.y + y} : Vec2{x, y}; };

        if (up == 'Z') {
            addPointDedup(active.points, start);
            flush(true);
            cur = start;
            prevCmd = up;
            continue;
        }

        float a = 0, b = 0, c = 0, e = 0, f = 0, g = 0, h = 0;
        if (up == 'M') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b)) break;
            flush(false);
            cur = absPt(a, b);
            start = cur;
            addPointDedup(active.points, cur);
            cmd = rel ? 'l' : 'L';
            prevCmd = 'M';
        } else if (up == 'L') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b)) break;
            cur = absPt(a, b);
            addPointDedup(active.points, cur);
            prevCmd = 'L';
        } else if (up == 'H') {
            if (!readNumber(d, i, a)) break;
            cur.x = rel ? (cur.x + a) : a;
            addPointDedup(active.points, cur);
            prevCmd = 'H';
        } else if (up == 'V') {
            if (!readNumber(d, i, a)) break;
            cur.y = rel ? (cur.y + a) : a;
            addPointDedup(active.points, cur);
            prevCmd = 'V';
        } else if (up == 'C') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b) || !readNumber(d, i, c) || !readNumber(d, i, e) || !readNumber(d, i, f) || !readNumber(d, i, g)) break;
            const Vec2 cp1 = absPt(a, b), cp2 = absPt(c, e), end = absPt(f, g);
            flattenCubic(active.points, cur, cp1, cp2, end, tolPx);
            lastCubicCtrl = cp2;
            cur = end;
            prevCmd = 'C';
        } else if (up == 'S') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b) || !readNumber(d, i, c) || !readNumber(d, i, e)) break;
            const Vec2 cp1 = (prevCmd == 'C' || prevCmd == 'S') ? (cur * 2.0f - lastCubicCtrl) : cur;
            const Vec2 cp2 = absPt(a, b), end = absPt(c, e);
            flattenCubic(active.points, cur, cp1, cp2, end, tolPx);
            lastCubicCtrl = cp2;
            cur = end;
            prevCmd = 'S';
        } else if (up == 'Q') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b) || !readNumber(d, i, c) || !readNumber(d, i, e)) break;
            const Vec2 cp = absPt(a, b), end = absPt(c, e);
            flattenQuad(active.points, cur, cp, end, tolPx);
            lastQuadCtrl = cp;
            cur = end;
            prevCmd = 'Q';
        } else if (up == 'T') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b)) break;
            const Vec2 cp = (prevCmd == 'Q' || prevCmd == 'T') ? (cur * 2.0f - lastQuadCtrl) : cur;
            const Vec2 end = absPt(a, b);
            flattenQuad(active.points, cur, cp, end, tolPx);
            lastQuadCtrl = cp;
            cur = end;
            prevCmd = 'T';
        } else if (up == 'A') {
            if (!readNumber(d, i, a) || !readNumber(d, i, b) || !readNumber(d, i, c)
                || !readFlag(d, i, e) || !readFlag(d, i, f) || !readNumber(d, i, g) || !readNumber(d, i, h)) break;
            const Vec2 end = absPt(g, h);
            flattenArc(active.points, cur, a, b, c, e > 0.5f, f > 0.5f, end);
            cur = end;
            prevCmd = 'A';
        } else {
            break;
        }
    }
    flush(false);

    bool firstPt = true;
    for (const auto& sp : res.subpaths) {
        triangulateSubpath(sp, res.triangleVertices);
        for (const auto& p : sp.points) {
            if (firstPt) {
                res.boundsMin = res.boundsMax = p;
                firstPt = false;
            } else {
                res.boundsMin.x = std::min(res.boundsMin.x, p.x);
                res.boundsMin.y = std::min(res.boundsMin.y, p.y);
                res.boundsMax.x = std::max(res.boundsMax.x, p.x);
                res.boundsMax.y = std::max(res.boundsMax.y, p.y);
            }
        }
    }
    res.valid = !res.subpaths.empty();
    return res;
}

} // namespace plugit::core::scene
