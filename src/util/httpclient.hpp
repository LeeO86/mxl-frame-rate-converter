#pragma once

#include <string>

namespace frc
{
struct HttpResult
{
    int status = 0;
    std::string body;
};

HttpResult httpGet(std::string const& url, int timeoutMs);
} // namespace frc
