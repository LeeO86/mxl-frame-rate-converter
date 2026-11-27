// GPU tests of the engine. Exit 77 (skipped) when there is no CUDA device.
#include "engine/engine.hpp"
#include "engine/v210.hpp"
#include "synthetic.hpp"

#include <cstdio>
#include <random>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}
}  // namespace

int main() {
    std::string name;
    if (!frc::Engine::deviceAvailable(0, &name)) { std::puts("no CUDA device: skipped"); return 77; }
    std::printf("device: %s\n", name.c_str());
    const int w = 1920, h = 1080, cw = w / 2;
    frc::EngineConfig cfg;
    cfg.slots = 2;
    frc::Engine engine(cfg);

    // v210 through the GPU: blend at alpha 0 gives the input bytes back
    {
        std::mt19937 rng(1);
        std::uniform_int_distribution<int> code(4, 1019);
        std::vector<uint16_t> y(w * h), cb(cw * h), cr(cw * h);
        for (auto& v : y) v = code(rng);
        for (auto& v : cb) v = code(rng);
        for (auto& v : cr) v = code(rng);
        const size_t stride = frc::v210Stride(w);
        std::vector<uint8_t> in(stride * h), out(stride * h);
        frc::v210Pack(y.data(), cb.data(), cr.data(), w, h, in.data(), stride);
        engine.uploadV210(0, in.data(), stride);
        engine.uploadV210(1, in.data(), stride);
        engine.convert(0, 1, 0.f, frc::Mode::Blend);
        engine.downloadV210(out.data(), stride);
        check(in == out, "v210 upload and download are bit-exact");
    }

    std::vector<uint16_t> ay, acb, acr, by, bcb, bcr, gy, gcb, gcr;
    std::vector<uint16_t> oy(w * h), ocb(cw * h), ocr(cw * h);
    frc::synth::render(10, w, h, 9.7, ay, acb, acr);
    frc::synth::render(12, w, h, 9.7, by, bcb, bcr);
    frc::synth::render(11, w, h, 9.7, gy, gcb, gcr);
    engine.uploadPlanar(0, ay.data(), acb.data(), acr.data());
    engine.uploadPlanar(1, by.data(), bcb.data(), bcr.data());

    engine.convert(0, 1, 0.f, frc::Mode::Motion);
    engine.downloadPlanar(oy.data(), ocb.data(), ocr.data());
    check(oy == ay && ocb == acb, "motion at alpha 0 is picture A");

    engine.convert(0, 1, 0.5f, frc::Mode::Blend);
    engine.downloadPlanar(oy.data(), ocb.data(), ocr.data());
    double pBlend = frc::synth::psnr(oy, gy, w, h);
    engine.convert(0, 1, 0.5f, frc::Mode::Motion);
    engine.downloadPlanar(oy.data(), ocb.data(), ocr.data());
    double pMotion = frc::synth::psnr(oy, gy, w, h);
    std::printf("      moving scene: blend %.2f dB, motion %.2f dB, %.2f ms\n", pBlend, pMotion, engine.lastTimes().total());
    check(pMotion > 40.0 && pMotion > pBlend + 10.0, "moving scene: motion > 40 dB and 10 dB better than blend");

    frc::synth::render(10, w, h, 0.0, ay, acb, acr);   // still background, only the rectangle moves
    engine.uploadPlanar(0, ay.data(), acb.data(), acr.data());
    engine.uploadPlanar(1, ay.data(), acb.data(), acr.data());
    engine.convert(0, 1, 0.5f, frc::Mode::Motion);
    engine.downloadPlanar(oy.data(), ocb.data(), ocr.data());
    check(oy == ay && ocb == acb && ocr == acr, "two equal pictures give the same picture, bit-exact");

    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
