// GPU tests of the engine. Exit 77 (skipped) when there is no CUDA device.
#include "engine/engine.hpp"
#include "engine/v210.hpp"
#include "synthetic.hpp"

#include <algorithm>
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

    // Deinterlacing (§4.8): a still picture split into fields comes back bit-exact (the missing lines
    // come from the neighbour fields); without neighbours the line average stays close.
    {
        frc::EngineConfig dc;
        dc.slots = 1;
        dc.fieldSlots = 5;
        frc::Engine de(dc);
        frc::synth::render(10, w, h, 0.0, ay, acb, acr);
        const int fh = h / 2;
        std::vector<uint16_t> top(w * fh), topc(cw * fh), topr(cw * fh), bot(w * fh), botc(cw * fh), botr(cw * fh);
        for (int j = 0; j < fh; ++j) {
            std::copy_n(ay.begin() + (2 * j) * w, w, top.begin() + j * w);
            std::copy_n(acb.begin() + (2 * j) * cw, cw, topc.begin() + j * cw);
            std::copy_n(acr.begin() + (2 * j) * cw, cw, topr.begin() + j * cw);
            std::copy_n(ay.begin() + (2 * j + 1) * w, w, bot.begin() + j * w);
            std::copy_n(acb.begin() + (2 * j + 1) * cw, cw, botc.begin() + j * cw);
            std::copy_n(acr.begin() + (2 * j + 1) * cw, cw, botr.begin() + j * cw);
        }
        // fields t−2 … t+2 with t a top field: top, bottom, top, bottom, top
        for (int k = 0; k < 5; ++k) {
            if (k % 2 == 0) de.uploadFieldPlanar(k, top.data(), topc.data(), topr.data());
            else de.uploadFieldPlanar(k, bot.data(), botc.data(), botr.data());
        }
        de.deinterlace(0, 2, true, 1, 3, 0, 4, frc::Deinterlace::Adaptive);
        de.convert(0, 0, 0.f, frc::Mode::Nearest);
        de.downloadPlanar(oy.data(), ocb.data(), ocr.data());
        check(oy == ay && ocb == acb && ocr == acr, "deinterlace: a still picture comes back bit-exact");
        std::printf("      deinterlace: %.2f ms\n", de.lastDeinterlaceMs());
        de.deinterlace(0, 1, false, -1, -1, -1, -1, frc::Deinterlace::Adaptive);   // bottom field alone
        de.convert(0, 0, 0.f, frc::Mode::Nearest);
        de.downloadPlanar(oy.data(), ocb.data(), ocr.data());
        const double p = frc::synth::psnr(oy, ay, w, h);
        std::printf("      one field alone: %.2f dB\n", p);
        check(p > 30.0, "deinterlace: one field alone (no neighbours) > 30 dB");
    }

    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
