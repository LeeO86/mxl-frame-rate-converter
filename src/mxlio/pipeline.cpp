#include "mxlio/pipeline.hpp"

#include "domain/scan.hpp"
#include "engine/engine.hpp"
#include "engine/formats.hpp"
#include "engine/timing.hpp"
#include "engine/v210.hpp"
#include "nmos/ids.hpp"
#include "util/jsonutil.hpp"
#include "util/logging.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <mxl/flow.h>
#include <mxl/mxl.h>
#include <mxl/time.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace frc {

namespace {

constexpr int kW = 1920, kH = 1080;                 // the raster (§1)
constexpr int kOutbox = 4;                          // converted pictures waiting for the writer
constexpr int kGpuSlots = 3;                        // input pictures kept on the GPU: A, B and the next one (§2.2)
constexpr int kFieldSlots = 8;                      // interlaced input: fields kept on the GPU (§4.8): A−2 … B+2 and one more
const size_t kStride = v210Stride(kW);
const size_t kBytes = kStride * kH;

mxlRational toMxl(Rate r) { return mxlRational{r.num, r.den}; }

std::string readFlowDef(mxlInstance instance, const std::string& flowId) {
    size_t size = 0;
    mxlGetFlowDef(instance, flowId.c_str(), nullptr, &size);
    std::string buf(size ? size : 16384, '\0');
    if (mxlGetFlowDef(instance, flowId.c_str(), buf.data(), &size) != MXL_STATUS_OK) return {};
    buf.resize(std::strlen(buf.c_str()));
    return buf;
}

// Interlaced input (§4.8): MXL stores one field per grain, at twice the frame rate.
struct InputFormat {
    bool interlaced = false;
    bool tff = true;   // the first field of a frame (even grain index) is the top field
};

// Empty when the converter takes the flow (§5), else why not.
std::string formatProblem(const std::string& flowDef, const mxlFlowInfo& info, std::string& label, InputFormat& fmt) {
    std::string error;
    auto root = json::parse(flowDef, error);
    if (!error.empty() || !root.is<picojson::object>()) return "flow_def unreadable";
    label = json::fieldString(root, "label").value_or("");
    const auto& obj = root.get<picojson::object>();
    auto num = [&](const char* key) {
        auto it = obj.find(key);
        return it != obj.end() && it->second.is<double>() ? (int)it->second.get<double>() : 0;
    };
    const std::string media = json::fieldString(root, "media_type").value_or("");
    if (media != "video/v210") return "media_type " + (media.empty() ? std::string("missing") : media);
    if (num("frame_width") != kW || num("frame_height") != kH)
        return "raster " + std::to_string(num("frame_width")) + "x" + std::to_string(num("frame_height"));
    const std::string mode = json::fieldString(root, "interlace_mode").value_or("progressive");
    if (mode != "progressive" && mode != "interlaced_tff" && mode != "interlaced_bff") return "interlace_mode " + mode;
    fmt.interlaced = mode != "progressive";
    fmt.tff = mode != "interlaced_bff";
    const auto& r = info.config.common.grainRate;   // fields per second for an interlaced flow
    const Rate rate{r.numerator, r.denominator};
    if (fmt.interlaced ? !(sameRate(rate, Rate{50, 1}) || sameRate(rate, Rate{60000, 1001})) : !isSupportedRate(rate))
        return "grain_rate " + std::to_string(r.numerator) + "/" + std::to_string(r.denominator);
    return {};
}

std::string outputFlowDef(const std::string& id, Rate out) {
    const std::string w = std::to_string(kW), h = std::to_string(kH), cw = std::to_string(kW / 2);
    return "{\"id\":\"" + id +
           "\",\"format\":\"urn:x-nmos:format:video\",\"label\":\"FRC Out Video\",\"description\":\"Frame rate converter output\","
           "\"tags\":{\"urn:x-nmos:tag:grouphint/v1.0\":[\"FRC Out:Video\"]},\"parents\":[],\"media_type\":\"video/v210\","
           "\"grain_rate\":{\"numerator\":" + std::to_string(out.num) + ",\"denominator\":" + std::to_string(out.den) +
           "},\"frame_width\":" + w + ",\"frame_height\":" + h +
           ",\"interlace_mode\":\"progressive\",\"colorspace\":\"BT709\",\"transfer_characteristic\":\"SDR\",\"components\":["
           "{\"name\":\"Y\",\"width\":" + w + ",\"height\":" + h + ",\"bit_depth\":10},"
           "{\"name\":\"Cb\",\"width\":" + cw + ",\"height\":" + h + ",\"bit_depth\":10},"
           "{\"name\":\"Cr\",\"width\":" + cw + ",\"height\":" + h + ",\"bit_depth\":10}]}";
}

}  // namespace

struct Pipeline::Impl {
    Config cfg;
    AppState& state;
    Metrics& metrics;
    NmosIds ids;
    Rate out;                // output picture rate (FRC_OUTPUT_RATE)
    mxlRational outRate;
    int64_t delayPics;       // D in whole output pictures (§2.1), progressive input
    std::string domainId;
    bool ownDomain = false;   // the domain directory carries this instance's id
    std::atomic<bool> run{false};
    std::atomic<bool> cut{true};          // another route or a wrong format: black at once, the last picture is not held
    std::thread conv, writer;

    struct Live {
        std::string mode;
        double snap, zeroBonus;
        int holdMs;
    };
    std::mutex liveMu;
    Live live;

    struct Out {
        std::mutex mu;
        int64_t n = -1;
        std::vector<uint8_t> pic;
    };
    std::array<Out, kOutbox> outbox;

    Impl(Config c, AppState& s, Metrics& m)
        : cfg(std::move(c)), state(s), metrics(m), ids(makeNmosIds(cfg.nmosSeed)), out{cfg.outputRateNum, cfg.outputRateDen}, outRate(toMxl(out)),
          delayPics(delayPictures((int64_t)cfg.delayMs * 1000000, out)) {
        live = Live{cfg.mode, cfg.snap, cfg.zeroBonus, cfg.holdMs};
        for (auto& o : outbox) o.pic.resize(kBytes);
        // Counters start at 0 so /metrics shows them before the first event.
        for (const char* name : {"input_grains_total", "input_resyncs_total", "pairs_estimated_total", "pairs_missing_total", "frames_interpolated_total",
                                 "frames_copied_total", "fields_deinterlaced_total", "output_frames_total", "output_frames_late_total",
                                 "output_frames_repeated_total"})
            metrics.inc(name, {}, 0);
        metrics.inc("frames_fallback_total", {{"reason", "late"}}, 0);
    }

    std::vector<std::string> ownFlowIds() const {   // at every output rate
        std::vector<std::string> list;
        for (const Rate r : supportedRates()) list.push_back(ids.flow(std::to_string(kW) + "x" + std::to_string(kH) + "p" + rateName(r)));
        return list;
    }
    std::string outputFlowId() const { return ids.flow(std::to_string(kW) + "x" + std::to_string(kH) + "p" + rateName(out)); }
    uint64_t toutNs(int64_t n) const { return mxlIndexToTimestamp(&outRate, (uint64_t)n); }
    int delayMsEffective() const { return (int)((picturesToNs(delayPics, out) + 500000) / 1000000); }

    Live liveSettings() {
        std::lock_guard l{liveMu};
        return live;
    }

    void ensureDomain() {
        if (isMirrorDomain(cfg.outputDomainDir)) throw ConfigError("the output domain " + cfg.outputDomainDir + " is a fabrics mirror");
        domainId = cfg.outputDomainId;
        ownDomain = true;
        const auto defPath = std::filesystem::path(cfg.outputDomainDir) / "domain_def.json";
        if (std::filesystem::exists(defPath)) {
            const auto existing = readDomainId(cfg.outputDomainDir);
            ownDomain = existing == domainId;
            if (existing && !ownDomain) {
                if (cfg.outputDomainIdSet)
                    throw ConfigError("the output directory " + cfg.outputDomainDir + " has the domain id " + *existing + ", not MXL_OUTPUT_DOMAIN_ID " + domainId);
                logError("domain_id_mismatch", {{"path", defPath.string()}, {"file", *existing}, {"configured", domainId}});
                domainId = *existing;
            }
        }
        writeDomainFiles();
    }

    // Creates what is missing of the output domain; also later, when somebody removed it.
    void writeDomainFiles() const {
        std::error_code ec;
        std::filesystem::create_directories(cfg.outputDomainDir, ec);
        if (ec) throw ConfigError("cannot create the output domain " + cfg.outputDomainDir + ": " + ec.message());
        const auto defPath = std::filesystem::path(cfg.outputDomainDir) / "domain_def.json";
        if (!std::filesystem::exists(defPath)) {
            std::ofstream out(defPath);
            out << "{\"id\":\"" << domainId << "\",\"label\":\"mxl-frame-rate-converter\",\"description\":\"Frame rate converter output domain\",\"tags\":{}}\n";
            if (!out.flush()) throw ConfigError("cannot write " + defPath.string());
        }
        const auto options = std::filesystem::path(cfg.outputDomainDir) / "options.json";
        if (!std::filesystem::exists(options)) {
            std::ofstream out(options);
            out << "{\"urn:x-mxl:option:history_duration/v1.0\":" << cfg.historyNs << "}\n";
        }
    }

    // ------------------------------------------------------------ converter thread (§2.2, §2.3)
    void converterMain() {
        // The GPU engine, or the CPU blend without one (§4.6).
        std::unique_ptr<Engine> engine;
        ConverterView cv;
        cv.delayMs = delayMsEffective();
        std::string gpuName;
        if (Engine::deviceAvailable(cfg.gpu, &gpuName)) {
            try {
                EngineConfig ec;
                ec.width = kW; ec.height = kH; ec.slots = kGpuSlots; ec.device = cfg.gpu; ec.zeroBonus = (float)cfg.zeroBonus;
                ec.fieldSlots = kFieldSlots;
                engine = std::make_unique<Engine>(ec);
                cv.gpu = gpuName;
            } catch (const std::exception& e) {
                logError("gpu_init_failed", {{"device", std::to_string(cfg.gpu)}, {"error", e.what()}});
            }
        }
        if (!engine) logWarn("no_gpu", {{"device", std::to_string(cfg.gpu)}, {"fallback", "blend on the CPU"}});
        logInfo("converter", {{"gpu", cv.gpu.empty() ? "none" : cv.gpu}, {"delay_ms", std::to_string(cv.delayMs)}, {"output", formatName(kH, out, false)}});
        metrics.set("delay_seconds", {}, picturesToNs(delayPics, out) / 1e9);

        struct GpuSlot { int64_t idx = -1; uint64_t used = 0; };
        std::array<GpuSlot, kGpuSlots> slots;
        std::array<GpuSlot, kFieldSlots> fieldSlots;
        uint64_t useClock = 0;

        mxlInstance instance = nullptr;
        mxlFlowReader reader = nullptr;
        std::string openDomainPath;
        Route openRoute;
        bool firstRoute = true;
        std::string problem;
        uint32_t grainCount = 0;
        int backoff = 250;
        InputView in;
        uint64_t lastHead = MXL_UNDEFINED_INDEX;
        uint64_t lastLook = 0;          // when another directory with the same domain id was last looked for
        bool ranSinceOpen = true;       // false: opened again after a replacement and no new grain yet
        uint64_t invalidSince = 0;      // the source sends only invalid grains since then
        std::string metricState;
        int64_t nextN = -1;
        double ewmaMotionMs = 15.0;
        float zeroBonus = (float)cfg.zeroBonus;
        int64_t dPics = delayPics;     // the delay in output pictures; longer for interlaced input
        int64_t delayNs = picturesToNs(dPics, out);
        Rate src{60000, 1001};          // the input picture rate (fields per second if interlaced), from the flow when it opens
        mxlRational srcRate = toMxl(src);
        InputFormat fmt;
        size_t grainBytes = kBytes;     // a frame, or a field (half the rows)
        std::vector<uint8_t> cpuA(kBytes), cpuB(kBytes);   // CPU path: fields made into frames
        Labels convLabels;              // the conversion metric's labels now set (§9)

        auto closeReader = [&] {
            if (reader) mxlReleaseFlowReader(instance, reader);
            reader = nullptr;
            problem.clear();
            lastHead = MXL_UNDEFINED_INDEX;
            invalidSince = 0;
            for (auto& s : slots) s = GpuSlot{};
            for (auto& s : fieldSlots) s = GpuSlot{};
        };
        auto closeAll = [&] {
            closeReader();
            if (instance) mxlDestroyInstance(instance);
            instance = nullptr;
            openDomainPath.clear();
        };
        // Is the routed flow written now in this directory (newest grain younger than 500 ms)? A killed writer leaves its files behind.
        auto live = [&](const std::string& path) {
            mxlInstance i = mxlCreateInstance(path.c_str(), nullptr);
            if (!i) return false;
            mxlFlowReader r = nullptr;
            mxlFlowInfo info{};
            bool written = false;
            if (mxlCreateFlowReader(i, openRoute.flowId.c_str(), nullptr, &r) == MXL_STATUS_OK) {
                if (mxlFlowReaderGetInfo(r, &info) == MXL_STATUS_OK && info.runtime.headIndex != 0 && info.runtime.headIndex != MXL_UNDEFINED_INDEX)
                    written = mxlIndexToTimestamp(&info.config.common.grainRate, info.runtime.headIndex) + 500000000ull > mxlGetTime();
                mxlReleaseFlowReader(i, r);
            }
            mxlDestroyInstance(i);
            return written;
        };
        auto publish = [&] {
            if (in.state != metricState) {
                for (const char* s : {"not_routed", "waiting", "running", "holding", "no_signal", "format_mismatch"})
                    metrics.set("input_state", {{"state", s}}, in.state == s ? 1 : 0);
                metricState = in.state;
            }
            state.setInput(in);
            state.setConverter(cv);
        };
        auto pause = [&](int ms) {
            for (int i = 0; i < ms / 10 && run.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        };
        auto toWaiting = [&](const char* reason) {
            in.state = "waiting";
            in.reason = reason;
            publish();
            pause(backoff);
            backoff = std::min(2000, backoff * 2);
        };

        while (run.load()) {
            const uint64_t now0 = mxlGetTime();
            state.beatConverter();
            const Live ls = liveSettings();
            cv.mode = ls.mode;
            cv.modeEffective = engine || ls.mode != "motion" ? ls.mode : "blend";
            cv.reason = cv.modeEffective != ls.mode ? "no_gpu" : "";
            if (engine && (float)ls.zeroBonus != zeroBonus) engine->setZeroBonus(zeroBonus = (float)ls.zeroBonus);

            const Route route = state.route();
            if (firstRoute || !(route == openRoute)) {
                closeAll();
                cut = true;
                openRoute = route;
                firstRoute = false;
                ranSinceOpen = true;
                backoff = 250;
                in = InputView{.route = route, .grains = in.grains, .resyncs = in.resyncs};
            }
            if (!route.enable || route.flowId.empty() || route.domainId.empty()) {
                closeAll();
                in.state = "not_routed";
                in.reason.clear();
                publish();
                pause(50);
                continue;
            }
            if (!reader) {
                if (!instance) {
                    auto domain = resolveDomain(cfg.scanPath, route.domainId, route.flowId, live);
                    if (!domain) { toWaiting("domain_not_found"); continue; }
                    instance = mxlCreateInstance(domain->path.c_str(), nullptr);
                    if (!instance) { toWaiting("domain_not_found"); continue; }
                    openDomainPath = domain->path;
                }
                if (mxlCreateFlowReader(instance, route.flowId.c_str(), nullptr, &reader) != MXL_STATUS_OK) {
                    reader = nullptr;
                    closeAll();   // look for the domain again too: it can come back under another path
                    toWaiting("flow_not_found");
                    continue;
                }
                mxlFlowInfo info{};
                if (mxlFlowReaderGetInfo(reader, &info) != MXL_STATUS_OK) { closeReader(); toWaiting("flow_not_found"); continue; }
                grainCount = info.config.discrete.grainCount;
                fmt = InputFormat{};
                problem = formatProblem(readFlowDef(instance, route.flowId), info, in.label, fmt);
                if (problem.empty()) {
                    src = Rate{info.config.common.grainRate.numerator, info.config.common.grainRate.denominator};
                    srcRate = toMxl(src);
                    grainBytes = fmt.interlaced ? kStride * (kH / 2) : kBytes;
                    // Interlaced: the deinterlacer needs the two fields after B as well (§4.8).
                    dPics = delayPictures((int64_t)cfg.delayMs * 1000000 + (fmt.interlaced ? 2 * picturesToNs(1, src) : 0), out);
                    delayNs = picturesToNs(dPics, out);
                    cv.delayMs = (int)((delayNs + 500000) / 1000000);
                    cv.deinterlace = !fmt.interlaced ? "" : engine ? "motion_adaptive" : "line_average";
                    metrics.set("delay_seconds", {}, delayNs / 1e9);
                    // What runs, for the status and the metric conversion{input,output,deinterlace}.
                    const std::string inName = formatName(kH, src, fmt.interlaced), outName = formatName(kH, out, false);
                    cv.conversion = inName + " → " + outName;
                    const Labels labels{{"input", inName}, {"output", outName}, {"deinterlace", cv.deinterlace}};
                    if (labels != convLabels) {
                        if (!convLabels.empty()) metrics.remove("conversion", convLabels);
                        metrics.set("conversion", labels, 1);
                        convLabels = labels;
                    }
                    logInfo("conversion", {{"input", inName}, {"output", outName}, {"deinterlace", cv.deinterlace.empty() ? "none" : cv.deinterlace},
                                           {"delay_ms", std::to_string(cv.delayMs)}});
                }
                in.format = problem.empty() ? formatName(kH, src, fmt.interlaced) : "";
                backoff = 250;
                logInfo("input_opened", {{"flow", route.flowId}, {"label", in.label}, {"problem", problem}, {"grains", std::to_string(grainCount)}});
            }
            if (!problem.empty()) {
                // Black on the output; open again in a second (a writer may re-create the flow).
                cut = true;
                in.state = "format_mismatch";
                in.reason = problem;
                publish();
                closeAll();
                pause(1000);
                continue;
            }

            // Input state from the newest grain (§2.2): its age decides running, holding, no_signal.
            mxlFlowRuntimeInfo rt{};
            if (mxlFlowReaderGetRuntimeInfo(reader, &rt) != MXL_STATUS_OK) {
                ++in.resyncs;
                metrics.inc("input_resyncs_total", {});
                closeReader();
                continue;
            }
            const uint64_t head = rt.headIndex == 0 ? MXL_UNDEFINED_INDEX : rt.headIndex;   // 0: a new flow without a grain
            if (head != MXL_UNDEFINED_INDEX && lastHead != MXL_UNDEFINED_INDEX && head > lastHead) {
                in.grains += head - lastHead;
                metrics.inc("input_grains_total", {}, (double)(head - lastHead));
            }
            if (head != MXL_UNDEFINED_INDEX) lastHead = head;
            const uint64_t newestOrigin = head == MXL_UNDEFINED_INDEX ? 0 : mxlIndexToTimestamp(&srcRate, head);
            const uint64_t age = now0 > newestOrigin ? now0 - newestOrigin : 0;
            in.latencyMs = age / 1e6;
            in.reason.clear();
            if (newestOrigin == 0) { in.state = "waiting"; in.reason = "no_grain"; }
            else if (age > (uint64_t)ls.holdMs * 1000000ull + (uint64_t)delayNs) in.state = "no_signal";
            else if (age > (uint64_t)(3 * picturesToNs(1, src)) + (uint64_t)delayNs) in.state = "holding";
            else { in.state = "running"; ranSinceOpen = true; lastLook = 0; }
            if (in.state == "running" && invalidSince && now0 > invalidSince + (uint64_t)ls.holdMs * 1000000ull) in.reason = "invalid_grains";
            if (in.state != "running") {
                publish();
                // No new grains: the flow may be gone or replaced under the same id. MXL compares the
                // open flow with the file on disk only when a read is too early, so read past the head.
                mxlGrainInfo g{};
                uint8_t* p = nullptr;
                if (mxlFlowReaderGetGrain(reader, head == MXL_UNDEFINED_INDEX ? mxlGetCurrentIndex(&srcRate) : head + 1, 0, &g, &p) == MXL_ERR_FLOW_INVALID) {
                    closeAll();
                    // A flow whose files were copied by another tool is never valid for MXL: not a replacement, no busy loop.
                    if (!ranSinceOpen) { pause(2000); continue; }
                    ranSinceOpen = false;
                    ++in.resyncs;
                    metrics.inc("input_resyncs_total", {});
                    logInfo("input_replaced", {{"flow", route.flowId}});
                    backoff = 250;
                    continue;
                }
                // The files are still there but nobody writes them: the flow may go on in another directory
                // with the same domain id (origin and mirror). After 1 s without a grain, look once a second.
                if (age > 1000000000ull && now0 > lastLook + 1000000000ull) {
                    lastLook = now0;
                    const auto other = resolveDomain(cfg.scanPath, route.domainId, route.flowId, live);
                    if (other && other->path != openDomainPath && live(other->path)) {
                        ++in.resyncs;
                        metrics.inc("input_resyncs_total", {});
                        logInfo("input_other_directory", {{"flow", route.flowId}, {"from", openDomainPath}, {"to", other->path}});
                        closeAll();
                        continue;
                    }
                }
                pause(10);
                continue;
            }

            // The next output picture: not one the writer has passed, at most kOutbox − 1 ahead of it.
            const int64_t nNow = (int64_t)mxlGetCurrentIndex(&outRate);
            int64_t n = std::max(nextN, nNow + 1);
            if (n > nNow + kOutbox - 1) {
                mxlSleepUntil(toutNs(n - kOutbox + 1));
                continue;
            }
            const Phase ph = phaseFor(n - dPics, src, out, 0);
            const uint64_t deadline = toutNs(n) - 1000000;   // the writer copies it at tout(n)
            const uint64_t ia = (uint64_t)ph.a, ib = ia + 1;

            // What this picture needs (§2.1, §4.6).
            enum class Kind { CopyA, CopyB, Pair } kind;
            if (cv.modeEffective == "nearest") kind = ph.alpha < 0.5 ? Kind::CopyA : Kind::CopyB;
            else if (ph.alpha < ls.snap) kind = Kind::CopyA;
            else if (ph.alpha > 1.0 - ls.snap) kind = Kind::CopyB;
            else kind = Kind::Pair;
            const bool motion = kind == Kind::Pair && cv.modeEffective == "motion";
            const double budgetMs = motion ? ewmaMotionMs + 1.0 : 4.0;

            // Fetch an input grain, waiting at most until the picture must start (§2.2).
            auto fetch = [&](uint64_t idx, uint8_t** payload) -> bool {
                const uint64_t until = deadline - std::min<uint64_t>(deadline, (uint64_t)(budgetMs * 1e6));
                for (;;) {
                    const uint64_t t = mxlGetTime();
                    const uint64_t timeout = until > t ? until - t : 0;
                    mxlGrainInfo g{};
                    uint8_t* p = nullptr;
                    const mxlStatus st = mxlFlowReaderGetGrain(reader, idx, timeout, &g, &p);
                    if (st == MXL_STATUS_OK && g.index == idx) {
                        if (!(g.flags & MXL_GRAIN_FLAG_INVALID)) invalidSince = 0;
                        else if (!invalidSince) invalidSince = mxlGetTime();
                    }
                    if (st == MXL_STATUS_OK && p && g.index == idx && !(g.flags & MXL_GRAIN_FLAG_INVALID) && g.grainSize >= grainBytes) {
                        if (g.validSlices >= g.totalSlices) { *payload = p; return true; }
                        if (timeout == 0) return false;   // still being written
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        continue;
                    }
                    if (st == MXL_ERR_OUT_OF_RANGE_TOO_LATE) { ++in.resyncs; metrics.inc("input_resyncs_total", {}); }
                    return false;
                }
            };
            // The writer may have reused the grain's slot while it was read.
            auto torn = [&](uint64_t idx) {
                mxlFlowRuntimeInfo r{};
                return grainCount == 0 || mxlFlowReaderGetRuntimeInfo(reader, &r) != MXL_STATUS_OK || r.headIndex + 1 >= idx + grainCount;
            };
            // Interlaced: a field on the GPU (fetched and uploaded once), or -1 when it is not there.
            auto fieldSlot = [&](uint64_t idx, const uint8_t* payload) -> int {
                for (int i = 0; i < kFieldSlots; ++i)
                    if (fieldSlots[i].idx == (int64_t)idx) { fieldSlots[i].used = ++useClock; return i; }
                uint8_t* p = nullptr;
                if (payload) p = const_cast<uint8_t*>(payload);   // the grain from fetch(), read only
                else if (!fetch(idx, &p)) return -1;
                int s = 0;
                for (int i = 1; i < kFieldSlots; ++i)
                    if (fieldSlots[i].used < fieldSlots[s].used) s = i;
                fieldSlots[s] = GpuSlot{-1, 0};
                engine->uploadFieldV210(s, p, kStride);
                if (torn(idx)) return -1;
                fieldSlots[s] = GpuSlot{(int64_t)idx, ++useClock};
                return s;
            };
            auto gpuSlot = [&](uint64_t idx, const uint8_t* payload) -> int {
                for (int i = 0; i < kGpuSlots; ++i)
                    if (slots[i].idx == (int64_t)idx) { slots[i].used = ++useClock; return i; }
                int s = 0;
                for (int i = 1; i < kGpuSlots; ++i)
                    if (slots[i].used < slots[s].used) s = i;
                slots[s] = GpuSlot{-1, 0};
                if (fmt.interlaced) {
                    // The full picture at the time of field idx, from the fields idx−2 … idx+2 (§4.8).
                    const int cur = fieldSlot(idx, payload);
                    if (cur < 0) return -1;
                    int f[4];   // idx−1, idx+1, idx−2, idx+2
                    const int64_t d[4] = {-1, 1, -2, 2};
                    for (int k = 0; k < 4; ++k) f[k] = (int64_t)idx + d[k] < 0 ? -1 : fieldSlot(idx + d[k], nullptr);
                    const bool top = (idx % 2 == 0) == fmt.tff;
                    engine->deinterlace(s, cur, top, f[0], f[1], f[2], f[3], Deinterlace::Adaptive);
                    cv.deinterlaced++;
                    metrics.inc("fields_deinterlaced_total", {});
                } else {
                    engine->uploadV210(s, payload, kStride);
                    if (torn(idx)) return -1;
                }
                slots[s] = GpuSlot{(int64_t)idx, ++useClock};
                return s;
            };

            uint8_t *pa = nullptr, *pb = nullptr;
            const bool needA = kind != Kind::CopyB, needB = kind != Kind::CopyA;
            const bool haveA = needA && fetch(ia, &pa);
            const bool haveB = needB && fetch(ib, &pb);
            if ((needA && !haveA) || (needB && !haveB)) {
                // A gap (§2.2): the nearest picture that is there, or nothing (the writer repeats).
                cv.pairsMissing++;
                metrics.inc("pairs_missing_total", {});
                if (haveA) kind = Kind::CopyA;
                else if (haveB) kind = Kind::CopyB;
                else { nextN = n + 1; publish(); continue; }
            }
            if (mxlGetTime() >= deadline) { nextN = n + 1; publish(); continue; }   // too late: the writer repeats
            // Interlaced: fetch and upload the fields the deinterlacer needs first, so the time per
            // picture below counts the GPU work, not the wait for the later fields.
            if (fmt.interlaced && engine) {
                auto haveFrame = [&](uint64_t idx) {
                    return std::any_of(slots.begin(), slots.end(), [&](const GpuSlot& g) { return g.idx == (int64_t)idx; });
                };
                auto warm = [&](uint64_t idx, const uint8_t* payload) {
                    if (haveFrame(idx)) return;
                    for (int64_t d = -2; d <= 2; ++d)
                        if ((int64_t)idx + d >= 0) fieldSlot(idx + d, d == 0 ? payload : nullptr);
                };
                if (kind != Kind::CopyB) warm(ia, pa);
                if (kind != Kind::CopyA) warm(ib, pb);
            }

            const auto t0 = std::chrono::steady_clock::now();
            Out& out = outbox[n % kOutbox];
            bool ok = true;
            Mode mode = Mode::Nearest;
            float alpha = kind == Kind::CopyB ? 1.f : 0.f;
            if (kind == Kind::Pair) {
                alpha = (float)ph.alpha;
                mode = motion ? Mode::Motion : Mode::Blend;
                if (motion && engine && mxlGetTime() + (uint64_t)(ewmaMotionMs * 1e6) > deadline) {
                    mode = Mode::Blend;   // §2.3: late, a blend for this picture
                    cv.fallbackLate++;
                    metrics.inc("frames_fallback_total", {{"reason", "late"}});
                }
            }
            {
                std::lock_guard l{out.mu};
                out.n = -1;
                if (engine) {
                    const int sa = kind == Kind::CopyB ? -2 : gpuSlot(ia, pa);
                    const int sb = kind == Kind::CopyA ? -2 : gpuSlot(ib, pb);
                    ok = sa != -1 && sb != -1;
                    if (ok) {
                        engine->convert(sa >= 0 ? sa : sb, sb >= 0 ? sb : sa, alpha, mode);
                        engine->downloadV210(out.pic.data(), kStride);
                    }
                } else {
                    const uint8_t* a = pa ? pa : pb;
                    const uint8_t* b = pb ? pb : pa;
                    if (fmt.interlaced) {
                        // Without a GPU: each field to a picture by line average, then the blend.
                        const uint64_t i0 = pa ? ia : ib, i1 = pb ? ib : ia;
                        v210FieldToFrame(a, (i0 % 2 == 0) == fmt.tff, kW, cpuA.data(), kStride, kH);
                        v210FieldToFrame(b, (i1 % 2 == 0) == fmt.tff, kW, cpuB.data(), kStride, kH);
                        a = cpuA.data();
                        b = cpuB.data();
                        cv.deinterlaced += (pa != nullptr) + (pb != nullptr);
                        metrics.inc("fields_deinterlaced_total", {}, (double)((pa != nullptr) + (pb != nullptr)));
                    }
                    v210Blend(a, b, alpha, out.pic.data(), kStride, kH);   // alpha 0 or 1 copies
                    ok = !((pa && torn(ia)) || (pb && torn(ib)));
                }
                if (ok) out.n = n;
            }
            if (ok) cut = false;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            nextN = n + 1;
            if (!ok) {
                cv.pairsMissing++;
                metrics.inc("pairs_missing_total", {});
                publish();
                continue;
            }
            if (mode == Mode::Motion) {
                ewmaMotionMs = 0.9 * ewmaMotionMs + 0.1 * ms;
                metrics.inc("pairs_estimated_total", {});
            }
            if (mode == Mode::Nearest) { cv.copied++; metrics.inc("frames_copied_total", {}); }
            else { cv.interpolated++; metrics.inc("frames_interpolated_total", {}); }
            metrics.observe("convert_seconds", {}, ms / 1000.0);
            cv.lastMs = ms;
            cv.avgMs = cv.avgMs == 0 ? ms : 0.98 * cv.avgMs + 0.02 * ms;
            cv.maxMs = std::max(cv.maxMs, ms);
            publish();
        }
        closeAll();
    }

    // ------------------------------------------------------------ output writer (§2.4)
    void writerMain() {
        mxlInstance instance = mxlCreateInstance(cfg.outputDomainDir.c_str(), nullptr);
        // Also with the sender off: a killed process leaves its flow. Never flows of others, and only in the own domain.
        auto cleanUp = [&] {
            if (ownDomain && readDomainId(cfg.outputDomainDir) == domainId) removeOwnDeadFlows(cfg.outputDomainDir, ownFlowIds());
        };
        cleanUp();
        OutputView view;
        view.domainId = domainId;
        view.flowId = outputFlowId();
        view.format = formatName(kH, out, false);
        mxlFlowWriter writer = nullptr;
        const std::string flowFile = (std::filesystem::path(cfg.outputDomainDir) / (view.flowId + ".mxl-flow") / "data").string();
        auto flowInode = [&] {
            struct stat st {};
            return ::stat(flowFile.c_str(), &st) == 0 ? (uint64_t)st.st_ino : 0;
        };
        uint64_t openInode = 0;
        int openFile = -1;   // the data file of the open flow
        auto closeWriter = [&] {
            // The last writer of a flow deletes it by its path. When another instance has made a new flow there,
            // a lock on our old file keeps MXL from deleting that one.
            if (openFile >= 0 && flowInode() != openInode) ::flock(openFile, LOCK_SH | LOCK_NB);
            if (writer) mxlReleaseFlowWriter(instance, writer);
            writer = nullptr;
            if (openFile >= 0) ::close(openFile);
            openFile = -1;
            if (instance) mxlDestroyInstance(instance);
            instance = nullptr;
        };
        auto open = [&] {
            mxlFlowConfigInfo fc{};
            const std::string def = outputFlowDef(view.flowId, out);
            try {
                writeDomainFiles();   // another instance that stopped can have removed them
            } catch (const std::exception& e) {
                logError("output_domain_failed", {{"error", e.what()}});
            }
            cleanUp();
            if (!instance) instance = mxlCreateInstance(cfg.outputDomainDir.c_str(), nullptr);
            if (!instance || mxlCreateFlowWriter(instance, def.c_str(), "{\"maxCommitBatchSizeHint\":1}", &writer, &fc, nullptr) != MXL_STATUS_OK) {
                writer = nullptr;
                logError("output_flow_failed", {{"flow", view.flowId}});
            } else {
                logInfo("output_flow", {{"flow", view.flowId}, {"format", view.format}, {"grains", std::to_string(fc.discrete.grainCount)}});
            }
            openInode = writer ? flowInode() : 0;
            openFile = writer ? ::open(flowFile.c_str(), O_RDONLY | O_CLOEXEC) : -1;
            view.enabled = true;
            view.writing = writer != nullptr;
            state.setOutput(view);
        };
        std::vector<uint8_t> black(kBytes);
        v210Black(black.data(), kStride, kH);
        const uint8_t* previous = nullptr;
        uint64_t lastFresh = 0;   // when the last converted picture was written: repeated for FRC_HOLD_MS, then black
        uint64_t index = 0;
        uint64_t nextCheck = 0;
        std::chrono::steady_clock::time_point nextOpen{};
        while (run.load()) {
            state.beatWriter();
            if (!state.senderEnabled()) {
                // IS-05 master_enable false: no flow on the disk. The converter goes on.
                if (view.enabled) {
                    closeWriter();
                    view.enabled = view.writing = false;
                    state.setOutput(view);
                }
                nextOpen = {};
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            if (!writer) {   // at the start, switched on, lost; again after a second when it failed
                if (std::chrono::steady_clock::now() < nextOpen) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    continue;
                }
                open();
                nextOpen = std::chrono::steady_clock::now() + std::chrono::seconds(1);
                index = mxlGetCurrentIndex(&outRate) + 1;
                previous = nullptr;
                continue;
            }
            if (const uint64_t now = mxlGetTime(); now > nextCheck) {
                // Once a second: are the domain and the flow still there? Without the files nobody finds the output.
                nextCheck = now + 1000000000ull;
                const bool flowGone = flowInode() != openInode;
                if (flowGone || !std::filesystem::exists(std::filesystem::path(cfg.outputDomainDir) / "domain_def.json")) {
                    logWarn("output_domain_lost", {{"path", cfg.outputDomainDir}, {"flow", flowGone ? "lost" : "kept"}});
                    if (flowGone) {
                        closeWriter();
                        nextOpen = {};
                        continue;
                    }
                    try {
                        writeDomainFiles();
                    } catch (const std::exception& e) {
                        logError("output_domain_failed", {{"error", e.what()}});
                    }
                }
            }
            const uint64_t nowIndex = mxlGetCurrentIndex(&outRate);
            if (nowIndex != MXL_UNDEFINED_INDEX && nowIndex > index) {   // this thread was held up
                view.late += nowIndex - index;
                metrics.inc("output_frames_late_total", {}, (double)(nowIndex - index));
                index = nowIndex;
                previous = nullptr;
            }
            const uint64_t when = toutNs((int64_t)index);
            if (mxlGetTime() + 200000 < when) mxlSleepUntil(when);
            mxlGrainInfo grain{};
            uint8_t* payload = nullptr;
            if (mxlFlowWriterOpenGrain(writer, index, &grain, &payload) == MXL_STATUS_OK && payload && grain.grainSize >= kBytes) {
                bool fresh = false;
                {
                    // Never wait for the converter: a picture still being built counts as not ready.
                    Out& o = outbox[index % kOutbox];
                    std::unique_lock l{o.mu, std::try_to_lock};
                    if (l.owns_lock() && o.n == (int64_t)index) {
                        std::memcpy(payload, o.pic.data(), kBytes);
                        fresh = true;
                        lastFresh = mxlGetTime();
                    }
                }
                if (!fresh) {
                    if (previous && !cut && mxlGetTime() < lastFresh + std::max<uint64_t>(liveSettings().holdMs * 1000000ull, picturesToNs(delayPics, out))) {
                        std::memcpy(payload, previous, kBytes);
                        view.repeated++;
                        metrics.inc("output_frames_repeated_total", {});
                    } else {
                        std::memcpy(payload, black.data(), kBytes);
                    }
                }
                grain.validSlices = grain.totalSlices;
                grain.flags = 0;
                mxlFlowWriterCommitGrain(writer, &grain);
                previous = payload;
                view.frames++;
                metrics.inc("output_frames_total", {});
                if (mxlGetTime() > toutNs((int64_t)index + 1)) {
                    view.late++;
                    metrics.inc("output_frames_late_total", {});
                }
            } else {
                previous = nullptr;
            }
            state.setOutput(view);
            ++index;
        }
        closeWriter();
    }
};

Pipeline::Pipeline(Config config, AppState& state, Metrics& metrics) : impl_(std::make_unique<Impl>(std::move(config), state, metrics)) {}

Pipeline::~Pipeline() { stop(); }

void Pipeline::start() {
    impl_->ensureDomain();
    impl_->run = true;
    impl_->writer = std::thread([this] { impl_->writerMain(); });
    impl_->conv = std::thread([this] { impl_->converterMain(); });
}

void Pipeline::stop() {
    impl_->run = false;
    if (impl_->conv.joinable()) impl_->conv.join();
    if (impl_->writer.joinable()) impl_->writer.join();
}

void Pipeline::applyLive(const Config& c) {
    std::lock_guard l{impl_->liveMu};
    impl_->live = Impl::Live{c.mode, c.snap, c.zeroBonus, c.holdMs};
}

void Pipeline::removeOwnDomain() {
    if (!impl_->ownDomain) return;
    if (const auto reason = removeDomain(impl_->cfg.outputDomainDir, impl_->domainId, impl_->ownFlowIds(), impl_->cfg.scanPath); !reason.empty())
        logWarn("domain_cleanup_skipped", {{"path", impl_->cfg.outputDomainDir}, {"reason", reason}});
}

std::string Pipeline::domainId() const { return impl_->domainId; }
std::string Pipeline::outputFlowId() const { return impl_->outputFlowId(); }

}  // namespace frc
