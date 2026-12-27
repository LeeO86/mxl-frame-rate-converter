#include "domain/scan.hpp"

#include "util/jsonutil.hpp"

#include <filesystem>
#include <fstream>

namespace frc
{
namespace
{
std::optional<picojson::value> readJson(std::filesystem::path const& file)
{
    std::ifstream in(file);
    if (!in)
    {
        return std::nullopt;
    }
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    auto const root = json::parse(body, error);
    if (!error.empty())
    {
        return std::nullopt;
    }
    return root;
}

bool mirrorFlag(picojson::value const& root)
{
    if (!root.is<picojson::object>())
    {
        return false;
    }
    auto const& obj = root.get<picojson::object>();
    auto const it = obj.find("x-mxl-fabrics-agent");
    if (it == obj.end() || !it->second.is<picojson::object>())
    {
        return false;
    }
    auto const& marker = it->second.get<picojson::object>();
    auto const flag = marker.find("mirror");
    return flag != marker.end() && flag->second.is<bool>() && flag->second.get<bool>();
}
} // namespace

std::optional<std::string> readDomainId(std::string const& domainDir)
{
    auto const root = readJson(std::filesystem::path(domainDir) / "domain_def.json");
    if (!root)
    {
        return std::nullopt;
    }
    return json::fieldString(*root, "id");
}

bool isMirrorDomain(std::string const& domainDir)
{
    auto const root = readJson(std::filesystem::path(domainDir) / "domain_def.json");
    return root && mirrorFlag(*root);
}

std::vector<DomainInfo> scanDomains(std::string const& root)
{
    std::vector<DomainInfo> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec))
    {
        return out;
    }
    for (auto const& entry : std::filesystem::directory_iterator(root, ec))
    {
        if (ec || !entry.is_directory())
        {
            continue;
        }
        auto const def = readJson(entry.path() / "domain_def.json");
        if (!def)
        {
            continue;
        }
        auto const id = json::fieldString(*def, "id");
        if (!id || id->empty())
        {
            continue;
        }
        DomainInfo info;
        info.path = entry.path().string();
        info.id = *id;
        info.label = json::fieldString(*def, "label").value_or("");
        info.mirror = mirrorFlag(*def);
        out.push_back(std::move(info));
    }
    return out;
}

std::optional<DomainInfo> resolveDomain(std::string const& root, std::string const& id, std::string const& flowId,
    std::function<bool(std::string const&)> const& live)
{
    std::vector<DomainInfo> withFlow, without;
    for (auto const& domain : scanDomains(root))
    {
        if (domain.id == id)
        {
            std::error_code ec;
            bool const hasFlow = std::filesystem::exists(std::filesystem::path(domain.path) / (flowId + ".mxl-flow"), ec);
            (hasFlow ? withFlow : without).push_back(domain);
        }
    }
    auto const& candidates = withFlow.empty() ? without : withFlow;
    std::optional<DomainInfo> best;
    int bestRank = -1;
    for (auto const& domain : candidates)
    {
        bool const isLive = withFlow.size() > 1 && live && live(domain.path);
        int const rank = (isLive ? 2 : 0) + (domain.mirror ? 0 : 1);
        if (rank > bestRank)
        {
            best = domain;
            bestRank = rank;
        }
    }
    return best;
}

bool removeDomain(std::string const& domainDir, std::string const& id)
{
    if (readDomainId(domainDir) != id)
    {
        return false;
    }
    std::error_code ec;
    for (std::filesystem::directory_iterator it(domainDir, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code missing;
        if (std::filesystem::exists(it->path() / "domain_def.json", missing))
        {
            return false;
        }
    }
    if (ec)
    {
        return false;
    }
    std::filesystem::remove_all(domainDir, ec);
    return !ec;
}
} // namespace frc
