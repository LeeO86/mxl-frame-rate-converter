#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace frc
{
struct DomainInfo
{
    std::string path;
    std::string id;
    std::string label;
    bool mirror = false;
};

// Direct children of root that contain domain_def.json. Identity is the id field.
// Mirror domains (x-mxl-fabrics-agent.mirror == true) are included. Unknown JSON fields are ignored.
std::vector<DomainInfo> scanDomains(std::string const& root);
// The domain with this id. A mirror can carry the id of its origin: the one that has the flow wins,
// then the one where the flow is written now (live, asked only when several have the flow: a killed
// writer leaves its files), then the one that is not a mirror.
std::optional<DomainInfo> resolveDomain(std::string const& root, std::string const& id, std::string const& flowId,
    std::function<bool(std::string const& domainDir)> const& live = {});
bool isMirrorDomain(std::string const& domainDir);
std::optional<std::string> readDomainId(std::string const& domainDir);
// True when a process has a flow of this domain open for writing: MXL writers hold a shared lock on the
// flow's data file, readers none (mxlGarbageCollectFlows tests the same way).
bool hasActiveWriter(std::string const& domainDir);
// Removes the flows with these ids that nobody writes. Everything else in the directory stays.
void removeOwnDeadFlows(std::string const& domainDir, std::vector<std::string> const& ownFlows);
// Removes the own flows and, when nothing else is in the directory, the directory. It stays when it has another id
// or when somebody writes a flow in it, and when it is the MXL root (scanRoot) itself. Returns "" when it is gone, else the reason.
std::string removeDomain(std::string const& domainDir, std::string const& id, std::vector<std::string> const& ownFlows,
    std::string const& scanRoot);
} // namespace frc
