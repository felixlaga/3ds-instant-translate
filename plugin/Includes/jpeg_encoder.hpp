#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace tr {

// Streaming Baseline JPEG (SOF0, YCbCr 4:4:4) encoder with tiny RAM usage (~10 KB scratch).
// 4:4:4 preserves crisp Japanese kanji and small colored 3DS game fonts without chroma blur.
//
// `rowProvider(y, rgbOut)` fills `rgbOut` with `width * 3` bytes of RGB888 for scanline y.
// Returns true on success and fills `jpegOut` with a standard JFIF JPEG image.
bool encodeBaselineJpeg(
    int width,
    int height,
    int quality,
    const std::function<void(int y, uint8_t *rgbOut)> &rowProvider,
    std::vector<uint8_t> &jpegOut);

}  // namespace tr
