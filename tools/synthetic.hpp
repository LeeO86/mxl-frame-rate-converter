#pragma once
// A synthetic moving scene for the GPU tests and the eval tool: a textured background that pans and
// a textured rectangle that moves faster in another direction. Smooth value noise, so the motion
// has one clear answer (a sine texture would alias).
#include <cmath>
#include <cstdint>
#include <vector>

namespace frc::synth {

inline float hashf(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xffff) / 32767.5f - 1.f;
}
inline float vnoise(float x, float y) {
    int ix = (int)std::floor(x), iy = (int)std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = hashf(ix, iy), b = hashf(ix + 1, iy), c = hashf(ix, iy + 1), d = hashf(ix + 1, iy + 1);
    return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
inline float texture(float x, float y) {
    return vnoise(x / 24.f, y / 24.f) + 0.6f * vnoise(x / 9.f + 100, y / 9.f) + 0.35f * vnoise(x / 3.5f + 200, y / 3.5f);
}

// Picture at time t (in input frames). panPx: background pan per frame (0 = still background).
inline void render(double t, int w, int h, double panPx, std::vector<uint16_t>& y, std::vector<uint16_t>& cb,
                   std::vector<uint16_t>& cr) {
    y.resize((size_t)w * h);
    cb.assign((size_t)w / 2 * h, 512);
    cr.assign((size_t)w / 2 * h, 512);
    const double pan = panPx * t, ox = w * 0.15 + 26.0 * t, oy = h * 0.4 - 3.0 * t;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            bool in = i > ox && i < ox + 260 && j > oy && j < oy + 200;
            float v = in ? texture(float(i - ox + 7000), float(j - oy + 300)) : texture(float(i + pan), float(j));
            y[(size_t)j * w + i] = (uint16_t)std::lround(512.f + 260.f * v / 2.05f);
        }
}

// PSNR of the luma against a reference, 10-bit, with an 8-pixel border left out.
inline double psnr(const std::vector<uint16_t>& a, const std::vector<uint16_t>& ref, int w, int h) {
    double e = 0;
    for (int j = 8; j < h - 8; ++j)
        for (int i = 8; i < w - 8; ++i) {
            double d = (double)a[(size_t)j * w + i] - ref[(size_t)j * w + i];
            e += d * d;
        }
    e /= (double)(w - 16) * (h - 16);
    return 10 * std::log10(1023.0 * 1023.0 / (e + 1e-9));
}

}  // namespace frc::synth
