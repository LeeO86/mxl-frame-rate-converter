#pragma once
// The CUDA engine (SPECIFICATION §4). It keeps a ring of input pictures on the GPU and builds one
// output picture at a time from two of them. Not thread-safe: one converter thread owns it.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace frc {

enum class Mode { Motion, Blend, Nearest };

// How a field becomes a full picture (§4.8). Adaptive: the other fields' lines where the picture
// is still, lines interpolated along edges where it moves. Bob and Edge: spatial only (line average,
// edge-directed), for comparison and when the neighbour fields are missing.
enum class Deinterlace { Adaptive, Edge, Bob };

struct EngineConfig {
    int width = 1920;
    int height = 1080;
    int slots = 6;            // input pictures kept on the GPU
    int device = 0;           // CUDA device index
    float zeroBonus = 1.5f;   // cost bonus of the zero vector, per pixel in 10-bit codes (§4.3)
    int propagate = 2;        // propagation passes with smoothness (§4.4)
    float smooth = 5.f;       // smoothness weight, per pixel and px of distance to a neighbour
    float smoothCap = 8.f;    // px: a larger distance to a neighbour costs the same
    float cons = 0.15f;       // weight of the consistency with the forward field, per pixel and px
    float consCap = 64.f;     // px: a larger distance costs the same
    int coarseRange = 8;      // ± px of the full search at the top pyramid level (§4.1, 1/16 scale)
    int fieldSlots = 0;       // input fields kept on the GPU (interlaced input, §4.8)
    float motionLo = 8.f;     // deinterlacer: field difference (10-bit codes) still counted as still
    float motionHi = 32.f;    // and from where the picture counts as moving
    int edgeRadius = 2;       // deinterlacer: edge directions tried, ± px per line
    float edgeRatio = 0.2f;   // a slant must cost less than this part of the vertical's cost
    float edgeMin = 40.f;     // and the vertical must cost this much (3 pixels, 10-bit codes): a real edge
};

// GPU time of the last convert(), in ms.
struct StageTimes {
    float search = 0, phase = 0, assign = 0, interp = 0;
    float total() const { return search + phase + assign + interp; }
};

class Engine {
public:
    explicit Engine(const EngineConfig& cfg);   // throws std::runtime_error without a usable device
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // True when the device exists; fills its name.
    static bool deviceAvailable(int device, std::string* name = nullptr);
    // "driver 12.4, runtime 12.6" (GET /api/v1/info).
    static std::string cudaVersions();

    // Load an input picture into a ring slot (also builds its luma pyramid).
    void uploadV210(int slot, const uint8_t* src, size_t stride);
    void uploadPlanar(int slot, const uint16_t* y, const uint16_t* cb, const uint16_t* cr);

    // Load an input field (height / 2 lines) into a field slot.
    void uploadFieldV210(int fslot, const uint8_t* src, size_t stride);
    void uploadFieldPlanar(int fslot, const uint16_t* y, const uint16_t* cb, const uint16_t* cr);
    // Build the full picture at the time of field `cur` into picture slot `dst` (with its pyramid).
    // top: the field holds lines 0, 2, 4 … prev1/next1 are the fields just before and after it (the
    // other parity), prev2/next2 two fields away (the same parity); -1 when not there.
    void deinterlace(int dst, int cur, bool top, int prev1, int next1, int prev2, int next2, Deinterlace mode);
    // GPU time of the last deinterlace(), in ms.
    float lastDeinterlaceMs() const;

    // Build the output picture between slots a and b at phase alpha (0 = a, 1 = b).
    void convert(int a, int b, float alpha, Mode mode);

    // Fetch the last output picture (codes clamped to 4..1019).
    void downloadV210(uint8_t* dst, size_t stride);
    void downloadPlanar(uint16_t* y, uint16_t* cb, uint16_t* cr);

    StageTimes lastTimes() const;
    void setZeroBonus(float v);

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}  // namespace frc
