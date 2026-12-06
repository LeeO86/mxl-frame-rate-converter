#include "engine/v210.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace frc {

namespace {
// Sample s of a 6-pixel group in v210 order: Cb0 Y0 Cr0 Y1 Cb2 Y2 Cr2 Y3 Cb4 Y4 Cr4 Y5.
// kind 0 = Y, 1 = Cb, 2 = Cr; idx = pixel (Y) or chroma pair (Cb, Cr) inside the group.
constexpr int kKind[12] = {1, 0, 2, 0, 1, 0, 2, 0, 1, 0, 2, 0};
constexpr int kIdx[12] = {0, 0, 0, 1, 1, 2, 1, 3, 2, 4, 2, 5};

uint32_t clampCode(uint16_t v) { return std::min<uint32_t>(std::max<uint32_t>(v, 4), 1019); }
}  // namespace

void v210Unpack(const uint8_t* src, size_t stride, int width, int height, uint16_t* y, uint16_t* cb, uint16_t* cr) {
    const int cw = width / 2;
    for (int row = 0; row < height; ++row) {
        const uint8_t* line = src + (size_t)row * stride;
        for (int g = 0; g * 6 < width; ++g) {
            uint32_t w[4];
            std::memcpy(w, line + (size_t)g * 16, 16);
            for (int s = 0; s < 12; ++s) {
                const uint16_t v = (w[s / 3] >> (10 * (s % 3))) & 0x3ff;
                const int k = kKind[s];
                if (k == 0) { int x = g * 6 + kIdx[s]; if (x < width) y[(size_t)row * width + x] = v; }
                else { int x = g * 3 + kIdx[s]; if (x < cw) (k == 1 ? cb : cr)[(size_t)row * cw + x] = v; }
            }
        }
    }
}

void v210Pack(const uint16_t* y, const uint16_t* cb, const uint16_t* cr, int width, int height, uint8_t* dst, size_t stride) {
    const int cw = width / 2;
    for (int row = 0; row < height; ++row) {
        uint8_t* line = dst + (size_t)row * stride;
        std::memset(line, 0, stride);
        for (int g = 0; g * 6 < width; ++g) {
            uint32_t w[4] = {0, 0, 0, 0};
            for (int s = 0; s < 12; ++s) {
                const int k = kKind[s];
                uint16_t v = 64;   // padding pixels past the width: black
                if (k == 0) { int x = g * 6 + kIdx[s]; if (x < width) v = y[(size_t)row * width + x]; }
                else { int x = g * 3 + kIdx[s]; v = 512; if (x < cw) v = (k == 1 ? cb : cr)[(size_t)row * cw + x]; }
                w[s / 3] |= clampCode(v) << (10 * (s % 3));
            }
            std::memcpy(line + (size_t)g * 16, w, 16);
        }
    }
}

}  // namespace frc

namespace frc {

void v210Black(uint8_t* dst, size_t stride, int height) {
    const uint32_t c = 512u | 64u << 10 | 512u << 20, y = 64u | 512u << 10 | 64u << 20;   // w0, w2 and w1, w3
    const size_t words = stride / 4 * (size_t)height;
    uint32_t* p = reinterpret_cast<uint32_t*>(dst);
    for (size_t i = 0; i < words; ++i) p[i] = (i & 1) ? y : c;
}

void v210Blend(const uint8_t* a, const uint8_t* b, float wb, uint8_t* dst, size_t stride, int height) {
    const size_t words = stride / 4 * (size_t)height;
    const uint32_t* pa = reinterpret_cast<const uint32_t*>(a);
    const uint32_t* pb = reinterpret_cast<const uint32_t*>(b);
    uint32_t* pd = reinterpret_cast<uint32_t*>(dst);
    if (wb <= 0.f || wb >= 1.f) {   // nearest: a plain copy
        const uint32_t* s = wb <= 0.f ? pa : pb;
        for (size_t i = 0; i < words; ++i) pd[i] = s[i];
        return;
    }
    // Fixed point, 8 fractional bits: the three 10-bit samples of a word at once never overflow.
    const uint32_t kb = (uint32_t)(wb * 256.f + 0.5f), ka = 256 - kb;
    for (size_t i = 0; i < words; ++i) {
        uint32_t out = 0;
        for (int s = 0; s < 30; s += 10) {
            uint32_t va = pa[i] >> s & 0x3ffu, vb = pb[i] >> s & 0x3ffu;
            out |= ((va * ka + vb * kb + 128) >> 8) << s;
        }
        pd[i] = out;
    }
}

void v210FieldToFrame(const uint8_t* field, bool top, int width, uint8_t* dst, size_t stride, int height) {
    const int fh = height / 2, off = top ? 0 : 1, cw = width / 2;
    for (int j = 0; j < fh; ++j) std::memcpy(dst + (size_t)(2 * j + off) * stride, field + (size_t)j * stride, stride);
    std::vector<uint16_t> ay(width), acb(cw), acr(cw), by(width), bcb(cw), bcr(cw);
    for (int y = 1 - off; y < height; y += 2) {
        const int ja = std::max(0, (y - 1 - off) / 2), jb = std::min(fh - 1, (y + 1 - off) / 2);
        v210Unpack(field + (size_t)ja * stride, stride, width, 1, ay.data(), acb.data(), acr.data());
        v210Unpack(field + (size_t)jb * stride, stride, width, 1, by.data(), bcb.data(), bcr.data());
        for (int x = 0; x < width; ++x) ay[x] = (uint16_t)((ay[x] + by[x] + 1) / 2);
        for (int x = 0; x < cw; ++x) { acb[x] = (uint16_t)((acb[x] + bcb[x] + 1) / 2); acr[x] = (uint16_t)((acr[x] + bcr[x] + 1) / 2); }
        v210Pack(ay.data(), acb.data(), acr.data(), width, 1, dst + (size_t)y * stride, stride);
    }
}

}  // namespace frc
