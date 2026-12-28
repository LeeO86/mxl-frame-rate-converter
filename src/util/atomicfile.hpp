#pragma once
// State files (config.json, routes.json): write, sync, rename, so a copy taken at any time is complete.
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <string>

namespace frc
{
inline bool writeFileAtomic(std::string const& path, std::string const& text)
{
    std::string const tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        out << text;
        if (!out.flush())
        {
            return false;
        }
    }
    int const fd = ::open(tmp.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0)
    {
        return false;
    }
    bool const synced = ::fsync(fd) == 0;
    ::close(fd);
    return synced && std::rename(tmp.c_str(), path.c_str()) == 0;
}
} // namespace frc
