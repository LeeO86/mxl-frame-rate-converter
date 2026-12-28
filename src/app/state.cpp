#include "app/state.hpp"

#include "util/atomicfile.hpp"
#include "util/jsonutil.hpp"
#include "util/logging.hpp"

#include <filesystem>
#include <fstream>
#include <mutex>

namespace frc {

std::string routeJson(const Route& r) {
    return std::string("{\"routes\":[{\"input\":1,\"video\":true,\"enable\":") + (r.enable ? "true" : "false") + ",\"domain_id\":\"" +
           jsonEscape(r.domainId) + "\",\"flow_id\":\"" + jsonEscape(r.flowId) + "\",\"sender_id\":\"" + jsonEscape(r.senderId) + "\"}]}";
}

std::optional<Route> parseRoutes(const std::string& body) {
    std::string error;
    auto root = json::parse(body, error);
    if (!error.empty() || !root.is<picojson::object>()) return std::nullopt;
    const auto& obj = root.get<picojson::object>();
    auto routes = obj.find("routes");
    if (routes == obj.end() || !routes->second.is<picojson::array>()) return std::nullopt;
    for (const auto& item : routes->second.get<picojson::array>()) {
        if (!item.is<picojson::object>()) return std::nullopt;
        const auto& entry = item.get<picojson::object>();
        if (auto video = entry.find("video"); video != entry.end() && video->second.is<bool>() && !video->second.get<bool>()) continue;
        Route r;
        auto enable = entry.find("enable");
        r.enable = enable != entry.end() && enable->second.is<bool>() && enable->second.get<bool>();
        r.domainId = json::fieldString(item, "domain_id").value_or("");
        r.flowId = json::fieldString(item, "flow_id").value_or("");
        r.senderId = json::fieldString(item, "sender_id").value_or("");
        return r;
    }
    return Route{};
}

std::optional<Route> loadRoute(const std::string& stateDir) {
    std::ifstream in(std::filesystem::path(stateDir) / "routes.json");
    if (!in) return std::nullopt;
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto r = parseRoutes(body);
    if (!r) logWarn("routes_unreadable", {{"path", stateDir + "/routes.json"}});
    return r;
}

bool saveRoute(const std::string& stateDir, const Route& route) {
    // Called by the IS-05 activation and by the import; both use the same temporary file.
    static std::mutex mutex;
    std::lock_guard lock{mutex};
    const auto path = std::filesystem::path(stateDir) / "routes.json";
    return writeFileAtomic(path.string(), routeJson(route) + "\n");
}

}  // namespace frc
