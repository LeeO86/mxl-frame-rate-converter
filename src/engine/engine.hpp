#pragma once
// The CUDA engine (SPECIFICATION §4). It keeps a ring of input pictures on the GPU and builds one
// output picture at a time from two of them. Not thread-safe: one converter thread owns it.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace frc {

enum class Mode { Motion, Blend, Nearest };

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
