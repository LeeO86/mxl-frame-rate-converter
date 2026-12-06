#pragma once
// Picture rates and format names (SPECIFICATION §1.1, §5, §6). Plain C++, no CUDA, no libmxl.
#include "engine/timing.hpp"

#include <optional>
#include <string>
#include <vector>

namespace frc {

// The progressive picture rates the converter reads and writes: 23.98, 24, 25, 29.97, 30, 50,
// 59.94 and 60 pictures per second.
const std::vector<Rate>& supportedRates();
bool sameRate(Rate a, Rate b);   // equal as fractions (50/1 == 100/2)
bool isSupportedRate(Rate r);

// "23.98" (also "23.976"), "24", "25", "29.97", "30", "50", "59.94", "60", or a fraction such as
// "60000/1001". nullopt for anything else, also for rates outside supportedRates().
std::optional<Rate> parseRate(const std::string& text);
// "59.94", "50", "23.98"; another rate as "num/den".
std::string rateName(Rate r);
// "1080p59.94"; interlaced flows by their field rate, as broadcast names them: "1080i50".
std::string formatName(int height, Rate pictureRate, bool interlaced);

}  // namespace frc
