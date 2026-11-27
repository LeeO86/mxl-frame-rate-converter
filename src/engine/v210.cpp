#include "engine/v210.hpp"

#include <algorithm>
#include <cstring>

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
