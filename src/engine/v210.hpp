#pragma once
// v210 (10-bit 4:2:2, 6 pixels in 4 little-endian 32-bit words) on the CPU. The reference for the
// GPU kernels and for the tests. Row stride is ceil(width / 48) * 128 bytes.
//   w0: Cb0 | Y0 << 10 | Cr0 << 20     w1: Y1 | Cb2 << 10 | Y2 << 20
//   w2: Cr2 | Y3 << 10 | Cb4 << 20     w3: Y4 | Cr4 << 10 | Y5 << 20
#include <cstddef>
#include <cstdint>

namespace frc {

inline size_t v210Stride(int width) { return (size_t)((width + 47) / 48) * 128; }

// Planar 4:2:2: y is width × height, cb and cr are width / 2 × height. Width must be even.
void v210Unpack(const uint8_t* src, size_t stride, int width, int height, uint16_t* y, uint16_t* cb, uint16_t* cr);
// Values are clamped to 4..1019 (v210 reserves 0–3 and 1020–1023).
void v210Pack(const uint16_t* y, const uint16_t* cb, const uint16_t* cr, int width, int height, uint8_t* dst, size_t stride);

}  // namespace frc

namespace frc {

// Limited-range black (Y 64, Cb Cr 512) over the whole buffer.
void v210Black(uint8_t* dst, size_t stride, int height);
// (1 - wb) · a + wb · b, sample by sample, rounded; the CPU path of blend and nearest (§4.6).
void v210Blend(const uint8_t* a, const uint8_t* b, float wb, uint8_t* dst, size_t stride, int height);
// A field (height / 2 rows) to a full picture: its rows in place (top: rows 0, 2, …), each missing
// row the average of the rows above and below. The CPU path of deinterlacing without a GPU (§4.8).
void v210FieldToFrame(const uint8_t* field, bool top, int width, uint8_t* dst, size_t stride, int height);

}  // namespace frc
