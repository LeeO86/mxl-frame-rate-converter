// mxl-frc-eval: quality and speed of the engine (SPECIFICATION §4.7).
// Drops every second picture of a 59.94p (or 60p) clip, rebuilds it at alpha 0.5 from its two
// neighbours and compares it with the real one. The motion is twice the real 59.94 → 50 case, the
// same as 29.97 → 59.94. --step N keeps every Nth picture and rebuilds the N − 1 between them at
// alpha 1/N … (N−1)/N (step 3 from 60p: the frame steps of 20p, slower than 25p).
//
// --deinterlace instead splits each picture into its field (picture k keeps its even lines when k
// is even, else its odd lines: an interlaced signal at the clip's picture rate as field rate),
// rebuilds the full picture from the fields and compares it with the real one, for the line average
// (bob), the edge-directed spatial path and the motion-adaptive deinterlacer (§4.8).
//
//   mxl-frc-eval [options] clip.yuv     raw yuv422p10le
//   mxl-frc-eval [options] --synthetic  built-in moving scene
#include "engine/engine.hpp"
#include "synthetic.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct Pic {
    std::vector<uint16_t> y, cb, cr;
};

void usage() {
    std::puts("usage: mxl-frc-eval [--frames N] [--width W] [--height H] [--zero-bonus F] [--device D]\n"
              "                    [--propagate N] [--smooth F] [--smooth-cap PX] [--cons F] [--cons-cap PX]\n"
              "                    [--step N] [--coarse-range PX] [--dump T DIR] [--verbose] (clip.yuv | --synthetic)\n"
              "       mxl-frc-eval --deinterlace [--motion-lo F] [--motion-hi F] [--edge-radius N] [--edge-ratio F] [--edge-min F] [--frames N] [--device D] clip.yuv\n"
              "  clip.yuv: raw yuv422p10le (ffmpeg -pix_fmt yuv422p10le -f rawvideo)\n"
              "  --dump T DIR: write the original, blend and motion pictures of test T as raw files");
}

bool readPic(FILE* f, long index, int w, int h, Pic& p) {
    const size_t ny = (size_t)w * h, nc = ny / 2;
    p.y.resize(ny); p.cb.resize(nc); p.cr.resize(nc);
    if (std::fseek(f, (long)(index * (ny + 2 * nc) * 2), SEEK_SET) != 0) return false;
    return std::fread(p.y.data(), 2, ny, f) == ny && std::fread(p.cb.data(), 2, nc, f) == nc &&
           std::fread(p.cr.data(), 2, nc, f) == nc;
}

void writePic(const std::string& path, const Pic& p) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) throw std::runtime_error("cannot write " + path);
    std::fwrite(p.y.data(), 2, p.y.size(), f);
    std::fwrite(p.cb.data(), 2, p.cb.size(), f);
    std::fwrite(p.cr.data(), 2, p.cr.size(), f);
    std::fclose(f);
}

// The field of picture p: its even lines (top) or odd lines.
void fieldOf(const Pic& p, int w, int h, bool top, Pic& f) {
    const int fh = h / 2, cw = w / 2;
    f.y.resize((size_t)w * fh); f.cb.resize((size_t)cw * fh); f.cr.resize((size_t)cw * fh);
    for (int j = 0; j < fh; ++j) {
        const int y = 2 * j + (top ? 0 : 1);
        std::copy_n(p.y.begin() + (size_t)y * w, w, f.y.begin() + (size_t)j * w);
        std::copy_n(p.cb.begin() + (size_t)y * cw, cw, f.cb.begin() + (size_t)j * cw);
        std::copy_n(p.cr.begin() + (size_t)y * cw, cw, f.cr.begin() + (size_t)j * cw);
    }
}

}  // namespace

int main(int argc, char** argv) {
    int frames = 41, w = 1920, h = 1080, device = 0, dumpT = -1;
    float zeroBonus = 1.5f, smooth = 5.f, smoothCap = 8.f, cons = 0.15f, consCap = 64.f;
    int propagate = 2, step = 2, coarseRange = 8;
    bool synthetic = false, verbose = false, deint = false;
    float motionLo = 8.f, motionHi = 32.f, edgeRatio = 0.2f, edgeMin = 40.f;
    int edgeRadius = 2;
    std::string clip, dumpDir;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> const char* {
            if (i + 1 >= argc) { usage(); std::exit(2); }
            return argv[++i];
        };
        if (a == "--frames") frames = std::atoi(next());
        else if (a == "--width") w = std::atoi(next());
        else if (a == "--height") h = std::atoi(next());
        else if (a == "--zero-bonus") zeroBonus = (float)std::atof(next());
        else if (a == "--propagate") propagate = std::atoi(next());
        else if (a == "--smooth") smooth = (float)std::atof(next());
        else if (a == "--smooth-cap") smoothCap = (float)std::atof(next());
        else if (a == "--cons") cons = (float)std::atof(next());
        else if (a == "--cons-cap") consCap = (float)std::atof(next());
        else if (a == "--device") device = std::atoi(next());
        else if (a == "--step") step = std::max(2, std::atoi(next()));
        else if (a == "--coarse-range") coarseRange = std::atoi(next());
        else if (a == "--dump") { dumpT = std::atoi(next()); dumpDir = next(); }
        else if (a == "--synthetic") synthetic = true;
        else if (a == "--deinterlace") deint = true;
        else if (a == "--motion-lo") motionLo = (float)std::atof(next());
        else if (a == "--motion-hi") motionHi = (float)std::atof(next());
        else if (a == "--edge-radius") edgeRadius = std::atoi(next());
        else if (a == "--edge-ratio") edgeRatio = (float)std::atof(next());
        else if (a == "--edge-min") edgeMin = (float)std::atof(next());
        else if (a == "--verbose") verbose = true;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (!a.empty() && a[0] != '-') clip = a;
        else { usage(); return 2; }
    }
    if (!synthetic && clip.empty()) { usage(); return 2; }
    FILE* f = nullptr;
    if (!synthetic && !(f = std::fopen(clip.c_str(), "rb"))) { std::fprintf(stderr, "cannot open %s\n", clip.c_str()); return 1; }

    try {
        frc::EngineConfig cfg;
        cfg.width = w; cfg.height = h; cfg.slots = 2; cfg.device = device; cfg.zeroBonus = zeroBonus;
        cfg.propagate = propagate; cfg.smooth = smooth; cfg.smoothCap = smoothCap;
        cfg.cons = cons; cfg.consCap = consCap; cfg.coarseRange = coarseRange;
        cfg.fieldSlots = deint ? 5 : 0;
        cfg.motionLo = motionLo; cfg.motionHi = motionHi; cfg.edgeRadius = edgeRadius; cfg.edgeRatio = edgeRatio; cfg.edgeMin = edgeMin;
        frc::Engine engine(cfg);
        auto load = [&](int index, Pic& p) {
            if (synthetic) { frc::synth::render(index, w, h, 9.7, p.y, p.cb, p.cr); return true; }
            return readPic(f, index, w, h, p);
        };
        if (deint) {
            // Fields t-2 … t+2 in field slots 0 … 4; the picture t is the reference.
            const frc::Deinterlace modes[3] = {frc::Deinterlace::Bob, frc::Deinterlace::Edge, frc::Deinterlace::Adaptive};
            double sum[3] = {0, 0, 0}, worst[3] = {99, 99, 99}, sumMs = 0, worstMs = 0;
            Pic pic, fld, out;
            out.y.resize((size_t)w * h); out.cb.resize((size_t)w * h / 2); out.cr.resize((size_t)w * h / 2);
            int tests = 0;
            for (int t = 2; t + 2 < frames; ++t) {
                bool ok = true;
                for (int k = 0; k < 5 && ok; ++k) {
                    ok = load(t - 2 + k, pic);
                    if (!ok) break;
                    fieldOf(pic, w, h, (t - 2 + k) % 2 == 0, fld);
                    engine.uploadFieldPlanar(k, fld.y.data(), fld.cb.data(), fld.cr.data());
                }
                Pic gt;
                if (!ok || !load(t, gt)) break;
                const bool top = t % 2 == 0;
                double ps[3];
                for (int m = 0; m < 3; ++m) {
                    engine.deinterlace(0, 2, top, 1, 3, 0, 4, modes[m]);
                    if (m == 2) { const double ms = engine.lastDeinterlaceMs(); sumMs += ms; worstMs = std::max(worstMs, ms); }
                    engine.convert(0, 0, 0.f, frc::Mode::Nearest);
                    engine.downloadPlanar(out.y.data(), out.cb.data(), out.cr.data());
                    ps[m] = frc::synth::psnr(out.y, gt.y, w, h);
                    sum[m] += ps[m];
                    worst[m] = std::min(worst[m], ps[m]);
                    if (t == dumpT) writePic(dumpDir + "/deint_" + std::to_string(t) + "_" + std::to_string(m) + ".yuv", out);
                }
                if (t == dumpT) writePic(dumpDir + "/deint_" + std::to_string(t) + "_gt.yuv", gt);
                if (verbose) std::printf("  t=%3d bob %6.2f edge %6.2f adaptive %6.2f\n", t, ps[0], ps[1], ps[2]);
                ++tests;
            }
            if (tests == 0) { std::fprintf(stderr, "not enough pictures\n"); return 1; }
            std::string name = synthetic ? "synthetic" : clip.substr(clip.find_last_of('/') + 1);
            std::printf("%-28s tests %2d  PSNR bob %5.2f edge %5.2f adaptive %5.2f  (worst: bob %5.2f edge %5.2f adaptive %5.2f)  ms %.2f (worst %.2f)\n",
                        name.c_str(), tests, sum[0] / tests, sum[1] / tests, sum[2] / tests, worst[0], worst[1], worst[2], sumMs / tests, worstMs);
            if (f) std::fclose(f);
            return 0;
        }

        Pic a, b, gt, out, blend;
        out.y.resize((size_t)w * h); out.cb.resize((size_t)w * h / 2); out.cr.resize((size_t)w * h / 2);
        blend = out;
        double sumBlend = 0, sumMotion = 0, worstBlend = 99, worstMotion = 99, sumMs = 0, worstMs = 0;
        frc::StageTimes stages;
        int tests = 0;
        for (int t = 2; t + step + 2 < frames; t += step)
          for (int j = 1; j < step; ++j) {
            if (!load(t, a) || !load(t + step, b) || !load(t + j, gt)) break;
            const float alpha = (float)j / (float)step;
            engine.uploadPlanar(0, a.y.data(), a.cb.data(), a.cr.data());
            engine.uploadPlanar(1, b.y.data(), b.cb.data(), b.cr.data());
            engine.convert(0, 1, alpha, frc::Mode::Blend);
            engine.downloadPlanar(blend.y.data(), blend.cb.data(), blend.cr.data());
            engine.convert(0, 1, alpha, frc::Mode::Motion);
            engine.downloadPlanar(out.y.data(), out.cb.data(), out.cr.data());
            frc::StageTimes st = engine.lastTimes();
            stages.search += st.search; stages.phase += st.phase; stages.assign += st.assign; stages.interp += st.interp;
            double pb = frc::synth::psnr(blend.y, gt.y, w, h), pm = frc::synth::psnr(out.y, gt.y, w, h);
            sumBlend += pb; sumMotion += pm; sumMs += st.total();
            worstBlend = std::min(worstBlend, pb); worstMotion = std::min(worstMotion, pm);
            worstMs = std::max(worstMs, (double)st.total());
            if (verbose) std::printf("  t=%3d+%d blend %6.2f motion %6.2f  %.2f ms\n", t, j, pb, pm, st.total());
            if (t + j - 1 == dumpT) {
                std::string base = dumpDir + "/dump_" + std::to_string(t);
                writePic(base + "_gt.yuv", gt);
                writePic(base + "_blend.yuv", blend);
                writePic(base + "_motion.yuv", out);
            }
            ++tests;
        }
        if (tests == 0) { std::fprintf(stderr, "not enough pictures\n"); return 1; }
        std::string name = synthetic ? "synthetic" : clip.substr(clip.find_last_of('/') + 1);
        std::printf("%-28s tests %2d  PSNR blend %5.2f motion %5.2f  (worst: blend %5.2f motion %5.2f)  "
                    "ms %.2f (search %.2f phase %.2f assign %.2f interp %.2f, worst %.2f)\n",
                    name.c_str(), tests, sumBlend / tests, sumMotion / tests, worstBlend, worstMotion, sumMs / tests,
                    stages.search / tests, stages.phase / tests, stages.assign / tests, stages.interp / tests, worstMs);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    if (f) std::fclose(f);
    return 0;
}
