#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace plugit::model::detail {

namespace {

constexpr uint32_t kMaxPngDim = 4096;

uint32_t readBe32(const uint8_t* p) noexcept
{
    return (static_cast<uint32_t>(p[0]) << 24)
         | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8)
         |  static_cast<uint32_t>(p[3]);
}

struct BitStream {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t bytePos = 0;
    uint32_t bitBuf = 0;
    int bitCnt = 0;

    bool ensure(int n) noexcept
    {
        while (bitCnt < n) {
            if (bytePos >= size)
                return false;
            bitBuf |= static_cast<uint32_t>(data[bytePos++]) << bitCnt;
            bitCnt += 8;
        }
        return true;
    }

    bool readBits(int n, uint32_t& out) noexcept
    {
        if (n == 0) { out = 0; return true; }
        if (!ensure(n)) return false;
        out = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCnt -= n;
        return true;
    }

    void alignByte() noexcept
    {
        const int drop = bitCnt & 7;
        bitBuf >>= drop;
        bitCnt -= drop;
    }

    bool readAlignedBytes(uint8_t* dst, size_t count) noexcept
    {
        alignByte();
        while (bitCnt >= 8 && count > 0) {
            *dst++ = static_cast<uint8_t>(bitBuf & 0xffu);
            bitBuf >>= 8;
            bitCnt -= 8;
            --count;
        }
        if (bytePos + count > size)
            return false;
        if (count > 0) {
            std::memcpy(dst, data + bytePos, count);
            bytePos += count;
        }
        return true;
    }
};

struct HuffTree {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> count{};
    std::vector<int> symbols;

    bool build(const int* lengths, int numSyms)
    {
        count.fill(0);
        for (int i = 0; i < numSyms; ++i) {
            if (lengths[i] < 0 || lengths[i] > kMaxBits)
                return false;
            if (lengths[i] > 0)
                ++count[static_cast<size_t>(lengths[i])];
        }
        std::array<int, kMaxBits + 1> offs{};
        int total = 0;
        for (int b = 1; b <= kMaxBits; ++b) {
            offs[static_cast<size_t>(b)] = total;
            total += count[static_cast<size_t>(b)];
        }
        symbols.assign(static_cast<size_t>(total), 0);
        for (int i = 0; i < numSyms; ++i) {
            const int len = lengths[i];
            if (len > 0)
                symbols[static_cast<size_t>(offs[static_cast<size_t>(len)]++)] = i;
        }
        return true;
    }

    bool decode(BitStream& bs, int& outSym) const noexcept
    {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            uint32_t bit = 0;
            if (!bs.readBits(1, bit))
                return false;
            code |= static_cast<int>(bit);
            const int cnt = count[static_cast<size_t>(len)];
            if (code - cnt < first) {
                const size_t idx = static_cast<size_t>(index + (code - first));
                if (idx >= symbols.size()) return false;
                outSym = symbols[idx];
                return true;
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return false;
    }
};

bool inflateZlib(const uint8_t* src, size_t srcLen, size_t maxOutBytes, std::vector<uint8_t>& out)
{
    if (srcLen < 6)
        return false;
    const uint8_t cmf = src[0];
    const uint8_t flg = src[1];
    if ((cmf & 0x0Fu) != 8u || (((static_cast<uint16_t>(cmf) << 8) | flg) % 31u) != 0u)
        return false;

    size_t hdrOff = 2;
    if (flg & 0x20u) {
        if (srcLen < 10) return false;
        hdrOff += 4;
    }
    if (hdrOff > srcLen)
        return false;

    BitStream bs{src + hdrOff, srcLen - hdrOff, 0, 0, 0};
    out.clear();
    out.reserve(std::min<size_t>(maxOutBytes, 65536));

    static constexpr int kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr int kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr int kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr int kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static constexpr int kClOrder[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!bs.readBits(1, bfinal) || !bs.readBits(2, btype))
            return false;
        if (btype == 3)
            return false;

        if (btype == 0) {
            uint8_t hdr[4]{};
            if (!bs.readAlignedBytes(hdr, 4))
                return false;
            const uint16_t len = static_cast<uint16_t>(hdr[0] | (hdr[1] << 8));
            const uint16_t nlen = static_cast<uint16_t>(hdr[2] | (hdr[3] << 8));
            if (static_cast<uint16_t>(len ^ 0xffffu) != nlen)
                return false;
            if (out.size() + len > maxOutBytes)
                return false;
            const size_t oldSz = out.size();
            out.resize(oldSz + len);
            if (len > 0 && !bs.readAlignedBytes(out.data() + oldSz, len))
                return false;
            continue;
        }

        HuffTree litTree, distTree;
        if (btype == 1) {
            std::array<int, 288> litLens{};
            for (int i = 0; i <= 143; ++i) litLens[static_cast<size_t>(i)] = 8;
            for (int i = 144; i <= 255; ++i) litLens[static_cast<size_t>(i)] = 9;
            for (int i = 256; i <= 279; ++i) litLens[static_cast<size_t>(i)] = 7;
            for (int i = 280; i <= 287; ++i) litLens[static_cast<size_t>(i)] = 8;
            std::array<int, 32> distLens{};
            distLens.fill(5);
            if (!litTree.build(litLens.data(), 288) || !distTree.build(distLens.data(), 32))
                return false;
        } else {
            uint32_t hlit = 0, hdist = 0, hclen = 0;
            if (!bs.readBits(5, hlit) || !bs.readBits(5, hdist) || !bs.readBits(4, hclen))
                return false;
            const int numLit = static_cast<int>(hlit) + 257;
            const int numDist = static_cast<int>(hdist) + 1;
            const int numCl = static_cast<int>(hclen) + 4;
            if (numLit > 286 || numDist > 30)
                return false;

            std::array<int, 19> clLens{};
            for (int i = 0; i < numCl; ++i) {
                uint32_t v = 0;
                if (!bs.readBits(3, v)) return false;
                clLens[static_cast<size_t>(kClOrder[i])] = static_cast<int>(v);
            }
            HuffTree clTree;
            if (!clTree.build(clLens.data(), 19))
                return false;

            std::vector<int> combined(static_cast<size_t>(numLit + numDist), 0);
            int ci = 0;
            while (ci < numLit + numDist) {
                int sym = 0;
                if (!clTree.decode(bs, sym))
                    return false;
                if (sym < 16) {
                    combined[static_cast<size_t>(ci++)] = sym;
                } else {
                    int rep = 0, val = 0;
                    uint32_t ext = 0;
                    if (sym == 16) {
                        if (ci == 0 || !bs.readBits(2, ext)) return false;
                        val = combined[static_cast<size_t>(ci - 1)];
                        rep = 3 + static_cast<int>(ext);
                    } else if (sym == 17) {
                        if (!bs.readBits(3, ext)) return false;
                        rep = 3 + static_cast<int>(ext);
                    } else if (sym == 18) {
                        if (!bs.readBits(7, ext)) return false;
                        rep = 11 + static_cast<int>(ext);
                    } else {
                        return false;
                    }
                    if (ci + rep > numLit + numDist)
                        return false;
                    while (rep-- > 0)
                        combined[static_cast<size_t>(ci++)] = val;
                }
            }
            if (!litTree.build(combined.data(), numLit) || !distTree.build(combined.data() + numLit, numDist))
                return false;
        }

        for (;;) {
            int sym = 0;
            if (!litTree.decode(bs, sym))
                return false;
            if (sym < 256) {
                if (out.size() >= maxOutBytes) return false;
                out.push_back(static_cast<uint8_t>(sym));
            } else if (sym == 256) {
                break;
            } else {
                const int lenIdx = sym - 257;
                if (lenIdx < 0 || lenIdx >= 29)
                    return false;
                uint32_t lex = 0;
                if (!bs.readBits(kLenExtra[lenIdx], lex))
                    return false;
                const size_t length = static_cast<size_t>(kLenBase[lenIdx] + static_cast<int>(lex));

                int dSym = 0;
                if (!distTree.decode(bs, dSym) || dSym < 0 || dSym >= 30)
                    return false;
                uint32_t dex = 0;
                if (!bs.readBits(kDistExtra[dSym], dex))
                    return false;
                const size_t dist = static_cast<size_t>(kDistBase[dSym] + static_cast<int>(dex));
                if (dist == 0 || dist > out.size() || out.size() + length > maxOutBytes)
                    return false;
                for (size_t k = 0; k < length; ++k)
                    out.push_back(out[out.size() - dist]);
            }
        }
    } while (!bfinal);

    return true;
}

uint8_t paethPredictor(int a, int b, int c) noexcept
{
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
    if (pb <= pc) return static_cast<uint8_t>(b);
    return static_cast<uint8_t>(c);
}

bool unfilterPass(
    const uint8_t* raw, size_t passOffset, uint32_t passW, uint32_t passH,
    int bitDepth, int channels, int bppBytes, std::vector<uint8_t>& outRows, size_t& consumed)
{
    const size_t scanBits = static_cast<size_t>(passW) * static_cast<size_t>(channels) * static_cast<size_t>(bitDepth);
    const size_t stride = (scanBits + 7u) / 8u;
    consumed = static_cast<size_t>(passH) * (1u + stride);
    outRows.resize(static_cast<size_t>(passH) * stride);

    for (uint32_t y = 0; y < passH; ++y) {
        const size_t inRowOff = passOffset + static_cast<size_t>(y) * (1u + stride);
        const uint8_t ftype = raw[inRowOff];
        if (ftype > 4)
            return false;
        const uint8_t* srcRow = raw + inRowOff + 1u;
        uint8_t* dstRow = outRows.data() + static_cast<size_t>(y) * stride;
        const uint8_t* prevRow = (y > 0) ? (outRows.data() + static_cast<size_t>(y - 1u) * stride) : nullptr;

        for (size_t x = 0; x < stride; ++x) {
            const int rawVal = srcRow[x];
            const int a = (x >= static_cast<size_t>(bppBytes)) ? dstRow[x - static_cast<size_t>(bppBytes)] : 0;
            const int b = prevRow ? prevRow[x] : 0;
            const int c = (prevRow && x >= static_cast<size_t>(bppBytes)) ? prevRow[x - static_cast<size_t>(bppBytes)] : 0;
            uint8_t val = static_cast<uint8_t>(rawVal);
            if (ftype == 1) val = static_cast<uint8_t>((rawVal + a) & 0xff);
            else if (ftype == 2) val = static_cast<uint8_t>((rawVal + b) & 0xff);
            else if (ftype == 3) val = static_cast<uint8_t>((rawVal + ((a + b) >> 1)) & 0xff);
            else if (ftype == 4) val = static_cast<uint8_t>((rawVal + paethPredictor(a, b, c)) & 0xff);
            dstRow[x] = val;
        }
    }
    return true;
}

void writePngPixelRgba(
    const uint8_t* row, uint32_t sx, int colorType, int bitDepth,
    const std::vector<uint8_t>& plte, const std::vector<uint8_t>& trns,
    uint8_t* dstRgba) noexcept
{
    auto readSample = [&](uint32_t chIdx) -> uint32_t {
        if (bitDepth == 8)
            return row[sx * (colorType == 0 ? 1u : (colorType == 2 ? 3u : (colorType == 3 ? 1u : (colorType == 4 ? 2u : 4u)))) + chIdx];
        if (bitDepth == 16) {
            const size_t chs = (colorType == 0 ? 1u : (colorType == 2 ? 3u : (colorType == 4 ? 2u : 4u)));
            return row[(sx * chs + chIdx) * 2u]; // High byte
        }
        const int ppb = 8 / bitDepth;
        const size_t bIdx = sx / static_cast<uint32_t>(ppb);
        const int shift = (ppb - 1 - static_cast<int>(sx % static_cast<uint32_t>(ppb))) * bitDepth;
        return (row[bIdx] >> shift) & ((1u << bitDepth) - 1u);
    };

    if (colorType == 3) {
        const size_t idx = readSample(0);
        if (idx * 3u + 2u < plte.size()) {
            dstRgba[0] = plte[idx * 3u + 0];
            dstRgba[1] = plte[idx * 3u + 1];
            dstRgba[2] = plte[idx * 3u + 2];
        } else {
            dstRgba[0] = dstRgba[1] = dstRgba[2] = 0;
        }
        dstRgba[3] = (idx < trns.size()) ? trns[idx] : 255;
        return;
    }

    if (colorType == 0 || colorType == 4) {
        uint32_t v = readSample(0);
        if (bitDepth < 8)
            v = (v * 255u) / ((1u << bitDepth) - 1u);
        dstRgba[0] = dstRgba[1] = dstRgba[2] = static_cast<uint8_t>(v);
        dstRgba[3] = (colorType == 4) ? static_cast<uint8_t>(readSample(1)) : 255;
        return;
    }

    dstRgba[0] = static_cast<uint8_t>(readSample(0));
    dstRgba[1] = static_cast<uint8_t>(readSample(1));
    dstRgba[2] = static_cast<uint8_t>(readSample(2));
    dstRgba[3] = (colorType == 6) ? static_cast<uint8_t>(readSample(3)) : 255;
}

} // namespace

bool decodeHeadlessPngRgba(
    const std::vector<uint8_t>& bytes,
    uint32_t& outW,
    uint32_t& outH,
    std::vector<uint8_t>& outRgba)
{
    static constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (bytes.size() < 33 || std::memcmp(bytes.data(), kSig, 8) != 0)
        return false;

    uint32_t w = 0, h = 0;
    int bitDepth = 0, colorType = 0, interlace = 0;
    bool hasIhdr = false;
    std::vector<uint8_t> plte, trns, idat;

    size_t pos = 8;
    while (pos + 12 <= bytes.size()) {
        const uint32_t len = readBe32(bytes.data() + pos);
        const uint8_t* type = bytes.data() + pos + 4;
        if (pos + 12 + len > bytes.size())
            return false;
        const uint8_t* payload = bytes.data() + pos + 8;

        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len < 13) return false;
            w = readBe32(payload);
            h = readBe32(payload + 4);
            bitDepth = payload[8];
            colorType = payload[9];
            const uint8_t comp = payload[10];
            const uint8_t filt = payload[11];
            interlace = payload[12];
            if (w == 0 || h == 0 || w > kMaxPngDim || h > kMaxPngDim || comp != 0 || filt != 0 || interlace > 1)
                return false;
            hasIhdr = true;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            plte.assign(payload, payload + len);
        } else if (std::memcmp(type, "tRNS", 4) == 0) {
            trns.assign(payload, payload + len);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), payload, payload + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + len;
    }

    if (!hasIhdr || idat.empty())
        return false;

    int channels = 0;
    switch (colorType) {
        case 0: channels = 1; break;
        case 2: channels = 3; break;
        case 3: channels = 1; break;
        case 4: channels = 2; break;
        case 6: channels = 4; break;
        default: return false;
    }
    if (bitDepth != 1 && bitDepth != 2 && bitDepth != 4 && bitDepth != 8 && bitDepth != 16)
        return false;

    const int bppBytes = std::max(1, (channels * bitDepth) / 8);
    const size_t maxRaw = (static_cast<size_t>(w) * channels * 2 + 16u) * static_cast<size_t>(h + 8u);
    std::vector<uint8_t> inflated;
    if (!inflateZlib(idat.data(), idat.size(), maxRaw, inflated))
        return false;

    outW = w;
    outH = h;
    outRgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255u);

    if (interlace == 0) {
        const size_t stride = (static_cast<size_t>(w) * channels * bitDepth + 7u) / 8u;
        if (inflated.size() < static_cast<size_t>(h) * (1u + stride))
            return false;
        std::vector<uint8_t> rows;
        size_t consumed = 0;
        if (!unfilterPass(inflated.data(), 0, w, h, bitDepth, channels, bppBytes, rows, consumed))
            return false;
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* row = rows.data() + static_cast<size_t>(y) * stride;
            for (uint32_t x = 0; x < w; ++x)
                writePngPixelRgba(row, x, colorType, bitDepth, plte, trns, &outRgba[(static_cast<size_t>(y) * w + x) * 4u]);
        }
        return true;
    }

    // Adam7 interlaced PNG support (7 passes)
    static constexpr uint32_t kStartX[7] = {0,4,0,2,0,1,0};
    static constexpr uint32_t kStartY[7] = {0,0,4,0,2,0,1};
    static constexpr uint32_t kStepX[7]  = {8,8,4,4,2,2,1};
    static constexpr uint32_t kStepY[7]  = {8,8,8,4,4,2,2};

    size_t offset = 0;
    for (int p = 0; p < 7; ++p) {
        if (kStartX[p] >= w || kStartY[p] >= h)
            continue;
        const uint32_t pw = (w - kStartX[p] + kStepX[p] - 1u) / kStepX[p];
        const uint32_t ph = (h - kStartY[p] + kStepY[p] - 1u) / kStepY[p];
        const size_t pStride = (static_cast<size_t>(pw) * channels * bitDepth + 7u) / 8u;
        const size_t need = static_cast<size_t>(ph) * (1u + pStride);
        if (offset + need > inflated.size())
            return false;
        std::vector<uint8_t> rows;
        size_t consumed = 0;
        if (!unfilterPass(inflated.data(), offset, pw, ph, bitDepth, channels, bppBytes, rows, consumed))
            return false;
        offset += consumed;
        for (uint32_t py = 0; py < ph; ++py) {
            const uint32_t dy = kStartY[p] + py * kStepY[p];
            const uint8_t* row = rows.data() + static_cast<size_t>(py) * pStride;
            for (uint32_t px = 0; px < pw; ++px) {
                const uint32_t dx = kStartX[p] + px * kStepX[p];
                writePngPixelRgba(row, px, colorType, bitDepth, plte, trns, &outRgba[(static_cast<size_t>(dy) * w + dx) * 4u]);
            }
        }
    }
    return true;
}

} // namespace plugit::model::detail
