#pragma once
// REST, probes, metrics and the status page (SPECIFICATION §8, §9).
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

    std::string statusJson() const;
    bool live() const;    // /livez
    bool ready() const;   // /readyz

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
    std::function<void(const Config&)> applied_;
};

}  // namespace frc
