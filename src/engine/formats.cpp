#include "engine/formats.hpp"

#include <algorithm>
#include <cstdlib>
#include <numeric>

namespace frc {

const std::vector<Rate>& supportedRates() {
    static const std::vector<Rate> rates = {{24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}, {30, 1}, {50, 1}, {60000, 1001}, {60, 1}};
    return rates;
}

bool sameRate(Rate a, Rate b) { return a.den > 0 && b.den > 0 && (__int128)a.num * b.den == (__int128)b.num * a.den; }

bool isSupportedRate(Rate r) {
    return std::any_of(supportedRates().begin(), supportedRates().end(), [&](Rate s) { return sameRate(r, s); });
}

std::optional<Rate> parseRate(const std::string& text) {
    static const struct { const char* name; Rate rate; } kNames[] = {
        {"23.98", {24000, 1001}}, {"23.976", {24000, 1001}}, {"24", {24, 1}}, {"25", {25, 1}}, {"29.97", {30000, 1001}},
        {"30", {30, 1}}, {"50", {50, 1}}, {"59.94", {60000, 1001}}, {"60", {60, 1}}};
    for (const auto& n : kNames)
        if (text == n.name) return n.rate;
    // A fraction: digits "/" digits.
    const auto slash = text.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size()) return std::nullopt;
    if (text.find_first_not_of("0123456789/") != std::string::npos || text.find('/', slash + 1) != std::string::npos) return std::nullopt;
    if (slash > 9 || text.size() - slash - 1 > 9) return std::nullopt;   // no overflow
    const Rate r{std::atoll(text.substr(0, slash).c_str()), std::atoll(text.substr(slash + 1).c_str())};
    if (r.num <= 0 || r.den <= 0 || !isSupportedRate(r)) return std::nullopt;
    const int64_t g = std::gcd(r.num, r.den);
    return Rate{r.num / g, r.den / g};
}

std::string rateName(Rate r) {
    static const struct { Rate rate; const char* name; } kNames[] = {
        {{24000, 1001}, "23.98"}, {{24, 1}, "24"}, {{25, 1}, "25"}, {{30000, 1001}, "29.97"}, {{30, 1}, "30"},
        {{50, 1}, "50"}, {{60000, 1001}, "59.94"}, {{60, 1}, "60"}};
    for (const auto& n : kNames)
        if (sameRate(r, n.rate)) return n.name;
    return std::to_string(r.num) + "/" + std::to_string(r.den);
}

std::string formatName(int height, Rate pictureRate, bool interlaced) {
    return std::to_string(height) + (interlaced ? "i" : "p") + rateName(pictureRate);
}

}  // namespace frc
