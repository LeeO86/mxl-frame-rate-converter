#pragma once
// REST, probes, metrics, the web UI and its live WebSocket (SPECIFICATION §8, §9).
#include "app/state.hpp"
#include "config/store.hpp"
#include "ops/httpserver.hpp"
#include "ops/metrics.hpp"

#include <functional>
#include <string>

namespace frc {

struct BuildInfo {
    std::string version, mxlRevision, cuda;
};

class Api {
public:
    Api(ConfigStore& store, AppState& state, Metrics& metrics, BuildInfo build);
    HttpResponse handle(const HttpRequest& request);
    // Called after a config change with the new effective config (live keys apply at once).
    void onConfigApplied(std::function<void(const Config&)> callback) { applied_ = std::move(callback); }

    // The web UI (one HTML file, embedded at build time). Without it, "/" shows a short notice.
    void setIndex(std::string html) { index_ = std::move(html); }

    std::string statusJson() const;
    std::string stalledThread() const;    // /livez: the media thread that has not moved for 10 s ("converter", "writer"), or empty
    std::string notReadyReason() const;   // /readyz

private:
    HttpResponse putConfig(const HttpRequest& request);
    HttpResponse importConfig(const HttpRequest& request);
    std::string configJson() const;
    std::string exportJson() const;

    ConfigStore& store_;
    AppState& state_;
    Metrics& metrics_;
    BuildInfo build_;
    std::string stateDir_;
    const AppState::Clock::time_point started_ = AppState::Clock::now();
    std::function<void(const Config&)> applied_;
    std::string index_;
};

}  // namespace frc
