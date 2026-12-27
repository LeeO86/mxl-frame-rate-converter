#pragma once
// The media threads (SPECIFICATION §2): the converter, which follows the routed input flow and builds
// each output picture from the input pictures around its time, and the TAI-paced output writer.
// Needs libmxl.
#include "app/state.hpp"
#include "config/config.hpp"
#include "ops/metrics.hpp"

#include <memory>
#include <string>

namespace frc {

class Pipeline {
public:
    Pipeline(Config config, AppState& state, Metrics& metrics);
    ~Pipeline();
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    // Creates or opens the output domain (ConfigError when it cannot) and starts the threads.
    void start();
    void stop();
    // Live keys (FRC_MODE, FRC_SNAP, FRC_ZERO_BONUS, FRC_HOLD_MS) take effect at the next picture.
    void applyLive(const Config& config);
    // Deletes the output domain directory if it has this instance's domain id (MXL_CLEANUP_ON_EXIT).
    void removeOwnDomain();
    std::string domainId() const;
    std::string outputFlowId() const;   // UUIDv5 from NMOS_SEED (§6.1)

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace frc
