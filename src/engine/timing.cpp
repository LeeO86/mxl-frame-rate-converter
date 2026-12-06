#include "engine/timing.hpp"

namespace frc {

Phase phaseFor(int64_t n, Rate in, Rate out, int64_t delayNs) {
    // s / Tin = (n * out.den / out.num - delay / 1e9) * in.num / in.den = X / Y
    using i128 = __int128;
    const i128 g = 1000000000;
    const i128 x = (i128)n * out.den * in.num * g - (i128)delayNs * out.num * in.num;
    const i128 y = (i128)out.num * in.den * g;
    i128 a = x / y, r = x % y;
    if (r < 0) { r += y; --a; }   // floor for times before the epoch
    return Phase{(int64_t)a, (double)r / (double)y};
}

int64_t delayPictures(int64_t delayNs, Rate out) {
    using i128 = __int128;
    const i128 x = (i128)delayNs * out.num, y = (i128)1000000000 * out.den;
    return (int64_t)((x + y - 1) / y);
}

int64_t picturesToNs(int64_t m, Rate out) { return (int64_t)((__int128)m * out.den * 1000000000 / out.num); }

}  // namespace frc
