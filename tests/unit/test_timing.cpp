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

// ------------------------------------------------------------------ any rate pair (§2.1)
#include "engine/formats.hpp"

#include <vector>

TEST_CASE("formats: rate names, parsing and the format name") {
    CHECK(frc::parseRate("59.94")->num == 60000);
    CHECK(frc::parseRate("23.976")->den == 1001);
    CHECK(frc::parseRate("100/2")->num == 50);   // reduced
    CHECK(!frc::parseRate("48"));
    CHECK(!frc::parseRate("120/1"));
    CHECK(!frc::parseRate("/1"));
    CHECK(!frc::parseRate("50/"));
    CHECK(!frc::parseRate("5x/1"));
    CHECK(frc::rateName(Rate{30000, 1001}) == "29.97");
    CHECK(frc::formatName(1080, Rate{60000, 1001}, false) == "1080p59.94");
    CHECK(frc::formatName(1080, Rate{50, 1}, true) == "1080i50");
}

TEST_CASE("delay: rounded up to whole output pictures") {
    CHECK(frc::delayPictures(50'000'000, Rate{50, 1}) == 3);   // 50 ms → 60 ms
    CHECK(frc::delayPictures(60'000'000, Rate{50, 1}) == 3);
    CHECK(frc::delayPictures(50'000'000, Rate{25, 1}) == 2);   // 80 ms
    CHECK(frc::delayPictures(50'000'000, Rate{60000, 1001}) == 3);   // 50.05 ms
    CHECK(frc::picturesToNs(3, Rate{50, 1}) == 60'000'000);
    CHECK(frc::picturesToNs(3, Rate{60000, 1001}) == 50'050'000);
}

TEST_CASE("phase: every supported pair, aligned delay: no drift, A only moves on, copies where pictures coincide") {
    const auto& rates = frc::supportedRates();
    const int64_t base = int64_t(1) << 36;   // TAI-sized indexes
    for (Rate in : rates)
        for (Rate out : rates) {
            CAPTURE(frc::rateName(in));
            CAPTURE(frc::rateName(out));
            const int64_t m = frc::delayPictures(50'000'000, out);
            auto prev = phaseFor(base - 1 - m, in, out, 0);
            for (int64_t n = base; n < base + 3000; ++n) {
                auto p = phaseFor(n - m, in, out, 0);
                REQUIRE(p.alpha >= 0.0);
                REQUIRE(p.alpha < 1.0);
                REQUIRE(p.a >= prev.a);
                // a + alpha is tout(n - m) in input pictures, exactly
                const double expect = (double)((__int128)(n - m) * out.den * in.num % ((__int128)out.num * in.den)) / (double)((__int128)out.num * in.den);
                REQUIRE(p.alpha == doctest::Approx(expect).epsilon(1e-9));
                prev = p;
            }
        }
}

TEST_CASE("phase: integer ratios copy and drop exactly") {
    const int64_t m = frc::delayPictures(50'000'000, Rate{50, 1});
    // 25 → 50: every second output is an input picture, the others are half-way.
    std::vector<double> alphas;
    for (int64_t n = 1000 + m; n < 1008 + m; ++n) alphas.push_back(phaseFor(n - m, Rate{25, 1}, Rate{50, 1}, 0).alpha);
    for (size_t i = 0; i < alphas.size(); ++i) CHECK(alphas[i] == doctest::Approx(i % 2 == 0 ? 0.0 : 0.5));
    // 50 → 25: only drops, every second input picture, alpha 0.
    const int64_t m25 = frc::delayPictures(50'000'000, Rate{25, 1});
    for (int64_t n = 1000; n < 1010; ++n) {
        auto p = phaseFor(n - m25, Rate{50, 1}, Rate{25, 1}, 0);
        CHECK(p.alpha == 0.0);
        CHECK(p.a == 2 * (n - m25));
    }
    // equal rates pass through
    for (int64_t n = 1000; n < 1010; ++n) CHECK(phaseFor(n - 3, Rate{60000, 1001}, Rate{60000, 1001}, 0).alpha == 0.0);
}
