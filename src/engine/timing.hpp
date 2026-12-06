#pragma once
// Which input pictures and which phase make output picture n (SPECIFICATION §2.1).
// Exact rational arithmetic on grain indexes: no rounding, so no drift over any run time.
#include <cstdint>

namespace frc {

struct Rate {
    int64_t num;   // frames per second = num / den, e.g. 60000/1001
    int64_t den;
};

struct Phase {
    int64_t a;     // input index of picture A; B is a + 1
    double alpha;  // 0 <= alpha < 1: position between A (0) and B (1)
};

// Output picture n shows the scene at tout(n) - delay. A is the last input picture at or before
// that time, alpha the fraction of an input frame from A towards B.
Phase phaseFor(int64_t n, Rate in, Rate out, int64_t delayNs);

// The delay D in whole output pictures: rounded up to the next output picture. Then output
// picture n shows the scene at tout(n − m), and output pictures that fall on an input picture
// (α = 0) are exact copies: 25 → 50 copies every second picture, 50 → 25 only drops, equal rates
// pass the pictures through (SPECIFICATION §2.1).
int64_t delayPictures(int64_t delayNs, Rate out);
// Length of m output pictures in ns, rounded down.
int64_t picturesToNs(int64_t m, Rate out);

}  // namespace frc
