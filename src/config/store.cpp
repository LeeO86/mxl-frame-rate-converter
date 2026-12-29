#include "config/store.hpp"

#include "util/atomicfile.hpp"
#include "util/jsonutil.hpp"

#include <fstream>

namespace frc {

namespace {

std::map<std::string, std::string> readFlatFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw ConfigError("cannot read config file " + path);
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    auto root = json::parse(body, error);
    if (!error.empty() || !root.is<picojson::object>()) throw ConfigError("config file " + path + " is not a JSON object");
    std::map<std::string, std::string> out;
    for (const auto& [key, value] : root.get<picojson::object>()) {
        if (!value.is<std::string>()) throw ConfigError("config value for " + key + " must be a string");
        if (!value.get<std::string>().empty() || !findSetting(key)) out.emplace(key, value.get<std::string>());
    }
    return out;
}

void writeFlatFile(const std::string& path, const std::map<std::string, std::string>& values) {
    picojson::object obj;
    for (const auto& [key, value] : values) obj[key] = picojson::value(value);
    if (!writeFileAtomic(path, picojson::value(obj).serialize(true))) throw ConfigError("cannot write config file " + path);
}

}  // namespace

const char* settingSourceName(SettingSource source) {
    switch (source) {
        case SettingSource::Env: return "environment";
        case SettingSource::File: return "file";
        default: return "default";
    }
}

ConfigStore::ConfigStore(std::map<std::string, std::string> env) : env_(std::move(env)) {
    std::erase_if(env_, [](const auto& entry) { return entry.second.empty(); });   // empty means not set
    if (auto it = env_.find("STATE_DIR"); it != env_.end()) {   // the second name of FRC_STATE_DIR
        auto plain = [](std::string path) {
            while (path.size() > 1 && path.back() == '/') path.pop_back();
            return path;
        };
        if (plain(env_.emplace("FRC_STATE_DIR", it->second).first->second) != plain(it->second))
            throw ConfigError("FRC_STATE_DIR and STATE_DIR are two names of one setting and have different values");
    }
    if (auto it = env_.find("FRC_CONFIG_FILE"); it != env_.end() && !it->second.empty()) useFile(it->second);
}

void ConfigStore::useFile(std::string path) {
    std::lock_guard lock{mutex_};
    if (filePath_) return;
    filePath_ = std::move(path);
    if (std::ifstream(*filePath_)) file_ = readFlatFile(*filePath_);
}

Config ConfigStore::effectiveConfig() const {
    std::lock_guard lock{mutex_};
    return loadConfig(env_, file_);
}

SettingSource ConfigStore::sourceOf(const std::string& key) const {
    std::lock_guard lock{mutex_};
    if (env_.count(key)) return SettingSource::Env;
    if (file_.count(key)) return SettingSource::File;
    return SettingSource::Default;
}

std::string ConfigStore::effectiveValue(const std::string& key) const {
    std::lock_guard lock{mutex_};
    if (auto it = env_.find(key); it != env_.end()) return it->second;
    if (auto it = file_.find(key); it != file_.end()) return it->second;
    auto def = findSetting(key);
    return def ? def->defaultValue : "";
}

std::optional<std::string> ConfigStore::filePath() const {
    std::lock_guard lock{mutex_};
    return filePath_;
}

std::string ConfigStore::renderEnvBlock() const {
    const Config cfg = effectiveConfig();
    std::string out;
    for (const auto& def : settingSchema()) {
        std::string value = effectiveValue(def.name);
        const std::string name = def.name;
        // Defaults derived at start are written out as their effective value.
        if (value.empty()) {
            if (name == "HOST_ID") value = cfg.hostId;
            else if (name == "NMOS_SEED") value = cfg.nmosSeed;
            else if (name == "MXL_OUTPUT_DOMAIN_DIR") value = cfg.outputDomainDir;
            else if (name == "MXL_OUTPUT_DOMAIN_ID") value = cfg.outputDomainId;
        }
        out += name + "=" + value + "\n";
    }
    return out;
}

std::variant<ConfigStore::UpdateResult, std::string> ConfigStore::update(const std::map<std::string, std::optional<std::string>>& changes) {
    std::lock_guard lock{mutex_};
    auto next = file_;
    UpdateResult result;
    for (const auto& [key, value] : changes) {
        auto def = findSetting(key);
        if (!def) return "unknown config key " + key;
        if (env_.count(key)) return key + " is set via the environment";
        if (value && !value->empty()) next[key] = *value;
        else next.erase(key);
        result.changedKeys.push_back(key);
        if (def->apply == Apply::Restart) result.restartRequired.push_back(key);
        if (def->apply == Apply::Flow) result.flowKeys.push_back(key);
    }
    try {
        result.config = loadConfig(env_, next);
        if (next != file_) {
            if (!filePath_) return std::string("no config file (FRC_CONFIG_FILE or the state directory)");
            writeFlatFile(*filePath_, next);
        }
    } catch (const ConfigError& e) {
        return std::string(e.what());
    }
    file_ = std::move(next);
    return result;
}

}  // namespace frc
