#pragma once
// The config layers (SPECIFICATION §7): environment > file > defaults. The file is flat JSON with
// string values, written atomically. Keys the environment sets cannot be changed over REST.
#include "config/config.hpp"

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace frc {

enum class SettingSource { Default, File, Env };
const char* settingSourceName(SettingSource source);

class ConfigStore {
public:
    explicit ConfigStore(std::map<std::string, std::string> env);

    Config effectiveConfig() const;
    SettingSource sourceOf(const std::string& key) const;
    std::string effectiveValue(const std::string& key) const;
    std::optional<std::string> filePath() const;
    // Called once the state directory is known, when FRC_CONFIG_FILE is empty.
    void useFile(std::string path);
    // KEY=value lines of every setting (GET /api/v1/config/env).
    std::string renderEnvBlock() const;

    struct UpdateResult {
        Config config;
        std::vector<std::string> changedKeys, restartRequired, flowKeys;
    };
    // PUT /api/v1/config: a null value removes the key from the file. Error text on failure.
    std::variant<UpdateResult, std::string> update(const std::map<std::string, std::optional<std::string>>& changes);

private:
    std::map<std::string, std::string> env_;
    std::optional<std::string> filePath_;
    mutable std::mutex mutex_;
    std::map<std::string, std::string> file_;
};

}  // namespace frc
