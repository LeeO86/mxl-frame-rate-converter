#include "app/state.hpp"

#include "util/atomicfile.hpp"
#include "util/jsonutil.hpp"
#include "util/logging.hpp"
#include "util/uuid.hpp"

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
        auto id = [&](const char* key) {   // in small letters, as MXL writes it
            const std::string text = json::fieldString(item, key).value_or("");
            return parseUuid(text).value_or(text);
        };
        r.domainId = id("domain_id");
        r.flowId = id("flow_id");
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

bool loadSenderEnabled(const std::string& stateDir) {
    std::ifstream in(std::filesystem::path(stateDir) / "senders.json");
    if (!in) return true;
    const std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    const auto root = json::parse(body, error);
    if (error.empty() && root.is<picojson::object>() && root.get("senders").is<picojson::array>()) {
        const auto& senders = root.get("senders").get<picojson::array>();
        if (!senders.empty() && senders[0].is<picojson::object>() && senders[0].get("enable").is<bool>()) return senders[0].get("enable").get<bool>();
    }
    logWarn("senders_unreadable", {{"path", stateDir + "/senders.json"}});
    return true;
}

bool saveSenderEnabled(const std::string& stateDir, bool enabled) {
    return writeFileAtomic((std::filesystem::path(stateDir) / "senders.json").string(),
                           std::string("{\"senders\":[{\"output\":1,\"video\":true,\"enable\":") + (enabled ? "true" : "false") + "}]}\n");
}

}  // namespace frc
