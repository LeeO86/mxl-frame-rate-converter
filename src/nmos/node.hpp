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

    // IS-05 master_enable of the sender: called for every change, with the address of the client.
    using SenderFn = std::function<void(bool enable, std::string const& client)>;

    // `senderEnabled`: the sender's state at the start.
    NmosNode(Config config, RouteFn route, SenderFn sender, bool senderEnabled);
    ~NmosNode();

    // Opens the Node and Connection APIs and registers, with the output flow (one per process in
    // 1.0): its source, flow, sender and the sender's IS-05 parameters. Throws when the port is
    // taken or when NMOS_ENABLE is set in a build without nmos-cpp.
    void start(std::string const& flowId, std::string const& domainId);
    // Deregisters (the IS-04 resources go away, node last) and stops.
    void stop();
    // True when the Query API knows the node (or no registry is set, or NMOS is off).
    [[nodiscard]] bool registered() const;
    // Shows a route restored at start in the receiver's IS-05 active and staged documents and
    // its IS-04 subscription. Does not call the route callback.
    void restoreRoute(Route const& route);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace frc
