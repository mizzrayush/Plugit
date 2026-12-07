#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace plugit::model::detail {

namespace {

constexpr int kZigZag[64] = {
    0,  1,  5,  6, 14, 15, 27, 28,
    2,  4,  7, 13, 16, 26, 29, 42,
    3,  8, 12, 17, 25, 30, 41, 43,
    9, 11, 18, 24, 31, 40, 44, 53,
   10, 19, 23, 32, 39, 45, 52, 54,
   20, 22, 33, 38, 46, 51, 55, 60,
   21, 34, 37, 47, 50, 56, 59, 61,
   35, 36, 48, 49, 57, 58, 62, 63
};

struct JpegHuff {
    bool valid = false;
    std::array<int, 17> counts{};
    std::array<int, 17> firstCode{};
    std::array<int, 17> firstIdx{};
    std::array<uint8_t, 256> syms{};

    void build(const uint8_t bits[16], const std::vector<uint8_t>& values)
    {
        counts.fill(0);
        firstCode.fill(0);
        firstIdx.fill(0);
        int code = 0, idx = 0;
        for (int len = 1; len <= 16; ++len) {
            counts[static_cast<size_t>(len)] = bits[len - 1];
            firstCode[static_cast<size_t>(len)] = code;
            firstIdx[static_cast<size_t>(len)] = idx;
            code = (code + bits[len - 1]) << 1;
            idx += bits[len - 1];
        }
        const size_t copyN = std::min<size_t>(values.size(), syms.size());
        for (size_t i = 0; i < copyN; ++i)
            syms[i] = values[i];
        valid = true;
    }
};

struct JpegBitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;
    uint32_t buf = 0;
    int cnt = 0;

    bool fillBit() noexcept
    {
        while (cnt < 16 && pos < size) {
            uint8_t b = data[pos++];
            if (b == 0xFFu) {
                if (pos >= size)
                    break;
                uint8_t next = data[pos++];
                if (next != 0x00u) {
                    if (next >= 0xD0u && next <= 0xD7u)
                        continue; // Restart marker already consumed
                    pos -= 2;
                    break; // Hit EOI or next marker; use any bits already loaded in buf
                }
            }
            buf = (buf << 8) | b;
            cnt += 8;
        }
        return cnt > 0;
    }

    int readBit() noexcept
    {
        if (cnt == 0 && !fillBit())
            return -1;
        --cnt;
        return static_cast<int>((buf >> cnt) & 1u);
    }

    bool readBits(int n, int& out) noexcept
    {
        int acc = 0;
        for (int i = 0; i < n; ++i) {
            const int b = readBit();
            if (b < 0) return false;
            acc = (acc << 1) | b;
        }
        out = acc;
        return true;
    }

    bool decodeHuff(const JpegHuff& h, uint8_t& outSym) noexcept
    {
        if (!h.valid) return false;
        int code = 0;
        for (int len = 1; len <= 16; ++len) {
            const int b = readBit();
            if (b < 0) return false;
            code = (code << 1) | b;
            const int fc = h.firstCode[static_cast<size_t>(len)];
            const int c = h.counts[static_cast<size_t>(len)];
            if (code >= fc && code < fc + c) {
                const size_t idx = static_cast<size_t>(h.firstIdx[static_cast<size_t>(len)] + (code - fc));
                outSym = h.syms[idx];
                return true;
            }
        }
        return false;
    }

    static int extendSign(int v, int nbits) noexcept
    {
        if (nbits <= 0) return 0;
        const int vt = 1 << (nbits - 1);
        return (v < vt) ? (v - ((1 << nbits) - 1)) : v;
    }

    void resetAligned() noexcept
    {
        buf = 0;
        cnt = 0;
    }
};

void idct8x8(const std::array<float, 64>& in, std::array<float, 64>& out) noexcept
{
    static const auto kCosTable = []() {
        std::array<std::array<float, 8>, 8> t{};
        for (int u = 0; u < 8; ++u) {
            const float cu = (u == 0) ? 0.70710678f : 1.0f;
            for (int x = 0; x < 8; ++x)
                t[static_cast<size_t>(u)][static_cast<size_t>(x)] = 0.5f * cu * std::cos(((2.0f * x + 1.0f) * u * 3.14159265f) / 16.0f);
        }
        return t;
    }();

    std::array<float, 64> tmp{};
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            float s = 0.0f;
            for (int u = 0; u < 8; ++u)
                s += in[static_cast<size_t>(y * 8 + u)] * kCosTable[static_cast<size_t>(u)][static_cast<size_t>(x)];
            tmp[static_cast<size_t>(y * 8 + x)] = s;
        }
    }
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            float s = 0.0f;
            for (int v = 0; v < 8; ++v)
                s += tmp[static_cast<size_t>(v * 8 + x)] * kCosTable[static_cast<size_t>(v)][static_cast<size_t>(y)];
            out[static_cast<size_t>(y * 8 + x)] = s + 128.0f;
        }
    }
}

} // namespace

bool decodeHeadlessJpegRgba(
    const std::vector<uint8_t>& bytes,
    uint32_t& outW,
    uint32_t& outH,
    std::vector<uint8_t>& outRgba)
{
    if (bytes.size() < 20 || bytes[0] != 0xFFu || bytes[1] != 0xD8u)
        return false;

    std::array<std::array<uint16_t, 64>, 4> dqt{};
    std::array<bool, 4> dqtValid{};
    std::array<JpegHuff, 4> huffDc{};
    std::array<JpegHuff, 4> huffAc{};

    uint32_t width = 0, height = 0;
    int numComps = 0;
    struct CompInfo { int id = 0, hSamp = 1, vSamp = 1, qtId = 0, dcH = 0, acH = 0; };
    std::array<CompInfo, 4> comps{};
    int maxH = 1, maxV = 1;
    uint16_t restartInterval = 0;
    size_t sosDataPos = 0;
    bool hasSof0 = false;

    size_t pos = 2;
    while (pos + 1 < bytes.size()) {
        if (bytes[pos] != 0xFFu) {
            ++pos;
            continue;
        }
        while (pos < bytes.size() && bytes[pos] == 0xFFu) ++pos;
        if (pos >= bytes.size()) break;
        const uint8_t marker = bytes[pos++];
        if (marker == 0x00u || (marker >= 0xD0u && marker <= 0xD7u) || marker == 0xD9u)
            continue;
        if (pos + 2 > bytes.size())
            return false;
        const uint16_t segLen = static_cast<uint16_t>((bytes[pos] << 8) | bytes[pos + 1]);
        if (segLen < 2 || pos + segLen > bytes.size())
            return false;
        const uint8_t* seg = bytes.data() + pos + 2;
        const size_t payLen = segLen - 2u;

        if (marker == 0xDBu) { // DQT
            size_t o = 0;
            while (o < payLen) {
                const uint8_t pq = seg[o++];
                const int prec = (pq >> 4) & 0x0Fu;
                const int id = pq & 0x0Fu;
                const size_t tblBytes = prec ? 128u : 64u;
                if (id >= 4 || o + tblBytes > payLen) return false;
                for (size_t k = 0; k < 64; ++k) {
                    dqt[static_cast<size_t>(id)][static_cast<size_t>(kZigZag[k])] = prec
                        ? static_cast<uint16_t>((seg[o + k * 2] << 8) | seg[o + k * 2 + 1])
                        : static_cast<uint16_t>(seg[o + k]);
                }
                dqtValid[static_cast<size_t>(id)] = true;
                o += tblBytes;
            }
        } else if (marker == 0xC4u) { // DHT
            size_t o = 0;
            while (o + 17 <= payLen) {
                const uint8_t tcTh = seg[o++];
                const int cls = (tcTh >> 4) & 1;
                const int id = tcTh & 0x0Fu;
                if (id >= 4) return false;
                const uint8_t* bits = seg + o;
                o += 16;
                int total = 0;
                for (int i = 0; i < 16; ++i) total += bits[i];
                if (o + static_cast<size_t>(total) > payLen) return false;
                std::vector<uint8_t> vals(seg + o, seg + o + total);
                o += static_cast<size_t>(total);
                if (cls == 0) huffDc[static_cast<size_t>(id)].build(bits, vals);
                else huffAc[static_cast<size_t>(id)].build(bits, vals);
            }
        } else if (marker == 0xC0u) { // SOF0 Baseline
            if (payLen < 6) return false;
            if (seg[0] != 8) return false; // 8-bit precision
            height = static_cast<uint32_t>((seg[1] << 8) | seg[2]);
            width = static_cast<uint32_t>((seg[3] << 8) | seg[4]);
            numComps = seg[5];
            if (width == 0 || height == 0 || width > 4096 || height > 4096 || (numComps != 1 && numComps != 3))
                return false;
            if (payLen < static_cast<size_t>(6 + numComps * 3)) return false;
            maxH = 1;
            maxV = 1;
            for (int c = 0; c < numComps; ++c) {
                comps[static_cast<size_t>(c)].id = seg[6 + c * 3 + 0];
                const uint8_t hv = seg[6 + c * 3 + 1];
                comps[static_cast<size_t>(c)].hSamp = std::clamp((hv >> 4) & 0x0F, 1, 2);
                comps[static_cast<size_t>(c)].vSamp = std::clamp(hv & 0x0F, 1, 2);
                comps[static_cast<size_t>(c)].qtId = seg[6 + c * 3 + 2] & 3;
                maxH = std::max(maxH, comps[static_cast<size_t>(c)].hSamp);
                maxV = std::max(maxV, comps[static_cast<size_t>(c)].vSamp);
            }
            hasSof0 = true;
        } else if (marker == 0xDDu && payLen >= 2) { // DRI
            restartInterval = static_cast<uint16_t>((seg[0] << 8) | seg[1]);
        } else if (marker == 0xDAu) { // SOS
            if (!hasSof0 || payLen < static_cast<size_t>(1 + numComps * 2))
                return false;
            const int scComps = seg[0];
            for (int s = 0; s < scComps; ++s) {
                const int cid = seg[1 + s * 2];
                const uint8_t tdTa = seg[2 + s * 2];
                for (int c = 0; c < numComps; ++c) {
                    if (comps[static_cast<size_t>(c)].id == cid) {
                        comps[static_cast<size_t>(c)].dcH = (tdTa >> 4) & 3;
                        comps[static_cast<size_t>(c)].acH = tdTa & 3;
                    }
                }
            }
            sosDataPos = pos + segLen;
            break;
        }
        pos += segLen;
    }

    if (!hasSof0 || sosDataPos == 0 || sosDataPos >= bytes.size())
        return false;

    const int mcuW = maxH * 8;
    const int mcuH = maxV * 8;
    const int mcuCols = static_cast<int>((width + static_cast<uint32_t>(mcuW) - 1u) / static_cast<uint32_t>(mcuW));
    const int mcuRows = static_cast<int>((height + static_cast<uint32_t>(mcuH) - 1u) / static_cast<uint32_t>(mcuH));

    JpegBitReader br{bytes.data(), bytes.size(), sosDataPos, 0, 0};
    std::array<int, 3> prevDc{};
    std::array<std::array<float, 256>, 3> mcuPlane{}; // up to 16x16 per MCU component
    outW = width;
    outH = height;
    outRgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 255u);

    int mcuCount = 0;
    for (int my = 0; my < mcuRows; ++my) {
        for (int mx = 0; mx < mcuCols; ++mx) {
            if (restartInterval > 0 && mcuCount > 0 && (mcuCount % restartInterval) == 0) {
                prevDc.fill(0);
                br.resetAligned();
            }
            ++mcuCount;

            for (int c = 0; c < numComps; ++c) {
                const auto& ci = comps[static_cast<size_t>(c)];
                if (!dqtValid[static_cast<size_t>(ci.qtId)])
                    return false;
                const auto& qt = dqt[static_cast<size_t>(ci.qtId)];
                for (int vy = 0; vy < ci.vSamp; ++vy) {
                    for (int hx = 0; hx < ci.hSamp; ++hx) {
                        std::array<float, 64> coeff{};
                        uint8_t dcCat = 0;
                        if (!br.decodeHuff(huffDc[static_cast<size_t>(ci.dcH)], dcCat))
                            return false;
                        int dcDiff = 0;
                        if (!br.readBits(dcCat & 0x0Fu, dcDiff))
                            return false;
                        prevDc[static_cast<size_t>(c)] += JpegBitReader::extendSign(dcDiff, dcCat & 0x0Fu);
                        coeff[0] = static_cast<float>(prevDc[static_cast<size_t>(c)]) * static_cast<float>(qt[0]);

                        int k = 1;
                        while (k < 64) {
                            uint8_t rs = 0;
                            if (!br.decodeHuff(huffAc[static_cast<size_t>(ci.acH)], rs))
                                return false;
                            if (rs == 0)
                                break; // EOB
                            const int run = (rs >> 4) & 0x0F;
                            const int cat = rs & 0x0F;
                            k += run;
                            if (k >= 64)
                                break;
                            int acRaw = 0;
                            if (!br.readBits(cat, acRaw))
                                return false;
                            const int val = JpegBitReader::extendSign(acRaw, cat);
                            coeff[static_cast<size_t>(kZigZag[k])] = static_cast<float>(val) * static_cast<float>(qt[static_cast<size_t>(kZigZag[k])]);
                            ++k;
                        }

                        std::array<float, 64> spatial{};
                        idct8x8(coeff, spatial);
                        for (int py = 0; py < 8; ++py) {
                            for (int px = 0; px < 8; ++px) {
                                const int sy = vy * 8 + py;
                                const int sx = hx * 8 + px;
                                mcuPlane[static_cast<size_t>(c)][static_cast<size_t>(sy * mcuW + sx)] = spatial[static_cast<size_t>(py * 8 + px)];
                            }
                        }
                    }
                }
            }

            // Write upsampled MCU pixels to RGBA
            for (int py = 0; py < mcuH; ++py) {
                const uint32_t iy = static_cast<uint32_t>(my * mcuH + py);
                if (iy >= height) break;
                for (int px = 0; px < mcuW; ++px) {
                    const uint32_t ix = static_cast<uint32_t>(mx * mcuW + px);
                    if (ix >= width) break;

                    auto sampleComp = [&](int cIdx) -> float {
                        const auto& ci = comps[static_cast<size_t>(cIdx)];
                        const int sx = (px * ci.hSamp) / maxH;
                        const int sy = (py * ci.vSamp) / maxV;
                        return mcuPlane[static_cast<size_t>(cIdx)][static_cast<size_t>(sy * mcuW + sx)];
                    };

                    const float Y = sampleComp(0);
                    float R = Y, G = Y, B = Y;
                    if (numComps == 3) {
                        const float Cb = sampleComp(1) - 128.0f;
                        const float Cr = sampleComp(2) - 128.0f;
                        R = Y + 1.402f * Cr;
                        G = Y - 0.344136f * Cb - 0.714136f * Cr;
                        B = Y + 1.772f * Cb;
                    }
                    const size_t di = (static_cast<size_t>(iy) * width + ix) * 4u;
                    outRgba[di + 0] = static_cast<uint8_t>(std::clamp(std::round(R), 0.0f, 255.0f));
                    outRgba[di + 1] = static_cast<uint8_t>(std::clamp(std::round(G), 0.0f, 255.0f));
                    outRgba[di + 2] = static_cast<uint8_t>(std::clamp(std::round(B), 0.0f, 255.0f));
                    outRgba[di + 3] = 255u;
                }
            }
        }
    }
    return true;
}

} // namespace plugit::model::detail
