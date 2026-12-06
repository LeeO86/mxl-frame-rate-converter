#include "engine/v210.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <vector>

TEST_CASE("v210: stride") {
    CHECK(frc::v210Stride(1920) == 5120);
    CHECK(frc::v210Stride(1280) == 3456);
    CHECK(frc::v210Stride(6) == 128);
}

TEST_CASE("v210: pack then unpack gives the same codes (legal range)") {
    for (int w : {1920, 1280, 6, 54}) {
        const int h = 3, cw = w / 2;
        std::mt19937 rng(w);
        std::uniform_int_distribution<int> code(4, 1019);
        std::vector<uint16_t> y(w * h), cb(cw * h), cr(cw * h), y2(w * h), cb2(cw * h), cr2(cw * h);
        for (auto& v : y) v = code(rng);
        for (auto& v : cb) v = code(rng);
        for (auto& v : cr) v = code(rng);
        std::vector<uint8_t> buf(frc::v210Stride(w) * h);
        frc::v210Pack(y.data(), cb.data(), cr.data(), w, h, buf.data(), frc::v210Stride(w));
        frc::v210Unpack(buf.data(), frc::v210Stride(w), w, h, y2.data(), cb2.data(), cr2.data());
        CHECK(y == y2);
        CHECK(cb == cb2);
        CHECK(cr == cr2);
    }
}

TEST_CASE("v210: known group layout and clamping") {
    // Y0..Y5 = 100..105, Cb = 200, 201, 202, Cr = 300, 301, 302
    std::vector<uint16_t> y{100, 101, 102, 103, 104, 105}, cb{200, 201, 202}, cr{300, 301, 302};
    std::vector<uint8_t> buf(128);
    frc::v210Pack(y.data(), cb.data(), cr.data(), 6, 1, buf.data(), 128);
    const uint32_t* w = reinterpret_cast<const uint32_t*>(buf.data());
    CHECK(w[0] == (200u | 100u << 10 | 300u << 20));
    CHECK(w[1] == (101u | 201u << 10 | 102u << 20));
    CHECK(w[2] == (301u | 103u << 10 | 202u << 20));
    CHECK(w[3] == (104u | 302u << 10 | 105u << 20));
    y[0] = 0; y[1] = 1023;
    frc::v210Pack(y.data(), cb.data(), cr.data(), 6, 1, buf.data(), 128);
    CHECK(((w[0] >> 10) & 0x3ff) == 4u);
    CHECK((w[1] & 0x3ff) == 1019u);
}

TEST_CASE("v210: black and CPU blend") {
    const int w = 1920, h = 2, cw = w / 2;
    const size_t st = frc::v210Stride(w);
    std::vector<uint8_t> a(st * h), b(st * h), out(st * h);
    frc::v210Black(a.data(), st, h);
    std::vector<uint16_t> y(w * h), cb(cw * h), cr(cw * h);
    frc::v210Unpack(a.data(), st, w, h, y.data(), cb.data(), cr.data());
    CHECK(std::all_of(y.begin(), y.end(), [](uint16_t v) { return v == 64; }));
    CHECK(std::all_of(cb.begin(), cb.end(), [](uint16_t v) { return v == 512; }));
    CHECK(std::all_of(cr.begin(), cr.end(), [](uint16_t v) { return v == 512; }));

    std::vector<uint16_t> yb(w * h, 940), cbb(cw * h, 960), crb(cw * h, 64);
    frc::v210Pack(yb.data(), cbb.data(), crb.data(), w, h, b.data(), st);
    frc::v210Blend(a.data(), b.data(), 0.25f, out.data(), st, h);
    frc::v210Unpack(out.data(), st, w, h, y.data(), cb.data(), cr.data());
    CHECK(y[0] == 283);   // 64 · 0.75 + 940 · 0.25 = 283
    CHECK(cb[5] == 624);  // 512 · 0.75 + 960 · 0.25
    CHECK(cr[7] == 400);  // 512 · 0.75 + 64 · 0.25
    frc::v210Blend(a.data(), b.data(), 1.f, out.data(), st, h);
    CHECK(out == b);
    frc::v210Blend(a.data(), b.data(), 0.f, out.data(), st, h);
    CHECK(out == a);
}

TEST_CASE("v210: a field to a picture (CPU line average)") {
    const int w = 48, h = 6, fh = 3, cw = w / 2;
    const size_t stride = frc::v210Stride(w);
    std::vector<uint16_t> y(w * fh), cb(cw * fh), cr(cw * fh);
    for (int j = 0; j < fh; ++j) {
        for (int x = 0; x < w; ++x) y[j * w + x] = (uint16_t)(100 + 200 * j);
        for (int x = 0; x < cw; ++x) { cb[j * cw + x] = 512; cr[j * cw + x] = (uint16_t)(400 + 100 * j); }
    }
    std::vector<uint8_t> field(stride * fh), frame(stride * h);
    frc::v210Pack(y.data(), cb.data(), cr.data(), w, fh, field.data(), stride);
    std::vector<uint16_t> oy(w * h), ocb(cw * h), ocr(cw * h);
    // top field: rows 0, 2, 4 are the field; 1 and 3 averages; 5 (last) repeats row 4
    frc::v210FieldToFrame(field.data(), true, w, frame.data(), stride, h);
    frc::v210Unpack(frame.data(), stride, w, h, oy.data(), ocb.data(), ocr.data());
    CHECK(oy[0 * w] == 100);
    CHECK(oy[1 * w] == 200);
    CHECK(oy[2 * w] == 300);
    CHECK(oy[3 * w] == 400);
    CHECK(oy[5 * w] == 500);
    CHECK(ocr[1 * cw] == 450);
    // bottom field: rows 1, 3, 5 are the field; row 0 repeats row 1
    frc::v210FieldToFrame(field.data(), false, w, frame.data(), stride, h);
    frc::v210Unpack(frame.data(), stride, w, h, oy.data(), ocb.data(), ocr.data());
    CHECK(oy[0 * w] == 100);
    CHECK(oy[1 * w] == 100);
    CHECK(oy[2 * w] == 200);
    CHECK(oy[5 * w] == 500);
}
