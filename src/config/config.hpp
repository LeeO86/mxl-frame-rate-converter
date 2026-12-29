#pragma once
// Settings (SPECIFICATION §7): env > FRC_CONFIG_FILE (else <FRC_STATE_DIR>/config.json) > defaults.
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace frc {

class ConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// When a changed key takes effect: at once, with a new output flow, or after a restart.
enum class Apply { Live, Flow, Restart };

struct Config {
    // Function settings (§7.1).
    std::string mode = "motion";   // motion, blend, nearest
    int outputRateNum = 50, outputRateDen = 1;
    int delayMs = 50;
    double snap = 0.02;
    double zeroBonus = 1.5;
    int gpu = 0;
    int holdMs = 1000;
    std::string stateDir = "/config";
    std::string configFile;

    // Platform settings (§7.2).
    std::string hostId;
    std::string scanPath = "/Volumes/mxl";
    std::string outputDomainDir;
    std::string outputDomainId;
    bool outputDomainIdSet = false;   // MXL_OUTPUT_DOMAIN_ID was given: a directory with another id is refused
    std::uint64_t historyNs = 200000000;
    bool cleanupOnExit = false;
    bool nmosEnable = true;
    std::string nmosRegistryAddress;
    int nmosRegistryPort = 3210;
    std::string nmosQueryAddress;
    int nmosQueryPort = 3211;
    bool nmosDnsSd = false;
    int nmosPort = 3352;
    std::string nmosSeed;
    std::string nmosLabel;
    std::string nmosHostAddress;
    std::map<std::string, std::vector<std::string>> nmosTags;   // on the node and the device
    bool webEnable = true;
    int webPort = 8200;
    std::string logLevel = "info";
    std::string logFormat = "json";
    int shutdownTimeoutS = 10;
};

struct SettingDef {
    const char* name;
    const char* defaultValue;
    Apply apply = Apply::Restart;
};

const std::vector<SettingDef>& settingSchema();
std::optional<SettingDef> findSetting(const std::string& key);

// env overrides file. Unknown keys in `file` throw; environment variables outside the schema are
// ignored, an empty value means not set. Invalid values throw ConfigError (exit 78).
Config loadConfig(const std::map<std::string, std::string>& env, const std::map<std::string, std::string>& file);

std::string hostnameString();

}  // namespace frc
