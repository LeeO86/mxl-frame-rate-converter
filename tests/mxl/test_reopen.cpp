// The input flow goes away and comes back under the same id (SPECIFICATION §2.2). Needs libmxl, no GPU:
// the converter runs with the CPU blend, a writer in this process is the source.
#include "app/state.hpp"
#include "config/config.hpp"
#include "engine/v210.hpp"
#include "mxlio/pipeline.hpp"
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

namespace {

const std::string kDomain = "11111111-1111-4111-8111-111111111111", kFlow = "22222222-2222-4222-8222-222222222222";
constexpr size_t kBytes = 1080u * 5120u;   // a 1920×1080 v210 picture

// A 1080p25 source; its flow is deleted when it stops (MXL: the last writer deletes the flow).
class Source {
public:
    explicit Source(const std::filesystem::path& dir) {
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "domain_def.json") << "{\"id\":\"" << kDomain << "\",\"label\":\"source\"}";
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
                mxlGrainInfo g{};
                uint8_t* p = nullptr;
                if (mxlFlowWriterOpenGrain(writer_, n, &g, &p) != MXL_STATUS_OK) continue;
                frc::v210Black(p, 5120, 1080);
                g.validSlices = g.totalSlices;
                g.flags = 0;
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

}  // namespace

TEST_CASE("an input flow that was removed or replaced is opened again") {
    std::string root = (std::filesystem::temp_directory_path() / "frc-reopen-XXXXXX").string();
    REQUIRE(mkdtemp(root.data()) != nullptr);
    {
        const auto config = frc::loadConfig({{"MXL_DOMAIN_SCAN_PATH", root}, {"MXL_OUTPUT_DOMAIN_DIR", root + "/out"}, {"FRC_STATE_DIR", root},
                                             {"NMOS_ENABLE", "false"}, {"FRC_GPU", "63"}, {"FRC_OUTPUT_RATE", "25"}}, {});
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
    std::filesystem::remove_all(root);
}
