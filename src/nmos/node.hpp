#pragma once

#include <functional>
#include <memory>
#include <string>

#include "app/state.hpp"
#include "config/config.hpp"

namespace frc
{
// One NMOS node (nmos-cpp, FRC_WITH_NMOS): one video receiver, one video sender with its source
// and flow (SPECIFICATION §5, §6.1), BCP-007-03 MXL transport. Adapted from mxl-scopes.
class NmosNode
{
public:
    using RouteFn = std::function<void(Route const& route)>;

    NmosNode(Config config, RouteFn route);
    ~NmosNode();

    // Opens the Node and Connection APIs and registers. Throws when the port is taken or when
    // NMOS_ENABLE is set in a build without nmos-cpp.
    void start();
    // Deregisters (the IS-04 resources go away, node last) and stops.
    void stop();
    // True when the Query API knows the node (or no registry is set, or NMOS is off).
    [[nodiscard]] bool registered() const;
    // The output flow (one per process in 1.0): the source, flow, sender and the sender's IS-05
    // parameters follow. Safe to call before start().
    void setOutputFlow(std::string const& flowId, std::string const& domainId);
    // Shows a route restored at start in the receiver's IS-05 active and staged documents and
    // its IS-04 subscription. Does not call the route callback.
    void restoreRoute(Route const& route);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace frc
