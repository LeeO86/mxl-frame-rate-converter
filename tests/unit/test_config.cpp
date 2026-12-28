#include "app/state.hpp"
#include "config/store.hpp"
#include "util/jsonutil.hpp"

#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace {
std::string tempDir() {
    std::string t = (std::filesystem::temp_directory_path() / "frc-test-XXXXXX").string();
    REQUIRE(mkdtemp(t.data()) != nullptr);
    return t;
}
}  // namespace

TEST_CASE("config: defaults") {
    const auto c = frc::loadConfig({{"HOST_ID", "lab1"}}, {});
    CHECK(c.mode == "motion");
    CHECK(c.delayMs == 50);
    CHECK(c.webPort == 8200);
    CHECK(c.nmosPort == 3352);
    CHECK(c.nmosSeed == "lab1-frc");
    CHECK(c.outputDomainDir == "/Volumes/mxl/frc-" + c.outputDomainId.substr(0, 8));
}

TEST_CASE("config: env beats file, invalid values throw") {
    const auto c = frc::loadConfig({{"FRC_DELAY_MS", "80"}}, {{"FRC_DELAY_MS", "120"}, {"FRC_MODE", "blend"}});
    CHECK(c.delayMs == 80);
    CHECK(c.mode == "blend");
    CHECK_THROWS_AS(frc::loadConfig({{"FRC_DELAY_MS", "30"}}, {}), frc::ConfigError);       // below one frame + processing
    CHECK_THROWS_AS(frc::loadConfig({{"FRC_MODE", "magic"}}, {}), frc::ConfigError);
    CHECK_THROWS_AS(frc::loadConfig({{"FRC_OUTPUT_RATE", "48"}}, {}), frc::ConfigError);
    CHECK_THROWS_AS(frc::loadConfig({{"FRC_OUTPUT_RATE", "fast"}}, {}), frc::ConfigError);
    const auto c25 = frc::loadConfig({{"HOST_ID", "lab1"}, {"FRC_OUTPUT_RATE", "25"}}, {});
    CHECK(c25.outputRateNum == 25);
    CHECK(c25.outputRateDen == 1);
    const auto c5994 = frc::loadConfig({{"HOST_ID", "lab1"}, {"FRC_OUTPUT_RATE", "60000/1001"}}, {});
    CHECK(c5994.outputRateNum == 60000);
    CHECK(c5994.outputRateDen == 1001);
    CHECK_THROWS_AS(frc::loadConfig({}, {{"NO_SUCH_KEY", "1"}}), frc::ConfigError);
    CHECK_THROWS_AS(frc::loadConfig({{"WEB_PORT", "3353"}}, {}), frc::ConfigError);         // NMOS port + 1
    CHECK_NOTHROW(frc::loadConfig({{"SOME_CI_PIN", "x"}}, {}));                              // unknown env is ignored
}

TEST_CASE("config: NMOS settings") {
    const auto c = frc::loadConfig({{"NMOS_HOST_ADDRESS", "10.1.2.3"}, {"NMOS_REGISTRY_ADDRESS", "10.1.2.9"},
                                    {"NMOS_TAGS", "{\"urn:x-nmos:tag:example/v1.0\":[\"a\",\"b\"]}"}}, {});
    CHECK(c.nmosQueryAddress == "10.1.2.9");   // defaults to the registry
    CHECK(c.nmosQueryPort == 3211);             // registration port + 1
    CHECK(frc::loadConfig({{"NMOS_HOST_ADDRESS", "10.1.2.3"}, {"NMOS_REGISTRY_PORT", "8010"}}, {}).nmosQueryPort == 8011);
    CHECK(c.nmosTags.at("urn:x-nmos:tag:example/v1.0") == std::vector<std::string>{"a", "b"});
    CHECK_THROWS_AS(frc::loadConfig({{"NMOS_HOST_ADDRESS", "127.0.0.1"}}, {}), frc::ConfigError);
    CHECK_NOTHROW(frc::loadConfig({{"NMOS_HOST_ADDRESS", "127.0.0.1"}, {"NMOS_ENABLE", "false"}}, {}));
    CHECK_THROWS_AS(frc::loadConfig({{"NMOS_HOST_ADDRESS", "10.1.2.3"}, {"NMOS_TAGS", "{\"x\":\"not a list\"}"}}, {}), frc::ConfigError);
}

TEST_CASE("config store: update writes the file, refuses env keys") {
    const std::string dir = tempDir();
    frc::ConfigStore store({{"FRC_GPU", "1"}, {"FRC_STATE_DIR", dir}});
    store.useFile(dir + "/config.json");
    auto r = store.update({{"FRC_MODE", std::string("blend")}, {"FRC_DELAY_MS", std::string("100")}});
    REQUIRE(std::holds_alternative<frc::ConfigStore::UpdateResult>(r));
    const auto& ok = std::get<frc::ConfigStore::UpdateResult>(r);
    CHECK(ok.config.mode == "blend");
    CHECK(ok.restartRequired == std::vector<std::string>{"FRC_DELAY_MS"});
    CHECK(store.sourceOf("FRC_MODE") == frc::SettingSource::File);
    CHECK(std::holds_alternative<std::string>(store.update({{"FRC_GPU", std::string("0")}})));
    CHECK(std::holds_alternative<std::string>(store.update({{"FRC_SNAP", std::string("9")}})));
    frc::ConfigStore again({{"FRC_STATE_DIR", dir}});
    again.useFile(dir + "/config.json");
    CHECK(again.effectiveConfig().delayMs == 100);
    std::filesystem::remove_all(dir);
}

TEST_CASE("routes: save and load") {
    const std::string dir = tempDir();
    frc::Route r{true, "11111111-2222-3333-4444-555555555555", "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", ""};
    REQUIRE(frc::saveRoute(dir, r));
    auto back = frc::loadRoute(dir);
    REQUIRE(back);
    CHECK(*back == r);
    CHECK_FALSE(frc::parseRoutes("{\"routes\":3}"));
    std::filesystem::remove_all(dir);
}

TEST_CASE("json: very deep text is refused, not parsed") {
    auto repeat = [](const std::string& text, int n) {
        std::string out;
        for (int i = 0; i < n; ++i) out += text;
        return out;
    };
    auto ok = [](const std::string& text) {
        std::string error;
        frc::json::parse(text, error);
        return error.empty();
    };
    CHECK(ok(repeat("[", 64) + repeat("]", 64)));
    CHECK(!ok(repeat("[", 65) + repeat("]", 65)));
    CHECK(!ok(repeat("[", 100000)));
    CHECK(!ok(repeat("{\"a\":", 60000)));
    CHECK(ok("{\"a\":\"\\\"" + repeat("[{", 1000) + "\"}"));   // brackets in a string, after an escaped quote
    CHECK(ok("[" + repeat("[],", 1000) + "[]]"));                  // many, but not deep
}
