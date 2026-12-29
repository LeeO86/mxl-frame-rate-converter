#include "domain/scan.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <unistd.h>

TEST_CASE("scan: an origin and its mirror share a domain id") {
    std::string root = (std::filesystem::temp_directory_path() / "frc-scan-XXXXXX").string();
    REQUIRE(mkdtemp(root.data()) != nullptr);
    auto domain = [&](const std::string& name, const std::string& flow, const std::string& extra) {
        std::filesystem::create_directories(root + "/" + name + "/" + flow + ".mxl-flow");
        std::ofstream(root + "/" + name + "/domain_def.json") << "{\"id\":\"d1\"" << extra << "}";
    };
    domain("a-mirror", "both", ",\"x-mxl-fabrics-agent\":{\"mirror\":true}");
    std::filesystem::create_directories(root + "/a-mirror/only-mirror.mxl-flow");
    domain("b-origin", "both", "");
    std::filesystem::create_directories(root + "/b-origin/only-origin.mxl-flow");

    CHECK(frc::resolveDomain(root, "d1", "only-mirror")->path == root + "/a-mirror");
    CHECK(frc::resolveDomain(root, "d1", "only-origin")->path == root + "/b-origin");
    CHECK(frc::resolveDomain(root, "d1", "both")->path == root + "/b-origin");
    CHECK(frc::resolveDomain(root, "d1", "not-there-yet")->path == root + "/b-origin");
    CHECK(!frc::resolveDomain(root, "d2", "both"));
    // Both have the flow, but only one is written: a killed writer leaves its files.
    auto live = [&](const char* name) { return [path = root + "/" + name](const std::string& dir) { return dir == path; }; };
    CHECK(frc::resolveDomain(root, "d1", "both", live("a-mirror"))->path == root + "/a-mirror");
    CHECK(frc::resolveDomain(root, "d1", "both", live("b-origin"))->path == root + "/b-origin");
    CHECK(frc::resolveDomain(root, "d1", "both", live("none"))->path == root + "/b-origin");
    // The same UUID in capital letters.
    std::filesystem::create_directories(root + "/c");
    std::ofstream(root + "/c/domain_def.json") << "{\"id\":\"AAAAAAAA-BBBB-4CCC-8DDD-EEEEEEEEEEEE\"}";
    CHECK(frc::readDomainId(root + "/c") == "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
    CHECK(frc::resolveDomain(root, "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee", "f")->path == root + "/c");
    std::filesystem::remove_all(root);
}
