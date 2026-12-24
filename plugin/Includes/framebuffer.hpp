#pragma once

#include <cstddef>
#include <cstdint>

namespace tr {

// Matches GSPGPU_FramebufferFormat values in libctru.
enum PixelFormat : int {
    FmtRGBA8 = 0,   // 4 bytes: A, B, G, R
    FmtBGR8 = 1,    // 3 bytes: B, G, R
    FmtRGB565 = 2,  // 2 bytes: little-endian RRRRRGGGGGGBBBBB
    FmtRGB5A1 = 3,  // 2 bytes: little-endian RRRRRGGGGGBBBBBA
    FmtRGBA4 = 4,   // 2 bytes: little-endian RRRRGGGGBBBBAAAA
};

struct FramebufferView {
    uint8_t *base = nullptr;
    int width = 0;    // 400 (top) or 320 (bottom)
    int height = 240; // always 240 on 3DS
    int stride = 0;   // bytes per column (>= height * bpp)
    int bpp = 3;      // bytes per pixel (2, 3, or 4)
    int format = FmtBGR8;
};

// Decode a single pixel at (x, y) where (0, 0) is top-left of screen into RGB888.
void readFramebufferPixelRGB(const FramebufferView &fb, int x, int y, uint8_t &r, uint8_t &g, uint8_t &b);

// Extract a single horizontal scanline y (0..height-1) into row-major RGB888 (width * 3 bytes).
void readFramebufferRowRGB(const FramebufferView &fb, int y, uint8_t *rgbOut);

// Pack an RGB888 pixel into native 3DS framebuffer bytes.
void encodeFramebufferPixel(uint8_t r, uint8_t g, uint8_t b, int format, uint8_t *out);

// Capture the entire screen into a compact row-major RGB565 snapshot (width * height uint16_t pixels).
void captureRGB565(const FramebufferView &fb, uint16_t *rgb565Out);

// Blit a row-major RGB565 snapshot back into a 3DS framebuffer with optional brightness scaling
// (dimPercent in 0..100, where 100 = original brightness, 55 = dimmed background).
void blitRGB565(const FramebufferView &fb, const uint16_t *rgb565In, int dimPercent = 100);

// Fast sampled 64-bit perceptual hash across the framebuffer for auto-translate change detection.
// Quantizes colors to 4 bits per channel so minor compression/animation noise doesn't retrigger.
uint64_t hashFramebufferDialogue(const FramebufferView &fb);

}  // namespace tr
