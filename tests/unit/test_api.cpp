#include "nmos/ids.hpp"
#include "ops/api.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <unistd.h>

namespace {
frc::HttpRequest req(const std::string& method, const std::string& path, const std::string& body = "",
                     const std::string& type = "application/json") {
    frc::HttpRequest r;
    r.method = method;
    r.path = path;
    r.body = body;
    r.headers["content-type"] = type;
    return r;
}
}  // namespace

TEST_CASE("api: probes, status, config") {
    std::string dir = (std::filesystem::temp_directory_path() / "frc-api-XXXXXX").string();
    REQUIRE(mkdtemp(dir.data()) != nullptr);
    frc::ConfigStore store({{"FRC_STATE_DIR", dir}, {"FRC_GPU", "0"}});
    store.useFile(dir + "/config.json");
    frc::AppState state;
    frc::Metrics metrics;
    frc::Api api(store, state, metrics, frc::BuildInfo{"0.0.1", "abc", "driver 12.4, runtime 12.6"});
    std::string appliedMode;
    api.onConfigApplied([&](const frc::Config& c) { appliedMode = c.mode; });

    CHECK(api.handle(req("GET", "/livez")).status == 200);   // starting: no heartbeats yet
    CHECK(api.handle(req("GET", "/readyz")).body.find("\"reason\":\"starting\"") != std::string::npos);
    state.beatConverter();
    state.beatWriter();
    CHECK(api.handle(req("GET", "/livez")).status == 200);
    CHECK(api.handle(req("GET", "/readyz")).status == 503);   // no output flow yet
    frc::OutputView out;
    out.writing = true;
    state.setOutput(out);
    CHECK(api.handle(req("GET", "/readyz")).status == 200);

    out.enabled = out.writing = false;   // switched off by IS-05: ready, the flow is not missing
    state.setOutput(out);
    CHECK(api.handle(req("GET", "/readyz")).status == 200);
    CHECK(api.handle(req("GET", "/api/v1/status")).body.find("\"enabled\":false,\"writing\":false") != std::string::npos);
    out.enabled = out.writing = true;
    state.setOutput(out);

    auto status = api.handle(req("GET", "/api/v1/status"));
    CHECK(status.status == 200);
    CHECK(status.body.find("\"state\":\"not_routed\"") != std::string::npos);
    CHECK(api.handle(req("GET", "/")).body.find("Frame Rate Converter") != std::string::npos);
    CHECK(api.handle(req("GET", "/api/v1/info")).body.find("\"receiver_id\":\"" + frc::makeNmosIds(store.effectiveConfig().nmosSeed).receiver) != std::string::npos);
    frc::NmosView nm;
    nm.registered = nm.registeredOnce = false;   // a registry that does not know the node yet
    state.setNmos(nm);
    CHECK(api.handle(req("GET", "/readyz")).status == 503);
    CHECK(api.handle(req("GET", "/readyz")).body.find("\"reason\":\"not registered yet\"") != std::string::npos);
    nm.registered = nm.registeredOnce = true;
    state.setNmos(nm);
    CHECK(api.handle(req("GET", "/readyz")).status == 200);
    nm.registered = false;   // the registry is lost later: still ready, but the body shows it
    state.setNmos(nm);
    CHECK(api.handle(req("GET", "/readyz")).status == 200);
    CHECK(api.handle(req("GET", "/readyz")).body.find("\"nmos_registered\":false") != std::string::npos);
    state.setNmos(frc::NmosView{});

    auto put = api.handle(req("PUT", "/api/v1/config", "{\"FRC_MODE\":\"blend\"}"));
    CHECK(put.status == 200);
    CHECK(appliedMode == "blend");
    CHECK(api.handle(req("PUT", "/api/v1/config", "{\"FRC_GPU\":\"1\"}")).status == 400);   // set by the environment
    CHECK(api.handle(req("PUT", "/api/v1/config", "{\"FRC_MODE\":5}")).status == 400);

    const std::string routes = "{\"routes\":{\"routes\":[{\"enable\":true,\"domain_id\":\"d\",\"flow_id\":\"f\",\"sender_id\":\"\"}]}}";
    CHECK(api.handle(req("POST", "/api/v1/config/import", routes, "text/plain")).status == 415);
    auto imp = api.handle(req("POST", "/api/v1/config/import", routes));
    CHECK(imp.status == 200);
    CHECK(imp.body.find("\"routes_restart\":true") != std::string::npos);
    CHECK(frc::loadRoute(dir)->flowId == "f");
    CHECK(api.handle(req("GET", "/api/v1/config/export")).body.find("\"FRC_MODE\":\"blend\"") != std::string::npos);
    CHECK(api.handle(req("GET", "/metrics")).body.find("process_") != std::string::npos);
    CHECK(api.handle(req("GET", "/nope")).status == 404);
    std::filesystem::remove_all(dir);
}

TEST_CASE("api: /livez names the media thread that has not moved for 10 s") {
    std::string dir = (std::filesystem::temp_directory_path() / "frc-api-XXXXXX").string();
    REQUIRE(mkdtemp(dir.data()) != nullptr);
    frc::ConfigStore store({{"FRC_STATE_DIR", dir}});
    frc::AppState state;
    frc::Metrics metrics;
    frc::Api api(store, state, metrics, frc::BuildInfo{});
    const auto ago = [](int s) { return frc::AppState::Clock::now() - std::chrono::seconds(s); };
    state.beatConverter(ago(9));
    state.beatWriter(ago(9));
    CHECK(api.handle(req("GET", "/livez")).status == 200);
    state.beatWriter(ago(11));
    CHECK(api.handle(req("GET", "/livez")).status == 503);
    CHECK(api.handle(req("GET", "/livez")).body.find("\"thread\":\"writer\"") != std::string::npos);
    CHECK(api.handle(req("GET", "/readyz")).body.find("media thread writer") != std::string::npos);
    state.beatWriter();
    state.beatConverter(ago(11));
    CHECK(api.handle(req("GET", "/livez")).body.find("\"thread\":\"converter\"") != std::string::npos);
    state.setStopping();   // the threads end on purpose
    CHECK(api.handle(req("GET", "/livez")).status == 200);
    std::filesystem::remove_all(dir);
}
