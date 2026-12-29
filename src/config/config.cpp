#include "config/config.hpp"

#include "engine/formats.hpp"
#include "nmos/ids.hpp"
#include "util/jsonutil.hpp"
#include "util/uuid.hpp"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>

namespace frc {

namespace {

const std::vector<SettingDef> kSchema = {
    {"FRC_MODE", "motion", Apply::Live},
    {"FRC_OUTPUT_RATE", "50", Apply::Restart},
    {"FRC_DELAY_MS", "50", Apply::Restart},
    {"FRC_SNAP", "0.02", Apply::Live},
    {"FRC_ZERO_BONUS", "1.5", Apply::Live},
    {"FRC_GPU", "0", Apply::Restart},
    {"FRC_HOLD_MS", "1000", Apply::Live},
    {"FRC_STATE_DIR", "/config", Apply::Restart},
    {"FRC_CONFIG_FILE", "", Apply::Restart},
    {"HOST_ID", "", Apply::Restart},
    {"MXL_DOMAIN_SCAN_PATH", "/Volumes/mxl", Apply::Restart},
    {"MXL_OUTPUT_DOMAIN_DIR", "", Apply::Restart},
    {"MXL_OUTPUT_DOMAIN_ID", "", Apply::Restart},
    {"MXL_HISTORY_DURATION_NS", "200000000", Apply::Restart},
    {"MXL_CLEANUP_ON_EXIT", "false", Apply::Restart},
    {"NMOS_ENABLE", "true", Apply::Restart},
    {"NMOS_REGISTRY_ADDRESS", "", Apply::Restart},
    {"NMOS_REGISTRY_PORT", "3210", Apply::Restart},
    {"NMOS_QUERY_ADDRESS", "", Apply::Restart},
    {"NMOS_QUERY_PORT", "", Apply::Restart},
    {"NMOS_DNS_SD", "false", Apply::Restart},
    {"NMOS_PORT", "3352", Apply::Restart},
    {"NMOS_SEED", "", Apply::Restart},
    {"NMOS_LABEL", "", Apply::Restart},
    {"NMOS_HOST_ADDRESS", "", Apply::Restart},
    {"NMOS_TAGS", "", Apply::Restart},
    {"WEB_ENABLE", "true", Apply::Restart},
    {"WEB_PORT", "8200", Apply::Restart},
    {"LOG_LEVEL", "info", Apply::Restart},
    {"LOG_FORMAT", "json", Apply::Restart},
    {"SHUTDOWN_TIMEOUT_S", "10", Apply::Restart},
};

long long toInt(const std::string& key, const std::string& v, long long lo, long long hi) {
    char* end = nullptr;
    errno = 0;
    long long n = std::strtoll(v.c_str(), &end, 10);
    if (v.empty() || errno != 0 || *end != '\0' || n < lo || n > hi)
        throw ConfigError(key + " must be a whole number from " + std::to_string(lo) + " to " + std::to_string(hi) + ", got '" + v + "'");
    return n;
}
double toDouble(const std::string& key, const std::string& v, double lo, double hi) {
    char* end = nullptr;
    double d = std::strtod(v.c_str(), &end);
    if (v.empty() || *end != '\0' || !(d >= lo && d <= hi))
        throw ConfigError(key + " must be a number from " + std::to_string(lo) + " to " + std::to_string(hi) + ", got '" + v + "'");
    return d;
}
bool toBool(const std::string& key, const std::string& v) {
    std::string s = v;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (s == "true" || s == "1" || s == "yes" || s == "on") return true;
    if (s == "false" || s == "0" || s == "no" || s == "off") return false;
    throw ConfigError(key + " must be true or false (also 1/0, yes/no, on/off), got '" + v + "'");
}
std::string oneOf(const std::string& key, const std::string& v, std::initializer_list<const char*> allowed) {
    for (const char* a : allowed)
        if (v == a) return v;
    std::string list;
    for (const char* a : allowed) list += std::string(list.empty() ? "" : ", ") + a;
    throw ConfigError(key + " must be one of " + list + ", got '" + v + "'");
}

// An address a controller can reach: IPv4, not 0.0.0.0, not loopback.
bool announceableIpv4(const std::string& text) {
    in_addr addr{};
    return inet_pton(AF_INET, text.c_str(), &addr) == 1 && text != "0.0.0.0" && text.rfind("127.", 0) != 0;
}
std::string firstNonLoopbackIpv4() {
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return {};
    std::string found;
    for (auto* item = list; item && found.empty(); item = item->ifa_next) {
        if (!item->ifa_addr || item->ifa_addr->sa_family != AF_INET) continue;
        char buf[INET_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(item->ifa_addr)->sin_addr, buf, sizeof(buf)) && announceableIpv4(buf)) found = buf;
    }
    freeifaddrs(list);
    return found;
}
// NMOS_TAGS: {"name": ["value", ...], ...}
std::map<std::string, std::vector<std::string>> parseNmosTags(const std::string& text) {
    std::map<std::string, std::vector<std::string>> tags;
    if (text.empty()) return tags;
    std::string error;
    const auto root = json::parse(text, error);
    if (!error.empty() || !root.is<picojson::object>()) throw ConfigError("NMOS_TAGS must be a JSON object of string arrays");
    for (const auto& [name, value] : root.get<picojson::object>()) {
        if (!value.is<picojson::array>()) throw ConfigError("NMOS_TAGS value for " + name + " must be an array of strings");
        for (const auto& item : value.get<picojson::array>()) {
            if (!item.is<std::string>()) throw ConfigError("NMOS_TAGS value for " + name + " must be an array of strings");
            tags[name].push_back(item.get<std::string>());
        }
    }
    return tags;
}

}  // namespace

const std::vector<SettingDef>& settingSchema() { return kSchema; }

std::optional<SettingDef> findSetting(const std::string& key) {
    for (const auto& d : kSchema)
        if (key == d.name) return d;
    return std::nullopt;
}

std::string hostnameString() {
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) != 0 || name[0] == '\0') return "frc";
    return name;
}

Config loadConfig(const std::map<std::string, std::string>& env, const std::map<std::string, std::string>& file) {
    for (const auto& [key, value] : file)
        if (!findSetting(key)) throw ConfigError("unknown config key " + key + " in the config file");
    auto get = [&](const char* key) -> std::string {   // an empty value means not set
        if (auto it = env.find(key); it != env.end() && !it->second.empty()) return it->second;
        if (auto it = file.find(key); it != file.end() && !it->second.empty()) return it->second;
        return findSetting(key)->defaultValue;
    };
    Config c;
    c.mode = oneOf("FRC_MODE", get("FRC_MODE"), {"motion", "blend", "nearest"});
    {
        const auto rate = parseRate(get("FRC_OUTPUT_RATE"));
        if (!rate) throw ConfigError("FRC_OUTPUT_RATE must be one of 23.98, 24, 25, 29.97, 30, 50, 59.94, 60 (or a fraction such as 60000/1001), got '" + get("FRC_OUTPUT_RATE") + "'");
        c.outputRateNum = (int)rate->num;
        c.outputRateDen = (int)rate->den;
    }
    c.delayMs = (int)toInt("FRC_DELAY_MS", get("FRC_DELAY_MS"), 40, 200);
    c.snap = toDouble("FRC_SNAP", get("FRC_SNAP"), 0.0, 0.25);
    c.zeroBonus = toDouble("FRC_ZERO_BONUS", get("FRC_ZERO_BONUS"), 0.0, 10.0);
    c.gpu = (int)toInt("FRC_GPU", get("FRC_GPU"), 0, 63);
    c.holdMs = (int)toInt("FRC_HOLD_MS", get("FRC_HOLD_MS"), 0, 60000);
    c.stateDir = get("FRC_STATE_DIR");
    c.configFile = get("FRC_CONFIG_FILE");

    c.hostId = get("HOST_ID");
    if (c.hostId.empty()) c.hostId = hostnameString();
    c.scanPath = get("MXL_DOMAIN_SCAN_PATH");
    c.historyNs = (std::uint64_t)toInt("MXL_HISTORY_DURATION_NS", get("MXL_HISTORY_DURATION_NS"), 100000000LL, 10000000000LL);
    c.cleanupOnExit = toBool("MXL_CLEANUP_ON_EXIT", get("MXL_CLEANUP_ON_EXIT"));
    c.nmosEnable = toBool("NMOS_ENABLE", get("NMOS_ENABLE"));
    c.nmosRegistryAddress = get("NMOS_REGISTRY_ADDRESS");
    c.nmosRegistryPort = (int)toInt("NMOS_REGISTRY_PORT", get("NMOS_REGISTRY_PORT"), 1, 65534);
    c.nmosQueryAddress = get("NMOS_QUERY_ADDRESS");
    if (c.nmosQueryAddress.empty()) c.nmosQueryAddress = c.nmosRegistryAddress;
    // Empty: the registration port + 1, as the sibling functions and the usual nmos-cpp registry.
    c.nmosQueryPort = get("NMOS_QUERY_PORT").empty() ? c.nmosRegistryPort + 1 : (int)toInt("NMOS_QUERY_PORT", get("NMOS_QUERY_PORT"), 1, 65535);
    c.nmosDnsSd = toBool("NMOS_DNS_SD", get("NMOS_DNS_SD"));
    c.nmosPort = (int)toInt("NMOS_PORT", get("NMOS_PORT"), 1, 65534);
    c.nmosSeed = get("NMOS_SEED");
    if (c.nmosSeed.empty()) c.nmosSeed = c.hostId + "-frc";
    c.nmosLabel = get("NMOS_LABEL");
    c.nmosHostAddress = get("NMOS_HOST_ADDRESS");
    if (c.nmosHostAddress.empty()) c.nmosHostAddress = firstNonLoopbackIpv4();
    if (c.nmosEnable && !announceableIpv4(c.nmosHostAddress)) throw ConfigError("NMOS_HOST_ADDRESS must be a non-loopback IPv4 address");
    c.nmosTags = parseNmosTags(get("NMOS_TAGS"));
    c.webEnable = toBool("WEB_ENABLE", get("WEB_ENABLE"));
    c.webPort = (int)toInt("WEB_PORT", get("WEB_PORT"), 1, 65535);
    c.logLevel = oneOf("LOG_LEVEL", get("LOG_LEVEL"), {"trace", "debug", "info", "warn", "error"});
    c.logFormat = oneOf("LOG_FORMAT", get("LOG_FORMAT"), {"json", "text"});
    c.shutdownTimeoutS = (int)toInt("SHUTDOWN_TIMEOUT_S", get("SHUTDOWN_TIMEOUT_S"), 1, 300);
    if (c.webPort == c.nmosPort || c.webPort == c.nmosPort + 1) throw ConfigError("WEB_PORT collides with NMOS_PORT (+1)");

    const NmosIds ids = makeNmosIds(c.nmosSeed);
    c.outputDomainDir = get("MXL_OUTPUT_DOMAIN_DIR");
    if (c.outputDomainDir.empty()) c.outputDomainDir = c.scanPath + "/frc-" + ids.domain.substr(0, 8);
    c.outputDomainId = ids.domain;
    if (const std::string id = get("MXL_OUTPUT_DOMAIN_ID"); !id.empty()) {
        const auto uuid = parseUuid(id);   // in small letters, as NMOS wants it
        if (!uuid) throw ConfigError("MXL_OUTPUT_DOMAIN_ID must be a UUID");
        c.outputDomainId = *uuid;
        c.outputDomainIdSet = true;
    }
    return c;
}

}  // namespace frc
