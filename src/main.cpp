// mxl-frame-rate-converter: one MXL video flow in, one out at FRC_OUTPUT_RATE (SPECIFICATION §1).
// Startup (§10): config (78) → state dir → output domain → threads → web port (75) → NMOS node (75) → route.
#include "app/state.hpp"
#include "config/store.hpp"
#include "engine/engine.hpp"
#include "mxlio/pipeline.hpp"
#include "nmos/ids.hpp"
#include "nmos/node.hpp"
#include "ops/api.hpp"
#include "ops/httpserver.hpp"
#include "ops/metrics.hpp"
#include "util/logging.hpp"
#include "util/taiclock.hpp"
#include "version.hpp"
#if defined(FRC_HAS_UI)
#include "ops/webui_generated.hpp"
#endif

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <map>
#include <thread>

extern char** environ;

namespace {

std::atomic<bool> gStop{false};
void onSignal(int) { gStop = true; }

std::map<std::string, std::string> environmentMap() {
    std::map<std::string, std::string> env;
    for (char** e = environ; e && *e; ++e) {
        const std::string entry(*e);
        if (auto eq = entry.find('='); eq != std::string::npos) env.emplace(entry.substr(0, eq), entry.substr(eq + 1));
    }
    return env;
}

}  // namespace

int main(int argc, char** argv) {
    auto env = environmentMap();
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
            std::cout << "mxl-frame-rate-converter " << FRC_VERSION << " (MXL " << FRC_MXL_REVISION << ")\n"
                      << "Usage: mxl-frame-rate-converter [--config FILE] [--version]\n"
                      << "Configuration: environment > FRC_CONFIG_FILE (else <FRC_STATE_DIR>/config.json) > defaults.\n"
                      << "See README.md and SPECIFICATION.md for the settings, ports and exit codes.\n";
            return 0;
        }
        if (!std::strcmp(argv[i], "--version")) { std::cout << FRC_VERSION << "\n"; return 0; }
        if (!std::strcmp(argv[i], "--config") && i + 1 < argc) env["FRC_CONFIG_FILE"] = argv[++i];
    }
    frc::setLogFormatJson(true);
    try {
        frc::ConfigStore store(env);
        auto config = store.effectiveConfig();
        std::error_code ec;
        std::filesystem::create_directories(config.stateDir, ec);
        if (ec || access(config.stateDir.c_str(), W_OK) != 0) {
            frc::logError("state_dir", {{"path", config.stateDir}, {"error", ec ? ec.message() : "not writable"}});
            return 75;
        }
        store.useFile(config.stateDir + "/config.json");
        config = store.effectiveConfig();
        frc::setLogLevel(frc::parseLogLevel(config.logLevel));
        frc::setLogFormatJson(config.logFormat != "text");
        frc::logInfo("start", {{"version", FRC_VERSION}, {"mxl", FRC_MXL_REVISION}, {"state_dir", config.stateDir}, {"output_domain", config.outputDomainDir}});

        frc::Metrics metrics;
        std::string gpu;
        frc::Engine::deviceAvailable(config.gpu, &gpu);
        metrics.set("info", {{"version", FRC_VERSION}, {"mxl_revision", FRC_MXL_REVISION}, {"gpu", gpu.empty() ? "none" : gpu}}, 1);
        metrics.set("nmos_registry_up", {}, 0);
        metrics.set("timing_trusted", {}, frc::timingTrusted() ? 1 : 0);
        if (!frc::timingTrusted())
            frc::logError("timing_untrusted", {{"tai_utc_offset", std::to_string(frc::hostTaiOffset())}, {"expected", std::to_string(frc::kTaiMinusUtc)}});
        metrics.inc("nmos_activations_total", {}, 0);

        frc::AppState state;
        if (auto route = frc::loadRoute(config.stateDir)) {
            state.setRoute(*route);
            frc::logInfo("route_restored", {{"enable", route->enable ? "true" : "false"}, {"flow", route->flowId}});
        }
        // Without NMOS nobody could switch the sender on again.
        state.setSenderEnabled(!config.nmosEnable || frc::loadSenderEnabled(config.stateDir));
        const frc::Labels sender{{"sender", "FRC Out Video"}};
        metrics.set("sender_enabled", sender, state.senderEnabled() ? 1 : 0);
        if (!state.senderEnabled()) frc::logInfo("sender_restored", {{"sender", "FRC Out Video"}, {"enabled", "false"}});
        frc::Pipeline pipeline(config, state, metrics);
        // An IS-05 activation on the receiver: the converter follows it and it is saved (§5).
        std::atomic<std::uint64_t> activations{0};
        frc::NmosNode node(config, [&](const frc::Route& r) {
            state.setRoute(r);
            if (!frc::saveRoute(config.stateDir, r)) frc::logError("routes_save_failed", {{"path", config.stateDir}});
            metrics.inc("nmos_activations_total", {});
            ++activations;
        }, [&](bool enable, const std::string& client) {
            frc::logInfo(enable ? "sender_enabled" : "sender_disabled", {{"sender", "FRC Out Video"}, {"client", client}});
            state.setSenderEnabled(enable);
            metrics.set("sender_enabled", sender, enable ? 1 : 0);
            if (!frc::saveSenderEnabled(config.stateDir, enable)) frc::logError("senders_save_failed", {{"path", config.stateDir}});
        }, state.senderEnabled());
        frc::NmosView nmosView;
        nmosView.enabled = config.nmosEnable;
        nmosView.nodeId = frc::makeNmosIds(config.nmosSeed).node;
        if (!config.nmosRegistryAddress.empty()) nmosView.registry = config.nmosRegistryAddress + ":" + std::to_string(config.nmosRegistryPort);
        // Not registered before the first look at the registry below.
        nmosView.registered = nmosView.registeredOnce = !config.nmosEnable;
        state.setNmos(nmosView);
        frc::Api api(store, state, metrics, frc::BuildInfo{FRC_VERSION, FRC_MXL_REVISION, frc::Engine::cudaVersions()});
        api.onConfigApplied([&](const frc::Config& c) { pipeline.applyLive(c); });
        frc::Labels modeLabels;
#if defined(FRC_HAS_UI)
        api.setIndex(std::string(frc::webui::indexHtml()));
#endif
        frc::HttpServer http;
        try {
            pipeline.start();
            if (config.webEnable) http.start(config.webPort, [&](const frc::HttpRequest& r) { return api.handle(r); });
            node.start(pipeline.outputFlowId(), pipeline.domainId());
            node.restoreRoute(state.route());
        } catch (const frc::ConfigError& e) {
            frc::logError("startup", {{"error", e.what()}});
            return 78;
        } catch (const std::exception& e) {
            frc::logError("startup", {{"error", e.what()}});
            return 75;
        }
        std::signal(SIGINT, onSignal);
        std::signal(SIGTERM, onSignal);
        std::signal(SIGPIPE, SIG_IGN);
        frc::logInfo("ready", {{"web", config.webEnable ? std::to_string(config.webPort) : "off"}});
        std::string stalled;
        for (int tick = 0; !gStop; ++tick) {
            if (const std::string thread = api.stalledThread(); thread != stalled) {
                if (thread.empty()) frc::logInfo("media_threads_ok", {});
                else frc::logError("media_thread_stalled", {{"thread", thread}});
                stalled = thread;
            }
            // The web UI's live view: the status on the WebSocket /api/v1/events, about 3 times a second.
            if (config.webEnable && tick % 3 == 0) http.broadcast(api.statusJson());
            if (tick % 10 == 0) {
                // A Query API lookup, once a second (readiness, §8).
                nmosView.registered = node.registered();
                nmosView.registeredOnce |= nmosView.registered;
                nmosView.activations = activations;
                state.setNmos(nmosView);
                metrics.set("timing_trusted", {}, frc::timingTrusted() ? 1 : 0);
                // §4.6: the mode that runs; motion without a usable GPU runs as blend.
                const auto cv = state.converter();
                const frc::Labels labels{{"mode", cv.modeEffective}, {"reason", cv.reason}};
                if (labels != modeLabels && state.converterBeat().time_since_epoch().count() != 0) {
                    if (!modeLabels.empty()) metrics.remove("mode", modeLabels);
                    metrics.set("mode", labels, 1);
                    modeLabels = labels;
                }
                metrics.set("nmos_registry_up", {}, nmosView.registered && !nmosView.registry.empty() ? 1 : 0);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        frc::logInfo("shutdown", {});
        std::atomic<bool> finished{false};
        std::thread watchdog([&] {
            for (int i = 0; i < config.shutdownTimeoutS * 10 && !finished; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!finished) _exit(143);
        });
        state.setStopping();
        pipeline.stop();   // media first: writer and reader released (§10)
        node.stop();       // then the DELETEs in the registry
        http.stop();
        if (config.cleanupOnExit) pipeline.removeOwnDomain();
        finished = true;
        watchdog.join();
        return 143;
    } catch (const frc::ConfigError& e) {
        frc::logError("config", {{"error", e.what()}});
        return 78;
    } catch (const std::exception& e) {
        frc::logError("fatal", {{"error", e.what()}});
        return 75;
    }
}
