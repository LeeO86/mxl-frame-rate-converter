#include "domain/scan.hpp"

#include "util/jsonutil.hpp"
#include "util/uuid.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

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

// The id in small letters: the same UUID can be written with capital letters.
std::optional<std::string> idOf(picojson::value const& root)
{
    auto const id = json::fieldString(root, "id");
    auto const uuid = parseUuid(id.value_or(""));
    return uuid ? uuid : id;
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
    return idOf(*root);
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
        auto const id = idOf(*def);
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

bool hasActiveWriter(std::string const& domainDir)
{
    std::error_code ec;
    for (auto const& entry : std::filesystem::directory_iterator(domainDir, ec))
    {
        if (entry.path().extension() != ".mxl-flow")
        {
            continue;
        }
        int const fd = ::open((entry.path() / "data").c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
        {
            continue;
        }
        bool const active = ::flock(fd, LOCK_EX | LOCK_NB) != 0;
        ::close(fd);
        if (active)
        {
            return true;
        }
    }
    return false;
}

std::string removeDomain(std::string const& domainDir, std::string const& id)
{
    if (readDomainId(domainDir) != id)
    {
        return "its id is not the id of this instance";
    }
    std::error_code ec;
    for (std::filesystem::directory_iterator it(domainDir, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code missing;
        if (std::filesystem::exists(it->path() / "domain_def.json", missing))
        {
            return "it contains another domain";
        }
    }
    if (!ec && hasActiveWriter(domainDir))
    {
        return "another process writes a flow in it";
    }
    if (!ec)
    {
        std::filesystem::remove_all(domainDir, ec);
    }
    return ec ? ec.message() : std::string{};
}
} // namespace frc
