// The CUDA engine (SPECIFICATION §4).
//   per input picture:  v210 or planar → float planes, luma pyramid
//   per output picture: block search A→B, phase correlation A↔B (cuFFT), candidate choice per
//                       8×8 block (one warp per block), propagation with smoothness, 3×3 vector
//                       median, interpolation
#include "engine/engine.hpp"
#include "engine/v210.hpp"

#include <cuda_runtime.h>
#include <cufft.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

namespace frc {

namespace {

void check(cudaError_t e, const char* what) {
    if (e != cudaSuccess) throw std::runtime_error(std::string("CUDA ") + what + ": " + cudaGetErrorString(e));
}
void checkFft(cufftResult r, const char* what) {
    if (r != CUFFT_SUCCESS) throw std::runtime_error(std::string("cuFFT ") + what + " failed: " + std::to_string((int)r));
}
#define CK(x) check((x), #x)

constexpr int BS = 8;            // block size of the vector field
constexpr int LV = 5;            // pyramid levels (1/16 at the top)
constexpr int T = 64, TS = 32;   // phase-correlation tile and stride
constexpr int NF = T * (T / 2 + 1);
constexpr int PK = 3;            // peaks per tile
constexpr int MAXC = 24;         // candidates per block
constexpr float kCubicA = -0.75f;

struct V2 { float x, y; };

struct Geo {
    int w, h, cw;      // luma size, chroma width
    int bw, bh;        // blocks
    int tx, ty, nt;    // phase-correlation tiles
};

// A float plane with a bilinear texture on it. pitch is in elements.
struct Plane {
    float* d = nullptr;
    cudaTextureObject_t tex = 0;
    int w = 0, h = 0, pitch = 0;
};

Plane makePlane(int w, int h) {
    Plane p;
    p.w = w; p.h = h;
    size_t pitchBytes = 0;
    CK(cudaMallocPitch(&p.d, &pitchBytes, (size_t)w * sizeof(float), h));
    p.pitch = (int)(pitchBytes / sizeof(float));
    cudaResourceDesc r{};
    r.resType = cudaResourceTypePitch2D;
    r.res.pitch2D.devPtr = p.d;
    r.res.pitch2D.desc = cudaCreateChannelDesc<float>();
    r.res.pitch2D.width = w;
    r.res.pitch2D.height = h;
    r.res.pitch2D.pitchInBytes = pitchBytes;
    cudaTextureDesc t{};
    t.addressMode[0] = t.addressMode[1] = cudaAddressModeClamp;
    t.filterMode = cudaFilterModeLinear;
    t.readMode = cudaReadModeElementType;
    CK(cudaCreateTextureObject(&p.tex, &r, &t, nullptr));
    return p;
}
void freePlane(Plane& p) {
    if (p.tex) cudaDestroyTextureObject(p.tex);
    if (p.d) cudaFree(p.d);
    p = Plane{};
}

struct Pic {
    Plane y, cb, cr;
    Plane pyr[LV];   // pyr[0] is y
};

// Bilinear sample at pixel coordinates (texel centres at +0.5).
__device__ __forceinline__ float S(cudaTextureObject_t t, float x, float y) { return tex2D<float>(t, x + 0.5f, y + 0.5f); }

// ------------------------------------------------------------------ formats
// v210 order inside a group: Cb0 Y0 Cr0 Y1 Cb2 Y2 Cr2 Y3 Cb4 Y4 Cr4 Y5 (see v210.hpp)
__constant__ int cKind[12] = {1, 0, 2, 0, 1, 0, 2, 0, 1, 0, 2, 0};
__constant__ int cIdx[12] = {0, 0, 0, 1, 1, 2, 1, 3, 2, 4, 2, 5};

__global__ void kUnpackV210(const uint32_t* src, size_t strideWords, int w, int h, Plane y, Plane cb, Plane cr) {
    int g = blockIdx.x * blockDim.x + threadIdx.x, row = blockIdx.y;
    if (g * 6 >= w || row >= h) return;
    const uint32_t* p = src + row * strideWords + g * 4;
    uint32_t wd[4] = {p[0], p[1], p[2], p[3]};
    for (int s = 0; s < 12; ++s) {
        float v = (float)((wd[s / 3] >> (10 * (s % 3))) & 0x3ffu);
        if (cKind[s] == 0) { int x = g * 6 + cIdx[s]; if (x < w) y.d[row * y.pitch + x] = v; }
        else { int x = g * 3 + cIdx[s]; Plane& c = cKind[s] == 1 ? cb : cr; if (x < c.w) c.d[row * c.pitch + x] = v; }
    }
}

__device__ __forceinline__ uint32_t code(float v) { return (uint32_t)fminf(fmaxf(v + 0.5f, 4.f), 1019.f); }

__global__ void kPackV210(Plane y, Plane cb, Plane cr, int w, int h, uint32_t* dst, size_t strideWords) {
    int g = blockIdx.x * blockDim.x + threadIdx.x, row = blockIdx.y;
    if (g * 6 >= w || row >= h) return;
    uint32_t wd[4] = {0, 0, 0, 0};
    for (int s = 0; s < 12; ++s) {
        float v;
        if (cKind[s] == 0) { int x = g * 6 + cIdx[s]; v = x < w ? y.d[row * y.pitch + x] : 64.f; }
        else { int x = g * 3 + cIdx[s]; const Plane& c = cKind[s] == 1 ? cb : cr; v = x < c.w ? c.d[row * c.pitch + x] : 512.f; }
        wd[s / 3] |= code(v) << (10 * (s % 3));
    }
    uint32_t* p = dst + row * strideWords + g * 4;
    p[0] = wd[0]; p[1] = wd[1]; p[2] = wd[2]; p[3] = wd[3];
}

__global__ void kFromU16(const uint16_t* src, Plane p) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x < p.w && y < p.h) p.d[y * p.pitch + x] = src[(size_t)y * p.w + x];
}
__global__ void kToU16(Plane p, uint16_t* dst) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x < p.w && y < p.h) dst[(size_t)y * p.w + x] = (uint16_t)code(p.d[y * p.pitch + x]);
}

// ------------------------------------------------------------------ pyramid
__global__ void kDown2(Plane s, Plane d) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= d.w || y >= d.h) return;
    int x0 = min(2 * x, s.w - 1), x1 = min(2 * x + 1, s.w - 1), y0 = min(2 * y, s.h - 1), y1 = min(2 * y + 1, s.h - 1);
    d.d[y * d.pitch + x] = 0.25f * (s.d[y0 * s.pitch + x0] + s.d[y0 * s.pitch + x1] + s.d[y1 * s.pitch + x0] + s.d[y1 * s.pitch + x1]);
}

// ------------------------------------------------------------------ block search A → B (§4.1)
__device__ float sad8(cudaTextureObject_t a, cudaTextureObject_t b, int bx, int by, V2 v) {
    float s = 0.f;
#pragma unroll
    for (int j = 0; j < BS; ++j)
#pragma unroll
        for (int i = 0; i < BS; ++i) {
            float x = bx * BS + i, y = by * BS + j;
            s += fabsf(S(a, x, y) - S(b, x + v.x, y + v.y));
        }
    return s;
}
// One thread per block. Start: the parent vector ×2 and its 4 neighbours; then ±R around the best.
__global__ void kBlockSearch(cudaTextureObject_t a, cudaTextureObject_t b, int bw, int bh,
                             const V2* parent, int pw, int ph, int R, V2* out) {
    int bx = blockIdx.x * blockDim.x + threadIdx.x, by = blockIdx.y * blockDim.y + threadIdx.y;
    if (bx >= bw || by >= bh) return;
    V2 best{0.f, 0.f};
    float bc = 1e30f;
    if (parent) {
        for (int k = 0; k < 5; ++k) {
            int px = max(min(bx / 2 + (k == 1) - (k == 2), pw - 1), 0);
            int py = max(min(by / 2 + (k == 3) - (k == 4), ph - 1), 0);
            V2 v = parent[py * pw + px];
            v.x *= 2.f; v.y *= 2.f;
            float c = sad8(a, b, bx, by, v);
            if (c < bc) { bc = c; best = v; }
        }
    }
    V2 c0 = best;
    for (int dy = -R; dy <= R; ++dy)
        for (int dx = -R; dx <= R; ++dx) {
            V2 v{c0.x + dx, c0.y + dy};
            float c = sad8(a, b, bx, by, v) + 0.5f * (fabsf((float)dx) + fabsf((float)dy));
            if (c < bc) { bc = c; best = v; }
        }
    out[by * bw + bx] = best;
}

// ------------------------------------------------------------------ phase correlation (§4.2)
// One block per tile: mean removed, Hann window.
__global__ void kTileLoad(Plane img, int tx, float* out) {
    int t = blockIdx.x, ox = (t % tx) * TS, oy = (t / tx) * TS;
    __shared__ float red[256];
    auto at = [&](int x, int y) { return img.d[min(oy + y, img.h - 1) * img.pitch + min(ox + x, img.w - 1)]; };
    float s = 0.f;
    for (int i = threadIdx.x; i < T * T; i += 256) s += at(i % T, i / T);
    red[threadIdx.x] = s;
    __syncthreads();
    for (int k = 128; k > 0; k >>= 1) {
        if (threadIdx.x < k) red[threadIdx.x] += red[threadIdx.x + k];
        __syncthreads();
    }
    float mean = red[0] / (T * T);
    for (int i = threadIdx.x; i < T * T; i += 256) {
        int x = i % T, y = i / T;
        float wv = 0.25f * (1.f - __cosf(6.2831853f * (x + 0.5f) / T)) * (1.f - __cosf(6.2831853f * (y + 0.5f) / T));
        out[(size_t)t * T * T + i] = (at(x, y) - mean) * wv;
    }
}
// Normalised cross-power B · conj(A): its inverse peaks at the motion A → B.
__global__ void kCross(cufftComplex* a, const cufftComplex* b, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    cufftComplex A = a[i], B = b[i];
    float re = A.x * B.x + A.y * B.y, im = A.x * B.y - A.y * B.x;
    float m = rsqrtf(re * re + im * im + 1e-12f);
    a[i] = make_cuFloatComplex(re * m, im * m);
}
// The PK highest peaks per tile, 3×3 suppression, sub-pixel position from a parabola fit.
__global__ void kPeaks(const float* c, V2* out) {
    int t = blockIdx.x;
    const float* s = c + (size_t)t * T * T;
    __shared__ float v[T * T];
    __shared__ float bv[256];
    __shared__ int bi[256];
    for (int i = threadIdx.x; i < T * T; i += 256) v[i] = s[i];
    __syncthreads();
    for (int k = 0; k < PK; ++k) {
        float m = -1e30f;
        int mi = 0;
        for (int i = threadIdx.x; i < T * T; i += 256)
            if (v[i] > m) { m = v[i]; mi = i; }
        bv[threadIdx.x] = m; bi[threadIdx.x] = mi;
        __syncthreads();
        for (int r = 128; r > 0; r >>= 1) {
            if (threadIdx.x < r && bv[threadIdx.x + r] > bv[threadIdx.x]) { bv[threadIdx.x] = bv[threadIdx.x + r]; bi[threadIdx.x] = bi[threadIdx.x + r]; }
            __syncthreads();
        }
        if (threadIdx.x == 0) {
            int i = bi[0], x = i % T, y = i / T;
            auto at = [&](int xx, int yy) { return v[((yy + T) % T) * T + (xx + T) % T]; };
            float c0 = at(x, y), l = at(x - 1, y), r = at(x + 1, y), u = at(x, y - 1), d = at(x, y + 1);
            float fx = (l - r) / (2.f * (l - 2.f * c0 + r) - 1e-9f), fy = (u - d) / (2.f * (u - 2.f * c0 + d) - 1e-9f);
            fx = fminf(fmaxf(fx, -0.5f), 0.5f);
            fy = fminf(fmaxf(fy, -0.5f), 0.5f);
            out[t * PK + k] = V2{(x > T / 2 ? x - T : x) + fx, (y > T / 2 ? y - T : y) + fy};
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) v[((y + dy + T) % T) * T + (x + dx + T) % T] = -1e30f;
        }
        __syncthreads();
    }
}

// ------------------------------------------------------------------ candidate choice (§4.3)
__device__ __forceinline__ float warpSum(float v) {
#pragma unroll
    for (int o = 16; o > 0; o >>= 1) v += __shfl_xor_sync(0xffffffffu, v, o);
    return v;
}
// Two-sided error over the 12×12 window around the block, shared by the 32 lanes of a warp.
__device__ __forceinline__ float cost(cudaTextureObject_t A, cudaTextureObject_t B, int bx, int by, V2 v, float a, int lane) {
    float s = 0.f;
    for (int k = lane; k < 144; k += 32) {
        float x = bx * BS + (k % 12) - 2, y = by * BS + (k / 12) - 2;
        s += fabsf(S(A, x - a * v.x, y - a * v.y) - S(B, x + (1 - a) * v.x, y + (1 - a) * v.y));
    }
    return warpSum(s);
}
// Consistency with the forward field: distance of v to the forward vector where the block takes its
// pixels from in A, or from in B (the smaller one: an area seen on one side only pays once), capped.
// Stops a vector that takes flat sky from both sides and lets a thin line vanish.
__device__ __forceinline__ float consistency(const Geo& g, const V2* fwd, int bx, int by, V2 v, float a, float cap) {
    float cx = bx * BS + BS / 2, cy = by * BS + BS / 2;
    auto at = [&](float x, float y) {
        int i = min(max((int)floorf(x / BS), 0), g.bw - 1), j = min(max((int)floorf(y / BS), 0), g.bh - 1);
        V2 f = fwd[j * g.bw + i];
        return fabsf(v.x - f.x) + fabsf(v.y - f.y);
    };
    return fminf(fminf(at(cx - a * v.x, cy - a * v.y), at(cx + (1 - a) * v.x, cy + (1 - a) * v.y)), cap);
}
// One warp per block (blockDim 32 × 4).
__global__ void kAssign(Geo g, cudaTextureObject_t A, cudaTextureObject_t B, float a, float zeroBonus, float cons,
                        float consCap, const V2* fwd, const V2* pc, const V2* prev, V2* out) {
    int lane = threadIdx.x, bx = blockIdx.x * blockDim.y + threadIdx.y, by = blockIdx.y;
    if (bx >= g.bw || by >= g.bh) return;
    V2 cand[MAXC];
    int n = 0;
    auto add = [&](V2 v) {   // drop candidates within 0.3 px of one already in the list
        for (int i = 0; i < n; ++i)
            if (fabsf(cand[i].x - v.x) < 0.3f && fabsf(cand[i].y - v.y) < 0.3f) return;
        if (n < MAXC) cand[n++] = v;
    };
    add(V2{0.f, 0.f});
    add(prev[by * g.bw + bx]);
    for (int k = 0; k < 5; ++k) {
        int x = min(max(bx + (k == 1) - (k == 2), 0), g.bw - 1), y = min(max(by + (k == 3) - (k == 4), 0), g.bh - 1);
        add(fwd[y * g.bw + x]);
    }
    // projected: the forward vector where the object sits at phase a
    int cx = bx * BS + BS / 2, cy = by * BS + BS / 2;
    int n0 = n;
    for (int k = 0; k < n0; ++k) {
        int px = (int)floorf((cx - a * cand[k].x) / BS), py = (int)floorf((cy - a * cand[k].y) / BS);
        add(fwd[min(max(py, 0), g.bh - 1) * g.bw + min(max(px, 0), g.bw - 1)]);
    }
    for (int ty = max(0, (cy - T) / TS + 1); ty <= min(g.ty - 1, cy / TS); ++ty)
        for (int tx = max(0, (cx - T) / TS + 1); tx <= min(g.tx - 1, cx / TS); ++tx)
            for (int k = 0; k < PK; ++k) add(pc[(ty * g.tx + tx) * PK + k]);

    float bc = 1e30f;
    V2 bv{0, 0};
    for (int k = 0; k < n; ++k) {
        float c = cost(A, B, bx, by, cand[k], a, lane) + 0.02f * (fabsf(cand[k].x) + fabsf(cand[k].y)) +
                  cons * 144.f * consistency(g, fwd, bx, by, cand[k], a, consCap);
        if (cand[k].x == 0.f && cand[k].y == 0.f) c -= zeroBonus * 144.f;
        if (c < bc) { bc = c; bv = cand[k]; }
    }
    // ½ and ¼ px refine; a zero vector that won with its bonus stays exact
    bool keepZero = bv.x == 0.f && bv.y == 0.f && zeroBonus > 0.f;
    for (float st = 0.5f; st >= 0.25f && !keepZero; st *= 0.5f) {
        V2 c0 = bv;
        for (int k = 0; k < 9; ++k) {
            if (k == 4) continue;
            V2 v{c0.x + st * ((k % 3) - 1), c0.y + st * ((k / 3) - 1)};
            float c = cost(A, B, bx, by, v, a, lane);
            if (c < bc) { bc = c; bv = v; }
        }
    }
    if (lane == 0) out[by * g.bw + bx] = bv;
}

// ------------------------------------------------------------------ clean-up (§4.4)
// Propagation with smoothness: each block also tries the vectors of its 8 neighbours. Cost = match error
// + smooth × the mean distance to the neighbours, each distance capped at smoothCap px (a real object edge
// pays a bounded amount). Fixes blocks on thin lines that matched the next line instead of their own.
__global__ void kPropagate(Geo g, cudaTextureObject_t A, cudaTextureObject_t B, float a, float zeroBonus,
                           float smooth, float smoothCap, float cons, float consCap, const V2* fwd, const V2* in,
                           V2* out) {
    int lane = threadIdx.x, bx = blockIdx.x * blockDim.y + threadIdx.y, by = blockIdx.y;
    if (bx >= g.bw || by >= g.bh) return;
    V2 nb[8], cand[9];
    int nn = 0, n = 0;
    cand[n++] = in[by * g.bw + bx];
    for (int k = 0; k < 9; ++k) {
        int x = bx + k % 3 - 1, y = by + k / 3 - 1;
        if (k == 4 || x < 0 || y < 0 || x >= g.bw || y >= g.bh) continue;
        V2 v = in[y * g.bw + x];
        nb[nn++] = v;
        bool dup = false;
        // within 1 px counts as the same: the errors this pass fixes are many px off
        for (int i = 0; i < n; ++i) dup |= fabsf(cand[i].x - v.x) < 1.f && fabsf(cand[i].y - v.y) < 1.f;
        if (!dup) cand[n++] = v;
    }
    if (n == 1) {   // all neighbours agree: nothing to choose
        if (lane == 0) out[by * g.bw + bx] = cand[0];
        return;
    }
    float bc = 1e30f;
    V2 bv = cand[0];
    for (int k = 0; k < n; ++k) {
        V2 v = cand[k];
        float c = cost(A, B, bx, by, v, a, lane) + 0.02f * (fabsf(v.x) + fabsf(v.y)) +
                  cons * 144.f * consistency(g, fwd, bx, by, v, a, consCap);
        if (v.x == 0.f && v.y == 0.f) c -= zeroBonus * 144.f;
        float sm = 0.f;
        for (int m = 0; m < nn; ++m) sm += fminf(fabsf(v.x - nb[m].x) + fabsf(v.y - nb[m].y), smoothCap);
        c += smooth * 144.f * sm / nn;
        if (c < bc) { bc = c; bv = v; }
    }
    if (lane == 0) out[by * g.bw + bx] = bv;
}

// Vector median: the one of the 9 vectors with the smallest summed distance to the others. Unlike a
// median per component it never builds a vector that no block chose (two motions meeting at an edge).
__global__ void kMedian(Geo g, const V2* in, V2* out) {
    int bx = blockIdx.x * blockDim.x + threadIdx.x, by = blockIdx.y * blockDim.y + threadIdx.y;
    if (bx >= g.bw || by >= g.bh) return;
    V2 v[9];
    int n = 0;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) v[n++] = in[min(max(by + j, 0), g.bh - 1) * g.bw + min(max(bx + i, 0), g.bw - 1)];
    int best = 4;
    float bd = 1e30f;
    for (int k = 0; k < 9; ++k) {
        float d = 0.f;
        for (int m = 0; m < 9; ++m) d += fabsf(v[k].x - v[m].x) + fabsf(v[k].y - v[m].y);
        if (d < bd) { bd = d; best = k; }
    }
    out[by * g.bw + bx] = v[best];
}

// ------------------------------------------------------------------ interpolation (§4.5)
// Keys cubic, separable, 4 × 4 texel fetches.
__device__ float cubic(cudaTextureObject_t t, float x, float y) {
    float fx = floorf(x), fy = floorf(y), tx = x - fx, ty = y - fy;
    auto w = [](float t, float* o) {
        float t2 = t * t, t3 = t2 * t, A = kCubicA;
        o[0] = A * (t3 - 2.f * t2 + t);
        o[1] = (A + 2.f) * t3 - (A + 3.f) * t2 + 1.f;
        o[2] = -(A + 2.f) * t3 + (2.f * A + 3.f) * t2 - A * t;
        o[3] = -A * (t3 - t2);
    };
    float wx[4], wy[4];
    w(tx, wx); w(ty, wy);
    float s = 0.f;
#pragma unroll
    for (int j = 0; j < 4; ++j) {
        float r = 0.f;
#pragma unroll
        for (int i = 0; i < 4; ++i) r += wx[i] * tex2D<float>(t, fx + i - 1 + 0.5f, fy + j - 1 + 0.5f);
        s += wy[j] * r;
    }
    return s;
}
__global__ void kInterp(Geo g, Pic A, Pic B, float a, const V2* vf, Plane oy, Plane ocb, Plane ocr) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= g.w || y >= g.h) return;
    // bilinear blend of the 4 nearest block vectors: no block edges in the picture
    float gx = (x + 0.5f) / BS - 0.5f, gy = (y + 0.5f) / BS - 0.5f;
    int x0 = (int)floorf(gx), y0 = (int)floorf(gy);
    float fx = gx - x0, fy = gy - y0;
    auto at = [&](int i, int j) { return vf[min(max(j, 0), g.bh - 1) * g.bw + min(max(i, 0), g.bw - 1)]; };
    V2 v00 = at(x0, y0), v10 = at(x0 + 1, y0), v01 = at(x0, y0 + 1), v11 = at(x0 + 1, y0 + 1);
    V2 v{(1 - fy) * ((1 - fx) * v00.x + fx * v10.x) + fy * ((1 - fx) * v01.x + fx * v11.x),
         (1 - fy) * ((1 - fx) * v00.y + fx * v10.y) + fy * ((1 - fx) * v01.y + fx * v11.y)};
    float wa = 1.f - a;
    float ax = x - a * v.x, ay = y - a * v.y, bx = x + (1 - a) * v.x, by = y + (1 - a) * v.y;
    oy.d[y * oy.pitch + x] = wa * cubic(A.y.tex, ax, ay) + (1 - wa) * cubic(B.y.tex, bx, by);
    if ((x & 1) == 0) {
        int c = x / 2;
        ocb.d[y * ocb.pitch + c] = wa * cubic(A.cb.tex, ax * 0.5f, ay) + (1 - wa) * cubic(B.cb.tex, bx * 0.5f, by);
        ocr.d[y * ocr.pitch + c] = wa * cubic(A.cr.tex, ax * 0.5f, ay) + (1 - wa) * cubic(B.cr.tex, bx * 0.5f, by);
    }
}
// Plain blend (§4.6); wb = 0 or 1 gives a copy.
__global__ void kBlend(Geo g, Pic A, Pic B, float wb, Plane oy, Plane ocb, Plane ocr) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= g.w || y >= g.h) return;
    oy.d[y * oy.pitch + x] = (1 - wb) * A.y.d[y * A.y.pitch + x] + wb * B.y.d[y * B.y.pitch + x];
    if ((x & 1) == 0) {
        int c = x / 2;
        ocb.d[y * ocb.pitch + c] = (1 - wb) * A.cb.d[y * A.cb.pitch + c] + wb * B.cb.d[y * B.cb.pitch + c];
        ocr.d[y * ocr.pitch + c] = (1 - wb) * A.cr.d[y * A.cr.pitch + c] + wb * B.cr.d[y * B.cr.pitch + c];
    }
}

dim3 grid2(int w, int h, dim3 b) { return dim3((w + b.x - 1) / b.x, (h + b.y - 1) / b.y); }

// ------------------------------------------------------------------ deinterlacing (§4.8)
// A field holds every second line of the picture. The current field's lines are copied; each
// missing line is built from
//   S: the lines above and below in the current field, along the edge direction that matches best;
//   T: the same line in the fields just before and after (they have the other parity);
// mixed by how much the picture moves there: T where it is still (full detail), S where it moves
// (no combing). Motion: the difference of the two fields around the line, and of the same-parity
// fields two fields away against the current field.
struct FieldRefs {
    Plane cur, p1, n1, p2, n2;
    bool hp1, hn1, hp2, hn2;
};

__device__ __forceinline__ float At(const Plane& p, int x, int y) {
    x = min(max(x, 0), p.w - 1);
    y = min(max(y, 0), p.h - 1);
    return p.d[y * p.pitch + x];
}

// Raw motion per missing line pixel (luma), stored by missing-line number j (= line in p1/n1).
__global__ void kFieldMotion(FieldRefs f, int off, float* m, int mw, int mh) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, j = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= mw || j >= mh) return;
    const int y = 2 * j + 1 - off;                                // the missing line in the picture
    const int ja = (y - 1 - off) >> 1, jb = (y + 1 - off) >> 1;   // lines above and below in cur
    const float u = At(f.cur, x, ja < 0 ? jb : ja), d = At(f.cur, x, jb >= f.cur.h ? ja : jb);
    float v = 0.f;
    if (f.hp1 && f.hn1) v = fabsf(At(f.p1, x, j) - At(f.n1, x, j));
    if (f.hp2) v = fmaxf(v, 0.5f * (fabsf(At(f.p2, x, ja) - u) + fabsf(At(f.p2, x, jb) - d)));
    if (f.hn2) v = fmaxf(v, 0.5f * (fabsf(At(f.n2, x, ja) - u) + fabsf(At(f.n2, x, jb) - d)));
    m[j * mw + x] = v;
}

// One plane of the picture. sx: picture x per plane x (1 luma, 2 chroma) to read the luma motion.
__global__ void kDeinterlace(FieldRefs f, int off, const float* m, int mw, int mh, int sx, int radius, float edgeRatio, float edgeMin,
                             float lo, float hi, int mode, Plane out) {
    int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= out.w || y >= out.h) return;
    if (((y - off) & 1) == 0) {   // a line of the current field
        out.d[y * out.pitch + x] = At(f.cur, x, (y - off) >> 1);
        return;
    }
    int ja = (y - 1 - off) >> 1, jb = (y + 1 - off) >> 1;
    if (ja < 0) ja = jb;
    if (jb >= f.cur.h) jb = ja;
    // S: the best edge direction over a 3-pixel window; a slant must beat the vertical clearly.
    float sv = 0.5f * (At(f.cur, x, ja) + At(f.cur, x, jb));
    if (mode != 2) {   // not Bob
        auto cost = [&](int s) {
            float c = 0.f;
            for (int i = -1; i <= 1; ++i) c += fabsf(At(f.cur, x + s + i, ja) - At(f.cur, x - s + i, jb));
            return c;
        };
        const float c0 = cost(0);
        float best = edgeRatio * c0;
        int bs = 0;
        if (c0 >= edgeMin)
            for (int dd = 1; dd <= radius; ++dd)
                for (int sgn = -1; sgn <= 1; sgn += 2) {
                    const int s = sgn * dd;
                    const float c = cost(s) + 4.f * dd;
                    if (c < best) { best = c; bs = s; }
                }
        // Guard: the result stays between the pixels just above and below, so a wrong slant on
        // fine texture cannot invent a value (it falls back towards the line average).
        const float u = At(f.cur, x, ja), d = At(f.cur, x, jb);
        sv = fminf(fmaxf(0.5f * (At(f.cur, x + bs, ja) + At(f.cur, x - bs, jb)), fminf(u, d)), fmaxf(u, d));
    }
    if (mode != 0 || !f.hp1 || !f.hn1) {   // spatial only
        out.d[y * out.pitch + x] = sv;
        return;
    }
    const int j = (y - 1 + off) >> 1;   // the line in p1 and n1
    const float tv = 0.5f * (At(f.p1, x, j) + At(f.n1, x, j));
    // Motion: the largest raw value around (3 lines × 3 luma pixels, more for chroma).
    float mv = 0.f;
    const int lx = x * sx;
    for (int dj = -1; dj <= 1; ++dj) {
        const int jj = min(max(j + dj, 0), mh - 1);
        for (int dx = -1; dx <= sx; ++dx) mv = fmaxf(mv, m[jj * mw + min(max(lx + dx, 0), mw - 1)]);
    }
    const float w = fminf(fmaxf((mv - lo) / (hi - lo), 0.f), 1.f);
    out.d[y * out.pitch + x] = tv + w * (sv - tv);
}

}  // namespace

struct Engine::Impl {
    EngineConfig cfg;
    Geo g{};
    cudaStream_t st = nullptr;
    std::vector<Pic> slots;
    std::vector<Pic> fields;      // input fields (height / 2), interlaced input only
    float* motion = nullptr;      // raw motion per missing-line pixel (§4.8)
    cudaEvent_t dev[2] = {};      // deinterlace timing
    Plane oy, ocb, ocr;
    int lw[LV], lh[LV];
    V2* field[LV] = {};
    V2 *pc = nullptr, *vAssign = nullptr, *vProp = nullptr, *vMedian = nullptr, *prev = nullptr;
    float *tileA = nullptr, *tileB = nullptr;
    cufftComplex *specA = nullptr, *specB = nullptr;
    cufftHandle planR2C = 0, planC2R = 0;
    uint8_t* staging = nullptr;   // v210 or 16-bit planar, both directions
    size_t stagingBytes = 0;
    cudaEvent_t ev[5] = {};
    bool timed = false;           // the last convert() ran the motion path

    void checkSlot(int s) const {
        if (s < 0 || s >= (int)slots.size()) throw std::out_of_range("engine slot " + std::to_string(s));
    }
    void checkField(int s) const {
        if (s < 0 || s >= (int)fields.size()) throw std::out_of_range("engine field slot " + std::to_string(s));
    }
    void buildPyramid(Pic& p) {
        dim3 b(16, 16);
        for (int l = 1; l < LV; ++l) kDown2<<<grid2(p.pyr[l].w, p.pyr[l].h, b), b, 0, st>>>(p.pyr[l - 1], p.pyr[l]);
        CK(cudaGetLastError());
    }
};

Engine::Engine(const EngineConfig& cfg) : d_(std::make_unique<Impl>()) {
    if (cfg.width % 6 != 0) throw std::invalid_argument("width must be a multiple of 6");
    if (cfg.width < T || cfg.height < T) throw std::invalid_argument("picture smaller than a phase-correlation tile");
    Impl& d = *d_;
    d.cfg = cfg;
    CK(cudaSetDevice(cfg.device));
    // Wait for the GPU asleep, not by spinning: the default spin costs one CPU core for the whole
    // GPU time of every picture. Only fails when the device is already in use in this process
    // (then the default stays); clear that error so later checks don't see it.
    if (cudaSetDeviceFlags(cudaDeviceScheduleBlockingSync) != cudaSuccess) cudaGetLastError();
    CK(cudaStreamCreateWithFlags(&d.st, cudaStreamNonBlocking));
    Geo& g = d.g;
    g.w = cfg.width; g.h = cfg.height; g.cw = cfg.width / 2;
    g.bw = g.w / BS; g.bh = (g.h + BS - 1) / BS;
    g.tx = (g.w - T) / TS + 1; g.ty = (g.h - T) / TS + 1; g.nt = g.tx * g.ty;

    d.slots.resize(cfg.slots);
    for (Pic& p : d.slots) {
        p.y = makePlane(g.w, g.h); p.cb = makePlane(g.cw, g.h); p.cr = makePlane(g.cw, g.h);
        p.pyr[0] = p.y;
        for (int l = 1; l < LV; ++l) p.pyr[l] = makePlane(g.w >> l, (g.h + (1 << l) - 1) >> l);
    }
    if (cfg.fieldSlots > 0 && g.h % 2 != 0) throw std::invalid_argument("interlaced pictures need an even height");
    d.fields.resize(cfg.fieldSlots);
    for (Pic& f : d.fields) { f.y = makePlane(g.w, g.h / 2); f.cb = makePlane(g.cw, g.h / 2); f.cr = makePlane(g.cw, g.h / 2); }
    if (cfg.fieldSlots > 0) CK(cudaMalloc(&d.motion, (size_t)g.w * (g.h / 2) * sizeof(float)));
    for (auto& e : d.dev) CK(cudaEventCreate(&e));
    d.oy = makePlane(g.w, g.h); d.ocb = makePlane(g.cw, g.h); d.ocr = makePlane(g.cw, g.h);
    for (int l = 0; l < LV; ++l) {
        d.lw[l] = (g.w >> l) / BS;
        d.lh[l] = ((g.h >> l) + BS - 1) / BS;
        CK(cudaMalloc(&d.field[l], (size_t)d.lw[l] * d.lh[l] * sizeof(V2)));
    }
    const size_t nb = (size_t)g.bw * g.bh * sizeof(V2);
    CK(cudaMalloc(&d.pc, (size_t)g.nt * PK * sizeof(V2)));
    CK(cudaMalloc(&d.vAssign, nb));
    CK(cudaMalloc(&d.vProp, nb));
    CK(cudaMalloc(&d.vMedian, nb));
    CK(cudaMalloc(&d.prev, nb));
    CK(cudaMemset(d.prev, 0, nb));
    CK(cudaMalloc(&d.tileA, (size_t)g.nt * T * T * sizeof(float)));
    CK(cudaMalloc(&d.tileB, (size_t)g.nt * T * T * sizeof(float)));
    CK(cudaMalloc(&d.specA, (size_t)g.nt * NF * sizeof(cufftComplex)));
    CK(cudaMalloc(&d.specB, (size_t)g.nt * NF * sizeof(cufftComplex)));
    int dims[2] = {T, T};
    checkFft(cufftPlanMany(&d.planR2C, 2, dims, nullptr, 1, T * T, nullptr, 1, NF, CUFFT_R2C, g.nt), "plan R2C");
    checkFft(cufftPlanMany(&d.planC2R, 2, dims, nullptr, 1, NF, nullptr, 1, T * T, CUFFT_C2R, g.nt), "plan C2R");
    checkFft(cufftSetStream(d.planR2C, d.st), "stream");
    checkFft(cufftSetStream(d.planC2R, d.st), "stream");
    d.stagingBytes = std::max(v210Stride(g.w) * g.h, (size_t)g.w * g.h * 2 * sizeof(uint16_t));
    CK(cudaMalloc(&d.staging, d.stagingBytes));
    for (auto& e : d.ev) CK(cudaEventCreate(&e));
}

Engine::~Engine() {
    Impl& d = *d_;
    cudaStreamSynchronize(d.st);
    for (auto& e : d.ev) if (e) cudaEventDestroy(e);
    for (auto& e : d.dev) if (e) cudaEventDestroy(e);
    if (d.motion) cudaFree(d.motion);
    for (Pic& f : d.fields) { freePlane(f.y); freePlane(f.cb); freePlane(f.cr); }
    if (d.planR2C) cufftDestroy(d.planR2C);
    if (d.planC2R) cufftDestroy(d.planC2R);
    for (void* p : {(void*)d.pc, (void*)d.vAssign, (void*)d.vProp, (void*)d.vMedian, (void*)d.prev, (void*)d.tileA, (void*)d.tileB,
                    (void*)d.specA, (void*)d.specB, (void*)d.staging})
        if (p) cudaFree(p);
    for (auto* f : d.field) if (f) cudaFree(f);
    for (Pic& p : d.slots) {
        freePlane(p.cb); freePlane(p.cr);
        for (auto& l : p.pyr) freePlane(l);   // pyr[0] is y
    }
    freePlane(d.oy); freePlane(d.ocb); freePlane(d.ocr);
    if (d.st) cudaStreamDestroy(d.st);
}

bool Engine::deviceAvailable(int device, std::string* name) {
    int n = 0;
    if (cudaGetDeviceCount(&n) != cudaSuccess || device < 0 || device >= n) return false;
    cudaDeviceProp p{};
    if (cudaGetDeviceProperties(&p, device) != cudaSuccess) return false;
    if (name) *name = p.name;
    return true;
}

std::string Engine::cudaVersions() {
    int drv = 0, rt = 0;
    cudaDriverGetVersion(&drv);
    cudaRuntimeGetVersion(&rt);
    auto v = [](int x) { return std::to_string(x / 1000) + "." + std::to_string(x % 1000 / 10); };
    return "driver " + v(drv) + ", runtime " + v(rt);
}

void Engine::uploadV210(int slot, const uint8_t* src, size_t stride) {
    Impl& d = *d_;
    d.checkSlot(slot);
    const Geo& g = d.g;
    const size_t ds = v210Stride(g.w);
    CK(cudaMemcpy2DAsync(d.staging, ds, src, stride, ds, g.h, cudaMemcpyHostToDevice, d.st));
    Pic& p = d.slots[slot];
    kUnpackV210<<<dim3((g.w / 6 + 63) / 64, g.h), 64, 0, d.st>>>((const uint32_t*)d.staging, ds / 4, g.w, g.h, p.y, p.cb, p.cr);
    CK(cudaGetLastError());
    d.buildPyramid(p);
}

void Engine::uploadPlanar(int slot, const uint16_t* y, const uint16_t* cb, const uint16_t* cr) {
    Impl& d = *d_;
    d.checkSlot(slot);
    const Geo& g = d.g;
    const size_t ny = (size_t)g.w * g.h, nc = (size_t)g.cw * g.h;
    uint16_t* s = (uint16_t*)d.staging;
    CK(cudaMemcpyAsync(s, y, ny * 2, cudaMemcpyHostToDevice, d.st));
    CK(cudaMemcpyAsync(s + ny, cb, nc * 2, cudaMemcpyHostToDevice, d.st));
    CK(cudaMemcpyAsync(s + ny + nc, cr, nc * 2, cudaMemcpyHostToDevice, d.st));
    Pic& p = d.slots[slot];
    dim3 b(32, 8);
    kFromU16<<<grid2(g.w, g.h, b), b, 0, d.st>>>(s, p.y);
    kFromU16<<<grid2(g.cw, g.h, b), b, 0, d.st>>>(s + ny, p.cb);
    kFromU16<<<grid2(g.cw, g.h, b), b, 0, d.st>>>(s + ny + nc, p.cr);
    CK(cudaGetLastError());
    d.buildPyramid(p);
}

void Engine::uploadFieldV210(int fslot, const uint8_t* src, size_t stride) {
    Impl& d = *d_;
    d.checkField(fslot);
    const Geo& g = d.g;
    const int fh = g.h / 2;
    const size_t ds = v210Stride(g.w);
    CK(cudaMemcpy2DAsync(d.staging, ds, src, stride, ds, fh, cudaMemcpyHostToDevice, d.st));
    Pic& f = d.fields[fslot];
    kUnpackV210<<<dim3((g.w / 6 + 63) / 64, fh), 64, 0, d.st>>>((const uint32_t*)d.staging, ds / 4, g.w, fh, f.y, f.cb, f.cr);
    CK(cudaGetLastError());
}

void Engine::uploadFieldPlanar(int fslot, const uint16_t* y, const uint16_t* cb, const uint16_t* cr) {
    Impl& d = *d_;
    d.checkField(fslot);
    const Geo& g = d.g;
    const int fh = g.h / 2;
    const size_t ny = (size_t)g.w * fh, nc = (size_t)g.cw * fh;
    uint16_t* s = (uint16_t*)d.staging;
    CK(cudaMemcpyAsync(s, y, ny * 2, cudaMemcpyHostToDevice, d.st));
    CK(cudaMemcpyAsync(s + ny, cb, nc * 2, cudaMemcpyHostToDevice, d.st));
    CK(cudaMemcpyAsync(s + ny + nc, cr, nc * 2, cudaMemcpyHostToDevice, d.st));
    Pic& f = d.fields[fslot];
    dim3 b(32, 8);
    kFromU16<<<grid2(g.w, fh, b), b, 0, d.st>>>(s, f.y);
    kFromU16<<<grid2(g.cw, fh, b), b, 0, d.st>>>(s + ny, f.cb);
    kFromU16<<<grid2(g.cw, fh, b), b, 0, d.st>>>(s + ny + nc, f.cr);
    CK(cudaGetLastError());
}

void Engine::deinterlace(int dst, int cur, bool top, int prev1, int next1, int prev2, int next2, Deinterlace mode) {
    Impl& d = *d_;
    d.checkSlot(dst);
    d.checkField(cur);
    for (int f : {prev1, next1, prev2, next2})
        if (f != -1) d.checkField(f);
    const Geo& g = d.g;
    const int off = top ? 0 : 1, mw = g.w, mh = g.h / 2;
    auto refs = [&](Plane Pic::*plane) {
        FieldRefs r{};
        r.cur = d.fields[cur].*plane;
        r.hp1 = prev1 >= 0; r.hn1 = next1 >= 0; r.hp2 = prev2 >= 0; r.hn2 = next2 >= 0;
        r.p1 = r.hp1 ? d.fields[prev1].*plane : r.cur;
        r.n1 = r.hn1 ? d.fields[next1].*plane : r.cur;
        r.p2 = r.hp2 ? d.fields[prev2].*plane : r.cur;
        r.n2 = r.hn2 ? d.fields[next2].*plane : r.cur;
        return r;
    };
    const int m = mode == Deinterlace::Adaptive ? 0 : mode == Deinterlace::Edge ? 1 : 2;
    Pic& out = d.slots[dst];
    dim3 b16(16, 16);
    CK(cudaEventRecord(d.dev[0], d.st));
    if (m == 0) kFieldMotion<<<grid2(mw, mh, b16), b16, 0, d.st>>>(refs(&Pic::y), off, d.motion, mw, mh);
    kDeinterlace<<<grid2(g.w, g.h, b16), b16, 0, d.st>>>(refs(&Pic::y), off, d.motion, mw, mh, 1, d.cfg.edgeRadius, d.cfg.edgeRatio, d.cfg.edgeMin, d.cfg.motionLo,
                                                          d.cfg.motionHi, m, out.y);
    const int cr = std::max(1, d.cfg.edgeRadius / 2);
    kDeinterlace<<<grid2(g.cw, g.h, b16), b16, 0, d.st>>>(refs(&Pic::cb), off, d.motion, mw, mh, 2, cr, d.cfg.edgeRatio, d.cfg.edgeMin, d.cfg.motionLo, d.cfg.motionHi, m, out.cb);
    kDeinterlace<<<grid2(g.cw, g.h, b16), b16, 0, d.st>>>(refs(&Pic::cr), off, d.motion, mw, mh, 2, cr, d.cfg.edgeRatio, d.cfg.edgeMin, d.cfg.motionLo, d.cfg.motionHi, m, out.cr);
    CK(cudaEventRecord(d.dev[1], d.st));
    CK(cudaGetLastError());
    d.buildPyramid(out);
}

float Engine::lastDeinterlaceMs() const {
    const Impl& d = *d_;
    float ms = 0.f;
    CK(cudaEventSynchronize(d.dev[1]));
    CK(cudaEventElapsedTime(&ms, d.dev[0], d.dev[1]));
    return ms;
}

void Engine::convert(int a, int b, float alpha, Mode mode) {
    Impl& d = *d_;
    d.checkSlot(a);
    d.checkSlot(b);
    const Geo& g = d.g;
    Pic& A = d.slots[a];
    Pic& B = d.slots[b];
    dim3 b16(16, 16), b8(16, 8);
    if (mode != Mode::Motion) {
        float wb = mode == Mode::Blend ? alpha : (alpha < 0.5f ? 0.f : 1.f);
        kBlend<<<grid2(g.w, g.h, b16), b16, 0, d.st>>>(g, A, B, wb, d.oy, d.ocb, d.ocr);
        CK(cudaGetLastError());
        d.timed = false;
        return;
    }
    CK(cudaEventRecord(d.ev[0], d.st));
    for (int l = LV - 1; l >= 0; --l) {
        bool top = l == LV - 1;
        kBlockSearch<<<grid2(d.lw[l], d.lh[l], b8), b8, 0, d.st>>>(A.pyr[l].tex, B.pyr[l].tex, d.lw[l], d.lh[l],
                                                                  top ? nullptr : d.field[l + 1], top ? 0 : d.lw[l + 1],
                                                                  top ? 0 : d.lh[l + 1], top ? d.cfg.coarseRange : 1, d.field[l]);
    }
    CK(cudaEventRecord(d.ev[1], d.st));
    kTileLoad<<<g.nt, 256, 0, d.st>>>(A.y, g.tx, d.tileA);
    kTileLoad<<<g.nt, 256, 0, d.st>>>(B.y, g.tx, d.tileB);
    checkFft(cufftExecR2C(d.planR2C, d.tileA, d.specA), "R2C");
    checkFft(cufftExecR2C(d.planR2C, d.tileB, d.specB), "R2C");
    kCross<<<(g.nt * NF + 255) / 256, 256, 0, d.st>>>(d.specA, d.specB, g.nt * NF);
    checkFft(cufftExecC2R(d.planC2R, d.specA, d.tileA), "C2R");
    kPeaks<<<g.nt, 256, 0, d.st>>>(d.tileA, d.pc);
    CK(cudaEventRecord(d.ev[2], d.st));
    kAssign<<<dim3((g.bw + 3) / 4, g.bh), dim3(32, 4), 0, d.st>>>(g, A.y.tex, B.y.tex, alpha, d.cfg.zeroBonus, d.cfg.cons,
                                                                  d.cfg.consCap, d.field[0], d.pc, d.prev, d.vAssign);
    const V2* field = d.vAssign;
    for (int i = 0; i < d.cfg.propagate; ++i) {   // ping-pong between vProp and vAssign
        V2* dst = i % 2 == 0 ? d.vProp : d.vAssign;
        kPropagate<<<dim3((g.bw + 3) / 4, g.bh), dim3(32, 4), 0, d.st>>>(g, A.y.tex, B.y.tex, alpha, d.cfg.zeroBonus,
                                                                          d.cfg.smooth, d.cfg.smoothCap, d.cfg.cons, d.cfg.consCap,
                                                                          d.field[0], field, dst);
        field = dst;
    }
    kMedian<<<grid2(g.bw, g.bh, b8), b8, 0, d.st>>>(g, field, d.vMedian);
    CK(cudaEventRecord(d.ev[3], d.st));
    kInterp<<<grid2(g.w, g.h, b16), b16, 0, d.st>>>(g, A, B, alpha, d.vMedian, d.oy, d.ocb, d.ocr);
    CK(cudaMemcpyAsync(d.prev, d.vMedian, (size_t)g.bw * g.bh * sizeof(V2), cudaMemcpyDeviceToDevice, d.st));
    CK(cudaEventRecord(d.ev[4], d.st));
    CK(cudaGetLastError());
    d.timed = true;
}

void Engine::downloadV210(uint8_t* dst, size_t stride) {
    Impl& d = *d_;
    const Geo& g = d.g;
    const size_t ds = v210Stride(g.w);
    kPackV210<<<dim3((g.w / 6 + 63) / 64, g.h), 64, 0, d.st>>>(d.oy, d.ocb, d.ocr, g.w, g.h, (uint32_t*)d.staging, ds / 4);
    CK(cudaGetLastError());
    CK(cudaMemcpy2DAsync(dst, stride, d.staging, ds, ds, g.h, cudaMemcpyDeviceToHost, d.st));
    CK(cudaStreamSynchronize(d.st));
}

void Engine::downloadPlanar(uint16_t* y, uint16_t* cb, uint16_t* cr) {
    Impl& d = *d_;
    const Geo& g = d.g;
    const size_t ny = (size_t)g.w * g.h, nc = (size_t)g.cw * g.h;
    uint16_t* s = (uint16_t*)d.staging;
    dim3 b(32, 8);
    kToU16<<<grid2(g.w, g.h, b), b, 0, d.st>>>(d.oy, s);
    kToU16<<<grid2(g.cw, g.h, b), b, 0, d.st>>>(d.ocb, s + ny);
    kToU16<<<grid2(g.cw, g.h, b), b, 0, d.st>>>(d.ocr, s + ny + nc);
    CK(cudaGetLastError());
    CK(cudaMemcpyAsync(y, s, ny * 2, cudaMemcpyDeviceToHost, d.st));
    CK(cudaMemcpyAsync(cb, s + ny, nc * 2, cudaMemcpyDeviceToHost, d.st));
    CK(cudaMemcpyAsync(cr, s + ny + nc, nc * 2, cudaMemcpyDeviceToHost, d.st));
    CK(cudaStreamSynchronize(d.st));
}

StageTimes Engine::lastTimes() const {
    const Impl& d = *d_;
    StageTimes t;
    if (!d.timed) return t;
    CK(cudaEventSynchronize(d.ev[4]));
    float* out[4] = {&t.search, &t.phase, &t.assign, &t.interp};
    for (int s = 0; s < 4; ++s) CK(cudaEventElapsedTime(out[s], d.ev[s], d.ev[s + 1]));
    return t;
}

void Engine::setZeroBonus(float v) { d_->cfg.zeroBonus = v; }

}  // namespace frc
