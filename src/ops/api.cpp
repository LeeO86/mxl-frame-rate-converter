#include "ops/api.hpp"

#include "nmos/ids.hpp"
#include "util/jsonutil.hpp"
#include "util/logging.hpp"
#include "util/taiclock.hpp"

#include <cstdio>
#include <sstream>

namespace frc {

namespace {

std::string quote(const std::string& s) { return "\"" + jsonEscape(s) + "\""; }
const char* boolean(bool b) { return b ? "true" : "false"; }
std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    return buf;
}
std::string list(const std::vector<std::string>& v) {
    std::string out = "[";
    for (size_t i = 0; i < v.size(); ++i) out += (i ? "," : "") + quote(v[i]);
    return out + "]";
}
HttpResponse jsonResponse(int status, std::string body) {
    HttpResponse r;
    r.status = status;
    r.contentType = "application/json";
    r.body = std::move(body);
    return r;
}
HttpResponse error(int status, const std::string& message) { return jsonResponse(status, "{\"error\":" + quote(message) + "}"); }

constexpr auto kBeatMaxAge = std::chrono::seconds(10);  // §8: heartbeats younger than 10 s
constexpr auto kStartMax = std::chrono::seconds(60);    // the first heartbeat may take this long (GPU set-up)

}  // namespace

Api::Api(ConfigStore& store, AppState& state, Metrics& metrics, BuildInfo build)
    : store_(store), state_(state), metrics_(metrics), build_(std::move(build)), stateDir_(store.effectiveConfig().stateDir) {}

std::string Api::stalledThread() const {
    if (state_.stopping()) return {};
    const auto now = AppState::Clock::now();
    auto fresh = [&](AppState::Clock::time_point beat) {
        return beat.time_since_epoch().count() != 0 ? now - beat < kBeatMaxAge : now - started_ < kStartMax;
    };
    return !fresh(state_.converterBeat()) ? "converter" : !fresh(state_.writerBeat()) ? "writer" : "";
}

// A registry lost later does not change it, and it never waits for an input (§8). Empty when ready.
std::string Api::notReadyReason() const {
    if (const auto thread = stalledThread(); !thread.empty()) return "the media thread " + thread + " does not run";
    if (state_.converterBeat().time_since_epoch().count() == 0) return "starting";
    if (const auto out = state_.output(); out.enabled && !out.writing) return "no output flow";   // off by IS-05 is not missing
    if (!state_.nmos().registeredOnce) return "not registered yet";
    return {};
}

std::string Api::statusJson() const {
    const InputView in = state_.input();
    const ConverterView cv = state_.converter();
    const OutputView out = state_.output();
    const NmosView nm = state_.nmos();
    std::ostringstream o;
    o << "{\"version\":" << quote(build_.version) << ",\"live\":" << boolean(stalledThread().empty()) << ",\"ready\":" << boolean(notReadyReason().empty())
      << ",\"input\":{\"state\":" << quote(in.state) << ",\"reason\":" << quote(in.reason) << ",\"label\":" << quote(in.label)
      << ",\"format\":" << quote(in.format) << ",\"grains\":" << in.grains << ",\"resyncs\":" << in.resyncs
      << ",\"latency_ms\":" << num(in.latencyMs) << ",\"route\":{\"enable\":" << boolean(in.route.enable) << ",\"domain_id\":" << quote(in.route.domainId)
      << ",\"flow_id\":" << quote(in.route.flowId) << ",\"sender_id\":" << quote(in.route.senderId) << "}}"
      << ",\"converter\":{\"mode\":" << quote(cv.mode) << ",\"mode_effective\":" << quote(cv.modeEffective) << ",\"reason\":" << quote(cv.reason)
      << ",\"gpu\":" << quote(cv.gpu) << ",\"delay_ms\":" << cv.delayMs << ",\"deinterlace\":" << quote(cv.deinterlace)
      << ",\"deinterlaced\":" << cv.deinterlaced << ",\"conversion\":" << quote(cv.conversion) << ",\"ms_last\":" << num(cv.lastMs) << ",\"ms_avg\":" << num(cv.avgMs)
      << ",\"ms_max\":" << num(cv.maxMs) << ",\"interpolated\":" << cv.interpolated << ",\"copied\":" << cv.copied
      << ",\"fallback_late\":" << cv.fallbackLate << ",\"pairs_missing\":" << cv.pairsMissing << "}"
      << ",\"output\":{\"domain_id\":" << quote(out.domainId) << ",\"flow_id\":" << quote(out.flowId) << ",\"format\":" << quote(out.format) << ",\"enabled\":" << boolean(out.enabled) << ",\"writing\":"
      << boolean(out.writing) << ",\"frames\":" << out.frames << ",\"late\":" << out.late << ",\"repeated\":" << out.repeated << "}"
      << ",\"nmos\":{\"enabled\":" << boolean(nm.enabled) << ",\"registered\":" << boolean(nm.registered) << ",\"registry\":" << quote(nm.registry)
      << ",\"node_id\":" << quote(nm.nodeId) << ",\"activations\":" << nm.activations << "}}";
    return o.str();
}

std::string Api::configJson() const {
    std::ostringstream o;
    o << "{\"file\":" << quote(store_.filePath().value_or("")) << ",\"settings\":[";
    bool first = true;
    for (const auto& def : settingSchema()) {
        const auto source = store_.sourceOf(def.name);
        const char* apply = def.apply == Apply::Live ? "live" : def.apply == Apply::Flow ? "flow" : "restart";
        o << (first ? "" : ",") << "{\"key\":" << quote(def.name) << ",\"value\":" << quote(store_.effectiveValue(def.name))
          << ",\"default\":" << quote(def.defaultValue) << ",\"source\":" << quote(settingSourceName(source)) << ",\"apply\":\"" << apply
          << "\",\"editable\":" << boolean(source != SettingSource::Env) << "}";
        first = false;
    }
    o << "]}";
    return o.str();
}

std::string Api::exportJson() const {
    std::ostringstream o;
    o << "{\"version\":1,\"name\":\"mxl-frame-rate-converter\",\"app_version\":" << quote(build_.version) << ",\"secrets\":false,\"settings\":{";
    bool first = true;
    for (const auto& def : settingSchema()) {
        o << (first ? "" : ",") << quote(def.name) << ":" << quote(store_.effectiveValue(def.name));
        first = false;
    }
    o << "},\"routes\":" << routeJson(loadRoute(stateDir_).value_or(state_.route())) << "}";
    return o.str();
}

HttpResponse Api::putConfig(const HttpRequest& request) {
    std::string perr;
    auto root = json::parse(request.body, perr);
    if (!perr.empty() || !root.is<picojson::object>()) return error(400, "the body must be a JSON object");
    std::map<std::string, std::optional<std::string>> changes;
    for (const auto& [key, value] : root.get<picojson::object>()) {
        if (value.is<picojson::null>()) changes[key] = std::nullopt;
        else if (value.is<std::string>()) changes[key] = value.get<std::string>();
        else return error(400, "values must be strings or null");
    }
    auto result = store_.update(changes);
    if (auto* problem = std::get_if<std::string>(&result)) return error(400, *problem);
    const auto& ok = std::get<ConfigStore::UpdateResult>(result);
    if (applied_) applied_(ok.config);
    return jsonResponse(200, "{\"ok\":true,\"changed\":" + list(ok.changedKeys) + ",\"restart_required\":" + boolean(!ok.restartRequired.empty()) +
                         ",\"keys\":" + list(ok.restartRequired) + ",\"flow_keys\":" + list(ok.flowKeys) + "}");
}

HttpResponse Api::importConfig(const HttpRequest& request) {
    // A cross-site form can POST text/plain without a preflight; an import must say it is JSON.
    auto type = request.headers.find("content-type");
    if (type == request.headers.end() || type->second.rfind("application/json", 0) != 0)
        return error(415, "the import needs Content-Type: application/json");
    std::string perr;
    auto root = json::parse(request.body, perr);
    if (!perr.empty() || !root.is<picojson::object>()) return error(400, "the import must be a JSON object");
    const auto& obj = root.get<picojson::object>();
    std::vector<std::string> skipped, restart;
    if (auto settings = obj.find("settings"); settings != obj.end()) {
        if (!settings->second.is<picojson::object>()) return error(400, "settings must be an object of strings");
        std::map<std::string, std::optional<std::string>> changes;
        for (const auto& [key, value] : settings->second.get<picojson::object>()) {
            if (!value.is<std::string>()) return error(400, "settings values must be strings");
            // Keys the environment sets win anyway: skipped and listed, not an error.
            if (store_.sourceOf(key) == SettingSource::Env) { skipped.push_back(key); continue; }
            if (store_.sourceOf(key) == SettingSource::Default && store_.effectiveValue(key) == value.get<std::string>()) continue;
            changes[key] = value.get<std::string>();
        }
        auto result = store_.update(changes);
        if (auto* problem = std::get_if<std::string>(&result)) return error(400, *problem);
        const auto& ok = std::get<ConfigStore::UpdateResult>(result);
        if (applied_) applied_(ok.config);
        restart = ok.restartRequired;
    }
    bool routesRestart = false;
    if (auto routes = obj.find("routes"); routes != obj.end()) {
        auto route = parseRoutes(routes->second.serialize());
        if (!route) return error(400, "routes must be {\"routes\":[{\"enable\":bool,\"domain_id\":uuid,\"flow_id\":uuid,\"sender_id\":uuid}]}");
        if (!saveRoute(stateDir_, *route)) return error(500, "cannot write routes.json");
        routesRestart = true;
    }
    return jsonResponse(200, "{\"ok\":true,\"secrets\":false,\"skipped\":" + list(skipped) + ",\"restart_required\":" +
                         boolean(!restart.empty() || routesRestart) + ",\"keys\":" + list(restart) + ",\"routes_restart\":" + boolean(routesRestart) + "}");
}

HttpResponse Api::handle(const HttpRequest& request) {
    const std::string& path = request.path;
    const std::string& method = request.method;
    if (path == "/" && method == "GET") {
        HttpResponse r;
        r.contentType = "text/html; charset=utf-8";
        r.body = !index_.empty() ? index_
                                 : "<!doctype html><title>Frame Rate Converter</title><p>Frame Rate Converter: this build has no web UI "
                                   "(npm was not found). The API is at <a href=\"api/v1/status\">/api/v1/status</a>.</p>";
        return r;
    }
    // The web UI's live view: the status, pushed by main() a few times a second (§8).
    if (path == "/api/v1/events" && method == "GET") {
        HttpResponse r;
        r.websocket = true;
        return r;
    }
    if (path == "/livez") {
        const std::string thread = stalledThread();
        return thread.empty() ? jsonResponse(200, "{\"status\":\"ok\"}") : jsonResponse(503, "{\"status\":\"stale\",\"thread\":" + quote(thread) + "}");
    }
    if (path == "/readyz") {
        const std::string reason = notReadyReason();
        return jsonResponse(reason.empty() ? 200 : 503, "{\"status\":" + (reason.empty() ? quote("ready") : quote("not_ready") + ",\"reason\":" + quote(reason)) +
                             ",\"nmos_registered\":" + boolean(state_.nmos().registered) + ",\"timing_trusted\":" + boolean(timingTrusted()) + "}");
    }
    if (path == "/metrics") {
        HttpResponse r;
        r.contentType = "text/plain; version=0.0.4";
        r.body = metrics_.render() + Metrics::renderProcess();
        return r;
    }
    if ((path == "/statusz" || path == "/api/v1/status") && method == "GET") return jsonResponse(200, statusJson());
    if (path == "/api/v1/info" && method == "GET") {
        const auto cv = state_.converter();
        const auto ids = makeNmosIds(store_.effectiveConfig().nmosSeed);
        return jsonResponse(200, "{\"name\":\"mxl-frame-rate-converter\",\"version\":" + quote(build_.version) + ",\"mxl_revision\":" + quote(build_.mxlRevision) +
                             ",\"gpu\":" + quote(cv.gpu) + ",\"cuda\":" + quote(build_.cuda) + ",\"node_id\":" + quote(ids.node) +
                             ",\"device_id\":" + quote(ids.device) + ",\"receiver_id\":" + quote(ids.receiver) + ",\"sender_id\":" + quote(ids.sender) + "}");
    }
    if (path == "/api/v1/config") {
        if (method == "GET") return jsonResponse(200, configJson());
        if (method == "PUT") return putConfig(request);
        auto r = error(405, "GET or PUT");
        r.headers.emplace_back("Allow", "GET, PUT");
        return r;
    }
    if (path == "/api/v1/config/export" && method == "GET") return jsonResponse(200, exportJson());
    if (path == "/api/v1/config/import" && method == "POST") return importConfig(request);
    if (path == "/api/v1/config/env" && method == "GET") {
        HttpResponse r;
        r.contentType = "text/plain; charset=utf-8";
        r.body = store_.renderEnvBlock();
        return r;
    }
    return error(404, "not found");
}

}  // namespace frc
