#include "engine/timing.hpp"

#include <doctest/doctest.h>

#include <cmath>

using frc::phaseFor;
using frc::Rate;

static constexpr Rate k5994{60000, 1001};
static constexpr Rate k50{50, 1};

TEST_CASE("phase: zero delay at time 0 is input picture 0") {
    auto p = phaseFor(0, k5994, k50, 0);
    CHECK(p.a == 0);
    CHECK(p.alpha == doctest::Approx(0.0));
}

TEST_CASE("phase: 59.94 -> 50 matches the floating point formula") {
    const int64_t delay = 50'000'000;
    for (int64_t n = 0; n < 5000; ++n) {
        double s = n / 50.0 - delay / 1e9;
        double k = s * 60000.0 / 1001.0;
        auto p = phaseFor(n, k5994, k50, delay);
        // compare a + alpha: on exact hits (k whole) the double k may round to just below
        CHECK((double)p.a + p.alpha == doctest::Approx(k).epsilon(1e-12));
    }
}

TEST_CASE("phase: alpha stays in [0, 1) and A never steps back, also at TAI-sized indexes") {
    // n around 2^36: a TAI time of about 43 years at 50 Hz
    const int64_t base = int64_t(1) << 36;
    auto prev = phaseFor(base - 1, k5994, k50, 60'000'000);
    int unused = 0;
    for (int64_t n = base; n < base + 30000; ++n) {
        auto p = phaseFor(n, k5994, k50, 60'000'000);
        REQUIRE(p.alpha >= 0.0);
        REQUIRE(p.alpha < 1.0);
        REQUIRE(p.a > prev.a);        // 50 < 59.94: every output moves on by at least one input
        REQUIRE(p.a - prev.a <= 2);   // and by at most two
        unused += (int)(p.a - prev.a - 1);
        prev = p;
    }
    // about one input pair in six is not used: 30000 outputs span 35964 inputs
    CHECK(unused == doctest::Approx(30000 * (60000.0 / 1001.0 / 50.0 - 1.0)).epsilon(0.001));
}

TEST_CASE("phase: the cadence repeats exactly every 1001 outputs (1200 inputs)") {
    for (int64_t n = 0; n < 1001; ++n) {
        auto p = phaseFor(n, k5994, k50, 40'000'000), q = phaseFor(n + 1001, k5994, k50, 40'000'000);
        CHECK(q.a == p.a + 1200);
        CHECK(q.alpha == p.alpha);
    }
}

TEST_CASE("phase: times before the epoch floor correctly") {
    auto p = phaseFor(0, k5994, k50, 10'000'000);   // 10 ms before input 0
    CHECK(p.a == -1);
    CHECK(p.alpha == doctest::Approx(1.0 - 0.010 * 60000.0 / 1001.0));
}
