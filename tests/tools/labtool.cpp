// mxl-frc-labtool: lab helpers for the M2 check (IMPLEMENTATION_PLAN.md).
//   feed DOMAIN_DIR FLOW_ID [clip.yuv | --synthetic] [--seconds S] [--rate R] [--interlaced tff|bff]
//        writes a 1080p v210 flow at TAI pace (R: 59.94 by default, any supported rate); a raw
//        yuv422p10le clip loops. --interlaced: a 1080i flow, R is the field rate (50 or 59.94);
//        field k holds the lines of picture k of its parity (the first field of a frame is the
//        top one for tff), so each field shows its own moment, as from an interlaced camera
//   grab DOMAIN_DIR FLOW_ID COUNT OUT.v210
//        writes COUNT consecutive grains from the head of a flow into one file, prints their indexes
#include "engine/formats.hpp"
#include "engine/v210.hpp"
#include "synthetic.hpp"

#include <mxl/flow.h>
#include <mxl/mxl.h>
#include <mxl/time.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr int W = 1920, H = 1080;
std::sig_atomic_t volatile gStop = 0;

int usage() {
    std::fputs("usage: mxl-frc-labtool feed DOMAIN_DIR FLOW_ID (clip.yuv | --synthetic) [--seconds S] [--rate R] [--interlaced tff|bff]\n"
               "       mxl-frc-labtool grab DOMAIN_DIR FLOW_ID COUNT OUT.v210\n", stderr);
    return 2;
}

// rate: the frame rate (NMOS grain_rate; for interlaced flows half the field rate).
std::string flowDef(const std::string& id, frc::Rate rate, const std::string& interlace) {
    const std::string w = std::to_string(W), h = std::to_string(H), cw = std::to_string(W / 2);
    return "{\"id\":\"" + id + "\",\"format\":\"urn:x-nmos:format:video\",\"label\":\"FRC Lab Feed\",\"description\":\"lab feed\",\"tags\":{\"urn:x-nmos:tag:grouphint/v1.0\":[\"FRC Lab Feed:Video\"]},"
           "\"parents\":[],\"media_type\":\"video/v210\",\"grain_rate\":{\"numerator\":" + std::to_string(rate.num) + ",\"denominator\":" + std::to_string(rate.den) + "},\"frame_width\":" + w +
           ",\"frame_height\":" + h + ",\"interlace_mode\":\"" + interlace + "\",\"colorspace\":\"BT709\",\"transfer_characteristic\":\"SDR\","
           "\"components\":[{\"name\":\"Y\",\"width\":" + w + ",\"height\":" + h + ",\"bit_depth\":10},{\"name\":\"Cb\",\"width\":" + cw +
           ",\"height\":" + h + ",\"bit_depth\":10},{\"name\":\"Cr\",\"width\":" + cw + ",\"height\":" + h + ",\"bit_depth\":10}]}";
}

int feed(const std::string& domain, const std::string& flowId, const std::string& clip, double seconds, frc::Rate frameRate, const std::string& interlace) {
    const bool interlaced = interlace != "progressive";
    std::filesystem::create_directories(domain);
    if (!std::filesystem::exists(domain + "/domain_def.json"))
        std::ofstream(domain + "/domain_def.json") << "{\"id\":\"0f6e9b62-6c1e-4f7e-9a51-6d1b0a9e7f01\",\"label\":\"frc lab feed\",\"tags\":{}}\n";
    const size_t stride = frc::v210Stride(W), bytes = stride * H;
    // All pictures packed up front: the loop only copies.
    std::vector<std::vector<uint8_t>> pics;
    std::vector<uint16_t> y, cb, cr;
    if (clip == "--synthetic") {
        for (int t = 0; t < 120; ++t) {
            frc::synth::render(t, W, H, 9.7, y, cb, cr);
            pics.emplace_back(bytes);
            frc::v210Pack(y.data(), cb.data(), cr.data(), W, H, pics.back().data(), stride);
        }
    } else {
        FILE* f = std::fopen(clip.c_str(), "rb");
        if (!f) { std::fprintf(stderr, "cannot open %s\n", clip.c_str()); return 1; }
        y.resize((size_t)W * H); cb.resize((size_t)W * H / 2); cr.resize((size_t)W * H / 2);
        while (std::fread(y.data(), 2, y.size(), f) == y.size() && std::fread(cb.data(), 2, cb.size(), f) == cb.size() &&
               std::fread(cr.data(), 2, cr.size(), f) == cr.size()) {
            pics.emplace_back(bytes);
            frc::v210Pack(y.data(), cb.data(), cr.data(), W, H, pics.back().data(), stride);
        }
        std::fclose(f);
    }
    if (pics.empty()) { std::fputs("no pictures\n", stderr); return 1; }
    mxlInstance inst = mxlCreateInstance(domain.c_str(), nullptr);
    mxlFlowWriter writer = nullptr;
    mxlFlowConfigInfo fc{};
    if (!inst || mxlCreateFlowWriter(inst, flowDef(flowId, interlaced ? frc::Rate{frameRate.num, frameRate.den * 2} : frameRate, interlace).c_str(), "{\"maxCommitBatchSizeHint\":1}", &writer, &fc, nullptr) != MXL_STATUS_OK) {
        std::fputs("cannot create the flow\n", stderr);
        return 1;
    }
    std::printf("feeding %zu pictures as flow %s in %s\n", pics.size(), flowId.c_str(), domain.c_str());
    std::fflush(stdout);
    const mxlRational rate = fc.common.grainRate;   // fields per second for an interlaced flow
    const bool tff = interlace == "interlaced_tff";
    uint64_t index = mxlGetCurrentIndex(&rate) + 1;
    const uint64_t end = seconds > 0 ? mxlGetTime() + (uint64_t)(seconds * 1e9) : UINT64_MAX;
    while (!gStop && mxlGetTime() < end) {
        mxlSleepUntil(mxlIndexToTimestamp(&rate, index));
        mxlGrainInfo g{};
        uint8_t* p = nullptr;
        if (mxlFlowWriterOpenGrain(writer, index, &g, &p) == MXL_STATUS_OK && p && g.grainSize >= (interlaced ? bytes / 2 : bytes)) {
            const auto& pic = pics[index % pics.size()];
            if (interlaced) {
                // The lines of this field's parity: the first field of a frame (even index) is top for tff.
                const int off = ((index % 2 == 0) == tff) ? 0 : 1;
                for (int j = 0; j < H / 2 && (size_t)(j + 1) * stride <= g.grainSize; ++j)
                    std::memcpy(p + (size_t)j * stride, pic.data() + (size_t)(2 * j + off) * stride, stride);
            } else {
                std::memcpy(p, pic.data(), bytes);
            }
            g.validSlices = g.totalSlices;
            g.flags = 0;
            mxlFlowWriterCommitGrain(writer, &g);
        }
        ++index;
    }
    mxlReleaseFlowWriter(inst, writer);
    mxlDestroyInstance(inst);
    return 0;
}

int grab(const std::string& domain, const std::string& flowId, int count, const std::string& outPath) {
    mxlInstance inst = mxlCreateInstance(domain.c_str(), nullptr);
    mxlFlowReader reader = nullptr;
    if (!inst || mxlCreateFlowReader(inst, flowId.c_str(), nullptr, &reader) != MXL_STATUS_OK) {
        std::fputs("cannot open the flow\n", stderr);
        return 1;
    }
    mxlFlowRuntimeInfo rt{};
    mxlFlowReaderGetRuntimeInfo(reader, &rt);
    std::ofstream out(outPath, std::ios::binary);
    const size_t bytes = frc::v210Stride(W) * H;
    uint64_t index = rt.headIndex + 1;
    for (int i = 0; i < count; ++i, ++index) {
        mxlGrainInfo g{};
        uint8_t* p = nullptr;
        if (mxlFlowReaderGetGrain(reader, index, 500000000, &g, &p) != MXL_STATUS_OK || !p) { std::fprintf(stderr, "grain %llu missing\n", (unsigned long long)index); return 1; }
        out.write(reinterpret_cast<const char*>(p), (std::streamsize)bytes);
        std::printf("%llu\n", (unsigned long long)index);
    }
    mxlReleaseFlowReader(inst, reader);
    mxlDestroyInstance(inst);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGINT, [](int) { gStop = 1; });
    std::signal(SIGTERM, [](int) { gStop = 1; });
    if (argc >= 5 && std::string(argv[1]) == "feed") {
        double seconds = 0;
        frc::Rate rate{60000, 1001};
        std::string interlace = "progressive";
        for (int i = 5; i + 1 < argc; i += 2) {
            const std::string opt = argv[i];
            if (opt == "--seconds") seconds = std::atof(argv[i + 1]);
            else if (opt == "--rate") {
                auto r = frc::parseRate(argv[i + 1]);
                if (!r) return usage();
                rate = *r;
            } else if (opt == "--interlaced") {
                const std::string order = argv[i + 1];
                if (order != "tff" && order != "bff") return usage();
                interlace = "interlaced_" + order;
            } else return usage();
        }
        if (interlace != "progressive" && !(frc::sameRate(rate, frc::Rate{50, 1}) || frc::sameRate(rate, frc::Rate{60000, 1001}))) return usage();
        return feed(argv[2], argv[3], argv[4], seconds, rate, interlace);
    }
    if (argc == 6 && std::string(argv[1]) == "grab") return grab(argv[2], argv[3], std::atoi(argv[4]), argv[5]);
    return usage();
}
