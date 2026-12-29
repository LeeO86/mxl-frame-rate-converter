// The input flow goes away and comes back under the same id (SPECIFICATION §2.2), and the clean-up of the
// output domain. Needs libmxl, no GPU:
// the converter runs with the CPU blend, a writer in this process is the source.
#include "app/state.hpp"
#include "config/config.hpp"
#include "domain/scan.hpp"
#include "engine/v210.hpp"
#include "mxlio/pipeline.hpp"
#include "nmos/ids.hpp"
#include "ops/metrics.hpp"

#include <mxl/flow.h>
#include <mxl/mxl.h>
#include <mxl/time.h>

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

#include <sys/stat.h>

namespace {

const std::string kDomain = "11111111-1111-4111-8111-111111111111", kFlow = "22222222-2222-4222-8222-222222222222";
constexpr size_t kBytes = 1080u * 5120u;   // a 1920×1080 v210 picture

// A 1080p25 source; its flow is deleted when it stops (MXL: the last writer deletes the flow).
class Source {
public:
    explicit Source(const std::filesystem::path& dir, const std::string& extra = "") {
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "domain_def.json") << "{\"id\":\"" << kDomain << "\",\"label\":\"source\"" << extra << "}";
        instance_ = mxlCreateInstance(dir.c_str(), nullptr);
        const std::string def = "{\"id\":\"" + kFlow +
            "\",\"format\":\"urn:x-nmos:format:video\",\"label\":\"Source\",\"tags\":{\"urn:x-nmos:tag:grouphint/v1.0\":[\"Source:Video\"]},"
            "\"parents\":[],\"media_type\":\"video/v210\",\"grain_rate\":{\"numerator\":25,\"denominator\":1},\"frame_width\":1920,"
            "\"frame_height\":1080,\"interlace_mode\":\"progressive\",\"colorspace\":\"BT709\",\"components\":["
            "{\"name\":\"Y\",\"width\":1920,\"height\":1080,\"bit_depth\":10},{\"name\":\"Cb\",\"width\":960,\"height\":1080,\"bit_depth\":10},"
            "{\"name\":\"Cr\",\"width\":960,\"height\":1080,\"bit_depth\":10}]}";
        mxlFlowConfigInfo fc{};
        bool created = false;
        REQUIRE(mxlCreateFlowWriter(instance_, def.c_str(), nullptr, &writer_, &fc, &created) == MXL_STATUS_OK);
        REQUIRE(created);
        thread_ = std::thread([this] {
            const mxlRational rate{25, 1};
            for (uint64_t n = mxlGetCurrentIndex(&rate) + 1; run_; ++n) {
                mxlSleepUntil(mxlIndexToTimestamp(&rate, n));
                if (paused) continue;   // for a reader the same as a killed writer: the files stay
                mxlGrainInfo g{};
                uint8_t* p = nullptr;
                if (mxlFlowWriterOpenGrain(writer_, n, &g, &p) != MXL_STATUS_OK) continue;
                frc::v210Black(p, 5120, 1080);
                g.validSlices = g.totalSlices;
                g.flags = invalid ? MXL_GRAIN_FLAG_INVALID : 0;
                mxlFlowWriterCommitGrain(writer_, &g);
            }
        });
    }
    ~Source() {
        run_ = false;
        thread_.join();
        mxlReleaseFlowWriter(instance_, writer_);
        mxlDestroyInstance(instance_);
    }

    std::atomic<bool> paused{false}, invalid{false};

private:
    mxlInstance instance_ = nullptr;
    mxlFlowWriter writer_ = nullptr;
    std::atomic<bool> run_{true};
    std::thread thread_;
};

bool waitFor(double seconds, const std::function<bool()>& condition) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return condition();
}

const std::string kMirror = ",\"x-mxl-fabrics-agent\":{\"mirror\":true}";

// A flow that nobody writes or locks. (For MXL readers a copy is never valid: the inode in the file is another one.)
void copyDeadFlow(const std::filesystem::path& from, const std::filesystem::path& to, const std::string& domainDef) {
    std::filesystem::create_directories(to);
    std::ofstream(to / "domain_def.json") << domainDef;
    std::filesystem::copy(from / (kFlow + ".mxl-flow"), to / (kFlow + ".mxl-flow"), std::filesystem::copy_options::recursive);
}

struct TempRoot {
    std::string path = (std::filesystem::temp_directory_path() / "frc-mxl-XXXXXX").string();
    TempRoot() { REQUIRE(mkdtemp(path.data()) != nullptr); }
    ~TempRoot() { std::filesystem::remove_all(path); }
};

frc::Config testConfig(const std::string& root, const std::string& holdMs = "1000") {
    return frc::loadConfig({{"MXL_DOMAIN_SCAN_PATH", root}, {"MXL_OUTPUT_DOMAIN_DIR", root + "/out"}, {"FRC_STATE_DIR", root},
                            {"NMOS_ENABLE", "false"}, {"FRC_GPU", "63"}, {"FRC_OUTPUT_RATE", "25"}, {"FRC_HOLD_MS", holdMs}}, {});
}

}  // namespace

TEST_CASE("an input flow that was removed or replaced is opened again") {
    TempRoot temp;
    const std::string& root = temp.path;
    {
        const auto config = testConfig(root);
        frc::AppState state;
        frc::Metrics metrics;
        frc::Pipeline pipeline(config, state, metrics);
        state.setRoute(frc::Route{true, kDomain, kFlow, ""});
        auto running = [&] { return state.input().state == "running"; };

        auto source = std::make_unique<Source>(root + "/source");
        pipeline.start();
        REQUIRE(waitFor(5, running));

        // Replaced at once: a new flow with the same id.
        source.reset();
        source = std::make_unique<Source>(root + "/source");
        CHECK(waitFor(3, [&] { return metrics.value("input_resyncs_total", {}) == 1; }));
        CHECK(waitFor(3, running));
        CHECK(state.input().grains < 1000);

        // Gone for longer, then back in another directory with the same domain id.
        source.reset();
        CHECK(waitFor(3, [&] { return state.input().reason == "flow_not_found"; }));
        std::filesystem::remove_all(root + "/source");
        std::this_thread::sleep_for(std::chrono::seconds(4));
        source = std::make_unique<Source>(root + "/source2");
        CHECK(waitFor(3, running));
        pipeline.stop();
    }
}

TEST_CASE("two directories with one domain id: the one where the flow is written is used") {
    for (const std::string hold : {"1000", "5000"}) {   // a long hold time must not hide or delay the change
        CAPTURE(hold);
        TempRoot temp;
        Source origin(temp.path + "/a-origin"), mirror(temp.path + "/b-mirror", kMirror);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        origin.paused = true;
        std::this_thread::sleep_for(std::chrono::seconds(1));

        frc::AppState state;
        frc::Metrics metrics;
        frc::Pipeline pipeline(testConfig(temp.path, hold), state, metrics);
        state.setRoute(frc::Route{true, kDomain, kFlow, ""});
        auto changes = [&] { return metrics.value("input_resyncs_total", {}); };
        // Running after `count` changes, and new grains come in. (Long limits: a source can stall on a slow disk.)
        auto runsAfter = [&](double count) {
            if (!waitFor(10, [&] { return changes() == count && state.input().state == "running"; })) return false;
            const auto grains = state.input().grains;
            return waitFor(5, [&] { return state.input().grains > grains + 5; });
        };
        pipeline.start();
        CHECK(waitFor(5, [&] { return state.input().state == "running"; }));   // the origin has only dead files
        const double first = changes();
        CHECK(runsAfter(first));

        origin.paused = false;   // the mirror dies and leaves its files, the flow goes on in the origin
        mirror.paused = true;
        CHECK(runsAfter(first + 1));

        mirror.paused = false;   // and back
        origin.paused = true;
        CHECK(runsAfter(first + 2));

        mirror.paused = true;   // both dead: no jumping between them
        std::this_thread::sleep_for(std::chrono::seconds(6));
        CHECK(changes() == first + 2);
        CHECK(state.input().state != "running");
        pipeline.stop();
    }
}

TEST_CASE("a dead flow that MXL always calls invalid is not opened in a busy loop") {
    TempRoot temp;
    {
        Source source(temp.path + "/source");
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        copyDeadFlow(temp.path + "/source", temp.path + "/copy", "{\"id\":\"" + kDomain + "\"}");
    }
    frc::AppState state;
    frc::Metrics metrics;
    frc::Pipeline pipeline(testConfig(temp.path), state, metrics);
    state.setRoute(frc::Route{true, kDomain, kFlow, ""});
    pipeline.start();
    std::this_thread::sleep_for(std::chrono::seconds(4));
    CHECK(state.input().state == "no_signal");
    CHECK(metrics.value("input_resyncs_total", {}) <= 1);
    pipeline.stop();
}

TEST_CASE("a source with only invalid grains has a reason in the status") {
    TempRoot temp;
    Source source(temp.path + "/source");
    frc::AppState state;
    frc::Metrics metrics;
    frc::Pipeline pipeline(testConfig(temp.path), state, metrics);
    state.setRoute(frc::Route{true, kDomain, kFlow, ""});
    pipeline.start();
    REQUIRE(waitFor(5, [&] { return state.input().state == "running"; }));
    CHECK(state.input().reason.empty());
    source.invalid = true;
    CHECK(waitFor(4, [&] { return state.input().state == "running" && state.input().reason == "invalid_grains"; }));
    source.invalid = false;
    CHECK(waitFor(3, [&] { return state.input().state == "running" && state.input().reason.empty(); }));
    pipeline.stop();
}

TEST_CASE("clean-up happens only in the own output domain") {
    TempRoot temp;
    const std::string out = temp.path + "/out", def = out + "/domain_def.json";
    auto config = testConfig(temp.path);
    const std::string own = "{\"id\":\"" + config.outputDomainId + "\"}", other = "{\"id\":\"33333333-3333-4333-8333-333333333333\"}";
    Source source(temp.path + "/source");
    copyDeadFlow(temp.path + "/source", out, own);
    const std::string deadFlow = out + "/" + kFlow + ".mxl-flow";
    // Start, do something, stop, clean up.
    auto runOnce = [&](const std::function<void()>& whileRunning) {
        frc::AppState state;
        frc::Metrics metrics;
        frc::Pipeline pipeline(config, state, metrics);
        pipeline.start();
        REQUIRE(waitFor(5, [&] { return state.output().frames > 0; }));
        whileRunning();
        pipeline.stop();
        pipeline.removeOwnDomain();
    };

    // There before the start, with the own id: own dead flows go (another output rate, a creation that was cut off, one without data).
    const auto flowDir = [&](const std::string& id) { return out + "/" + id + ".mxl-flow"; };
    const auto ids = frc::makeNmosIds(config.nmosSeed);
    const std::string rate = flowDir(ids.flow("1920x1080p50")), tmp = out + "/.mxl-tmp-abc", empty = flowDir(ids.flow("1920x1080p25"));
    std::filesystem::rename(deadFlow, rate);
    std::filesystem::copy(rate, tmp, std::filesystem::copy_options::recursive);
    std::ofstream(tmp + "/flow_def.json") << "{\"id\":\"" + ids.flow("1920x1080p50") + "\"}";
    std::filesystem::create_directories(empty);
    runOnce([&] {
        CHECK(!std::filesystem::exists(rate));
        CHECK(!std::filesystem::exists(tmp));
    });
    CHECK(!std::filesystem::exists(out));   // nothing foreign inside: the directory goes too

    // Flows, files and directories of others stay, whatever the directory is: with the own id, or without domain_def.json.
    for (const bool withId : {true, false}) {
        CAPTURE(withId);
        copyDeadFlow(temp.path + "/source", out, own);
        if (!withId) std::filesystem::remove(def);
        std::ofstream(out + "/notes.txt") << "x";
        std::filesystem::create_directories(out + "/cam1/" + kFlow + ".mxl-flow");
        std::ofstream(out + "/cam1/domain_def.json") << other;
        for (int i = 0; i < 2; ++i) {   // the second start finds the own domain_def.json of the first one
            runOnce([&] { CHECK(std::filesystem::exists(deadFlow)); });
            CHECK(std::filesystem::exists(deadFlow + "/data"));
            CHECK(std::filesystem::exists(out + "/notes.txt"));
            CHECK(std::filesystem::exists(out + "/cam1/" + kFlow + ".mxl-flow"));
            CHECK(!std::filesystem::exists(empty));   // the own flow is gone
        }
        std::filesystem::remove_all(out);
    }

    // The output directory is the MXL root itself, written in another way or through a link: only the own flow goes.
    std::filesystem::create_directory_symlink(out, temp.path + "/link");
    for (const auto& root : {out, out + "/../out/", temp.path + "/link"}) {
        CAPTURE(root);
        config.scanPath = root;
        runOnce([] {});
        CHECK(std::filesystem::exists(def));
        CHECK(!std::filesystem::exists(empty));
    }
    config.scanPath = temp.path;
    runOnce([] {});
    CHECK(!std::filesystem::exists(out));   // not the root: it goes

    // Another id: the dead flow and the directory stay.
    copyDeadFlow(temp.path + "/source", out, other);
    runOnce([&] { CHECK(std::filesystem::exists(deadFlow)); });
    CHECK(std::filesystem::exists(deadFlow));
    std::filesystem::remove_all(out);

    // The id changes while the converter runs.
    runOnce([&] { std::ofstream(def) << other; });
    CHECK(std::filesystem::exists(def));
    std::filesystem::remove_all(out);

    // Two instances with the same settings (old and new pod): the one that stops first keeps the domain.
    runOnce([&] {
        const std::string data = out + "/" + frc::makeNmosIds(config.nmosSeed).flow("1920x1080p25") + ".mxl-flow/data";
        struct stat before {}, after {};
        REQUIRE(::stat(data.c_str(), &before) == 0);
        runOnce([] {});
        CHECK(std::filesystem::exists(def));
        CHECK(::stat(data.c_str(), &after) == 0);
        CHECK(before.st_ino == after.st_ino);
    });
    CHECK(!std::filesystem::exists(out));

    // The flow is removed once while both run: they agree on one new flow and do not delete each other's again and again.
    runOnce([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));   // the two look at different moments
        runOnce([&] {
            const std::string flow = out + "/" + frc::makeNmosIds(config.nmosSeed).flow("1920x1080p25") + ".mxl-flow";
            auto inode = [&] {
                struct stat st {};
                return ::stat((flow + "/data").c_str(), &st) == 0 ? st.st_ino : 0;
            };
            std::filesystem::remove_all(flow);
            std::this_thread::sleep_for(std::chrono::seconds(4));
            const auto settled = inode();
            CHECK(settled != 0);
            int changes = 0;
            for (int i = 0; i < 600; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(10))) changes += inode() != settled;
            CHECK(changes == 0);
        });
        CHECK(frc::hasActiveWriter(out));   // the other one stopped, the flow is still there
    });
    CHECK(!std::filesystem::exists(out));

    // Somebody removes the domain while the converter runs (an older version that stops): it is made again.
    runOnce([&] {
        std::filesystem::remove_all(out);
        CHECK(waitFor(5, [&] { return std::filesystem::exists(def) && frc::hasActiveWriter(out); }));
        std::filesystem::remove(def);
        CHECK(waitFor(5, [&] { return std::filesystem::exists(def); }));
    });
    CHECK(!std::filesystem::exists(out));

    // Another domain inside the directory (MXL_OUTPUT_DOMAIN_DIR set to the MXL root by mistake).
    std::filesystem::create_directories(out + "/cam1");
    std::ofstream(out + "/cam1/domain_def.json") << other;
    runOnce([] {});
    CHECK(std::filesystem::exists(out + "/cam1/domain_def.json"));
}
