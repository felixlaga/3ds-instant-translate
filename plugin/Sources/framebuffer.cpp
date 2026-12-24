#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "framebuffer.hpp"

#include <algorithm>

namespace tr {

namespace {
inline const uint8_t *pixelPtr(const FramebufferView &fb, int x, int y) {
    // 3DS screens are stored column-major, bottom-to-top:
    // column x starts at base + x * stride; screen y=0 (top) is at index (height - 1).
    return fb.base + static_cast<size_t>(x) * static_cast<size_t>(fb.stride) +
           static_cast<size_t>(fb.height - 1 - y) * static_cast<size_t>(fb.bpp);
}

inline uint8_t *pixelPtrMut(const FramebufferView &fb, int x, int y) {
    return fb.base + static_cast<size_t>(x) * static_cast<size_t>(fb.stride) +
           static_cast<size_t>(fb.height - 1 - y) * static_cast<size_t>(fb.bpp);
}

inline void decodePixel(const uint8_t *px, int format, uint8_t &r, uint8_t &g, uint8_t &b) {
    switch (format) {
        case FmtRGBA8:  // Memory order: A, B, G, R
            r = px[3];
            g = px[2];
            b = px[1];
            return;
        case FmtBGR8:   // Memory order: B, G, R
            r = px[2];
            g = px[1];
            b = px[0];
            return;
        case FmtRGB565: {
            uint16_t v = static_cast<uint16_t>(px[0] | (px[1] << 8));
            uint8_t r5 = static_cast<uint8_t>((v >> 11) & 0x1F);
            uint8_t g6 = static_cast<uint8_t>((v >> 5) & 0x3F);
            uint8_t b5 = static_cast<uint8_t>(v & 0x1F);
            r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
            g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
            b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
            return;
        }
        case FmtRGB5A1: {
            uint16_t v = static_cast<uint16_t>(px[0] | (px[1] << 8));
            uint8_t r5 = static_cast<uint8_t>((v >> 11) & 0x1F);
            uint8_t g5 = static_cast<uint8_t>((v >> 6) & 0x1F);
            uint8_t b5 = static_cast<uint8_t>((v >> 1) & 0x1F);
            r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
            g = static_cast<uint8_t>((g5 << 3) | (g5 >> 2));
            b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
            return;
        }
        case FmtRGBA4:
        default: {
            uint16_t v = static_cast<uint16_t>(px[0] | (px[1] << 8));
            uint8_t r4 = static_cast<uint8_t>((v >> 12) & 0x0F);
            uint8_t g4 = static_cast<uint8_t>((v >> 8) & 0x0F);
            uint8_t b4 = static_cast<uint8_t>((v >> 4) & 0x0F);
            r = static_cast<uint8_t>((r4 << 4) | r4);
            g = static_cast<uint8_t>((g4 << 4) | g4);
            b = static_cast<uint8_t>((b4 << 4) | b4);
            return;
        }
    }
}
}  // namespace

void readFramebufferPixelRGB(const FramebufferView &fb, int x, int y, uint8_t &r, uint8_t &g, uint8_t &b) {
    if (!fb.base || x < 0 || y < 0 || x >= fb.width || y >= fb.height) {
        r = g = b = 0;
        return;
    }
    decodePixel(pixelPtr(fb, x, y), fb.format, r, g, b);
}

void readFramebufferRowRGB(const FramebufferView &fb, int y, uint8_t *rgbOut) {
    if (!fb.base || !rgbOut || y < 0 || y >= fb.height) return;
    const size_t yOffset = static_cast<size_t>(fb.height - 1 - y) * static_cast<size_t>(fb.bpp);
    const uint8_t *col = fb.base + yOffset;
    const size_t stride = static_cast<size_t>(fb.stride);
    for (int x = 0; x < fb.width; x++, col += stride, rgbOut += 3) {
        decodePixel(col, fb.format, rgbOut[0], rgbOut[1], rgbOut[2]);
    }
}

void encodeFramebufferPixel(uint8_t r, uint8_t g, uint8_t b, int format, uint8_t *out) {
    switch (format) {
        case FmtRGBA8:
            out[0] = 0xFF;
            out[1] = b;
            out[2] = g;
            out[3] = r;
            return;
        case FmtBGR8:
            out[0] = b;
            out[1] = g;
            out[2] = r;
            return;
        case FmtRGB565: {
            uint16_t v = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            out[0] = static_cast<uint8_t>(v & 0xFF);
            out[1] = static_cast<uint8_t>(v >> 8);
            return;
        }
        case FmtRGB5A1: {
            uint16_t v = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1);
            out[0] = static_cast<uint8_t>(v & 0xFF);
            out[1] = static_cast<uint8_t>(v >> 8);
            return;
        }
        case FmtRGBA4:
        default: {
            uint16_t v = static_cast<uint16_t>(((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | 0x0F);
            out[0] = static_cast<uint8_t>(v & 0xFF);
            out[1] = static_cast<uint8_t>(v >> 8);
            return;
        }
    }
}

void captureRGB565(const FramebufferView &fb, uint16_t *rgb565Out) {
    if (!fb.base || !rgb565Out) return;
    for (int x = 0; x < fb.width; x++) {
        const uint8_t *col = fb.base + static_cast<size_t>(x) * static_cast<size_t>(fb.stride);
        for (int k = 0; k < fb.height; k++, col += fb.bpp) {
            uint8_t r, g, b;
            decodePixel(col, fb.format, r, g, b);
            int y = fb.height - 1 - k;
            rgb565Out[y * fb.width + x] =
                static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
}

void blitRGB565(const FramebufferView &fb, const uint16_t *rgb565In, int dimPercent) {
    if (!fb.base || !rgb565In) return;
    const int scale = std::max(0, std::min(100, dimPercent));
    uint8_t encoded[4];
    for (int x = 0; x < fb.width; x++) {
        uint8_t *col = pixelPtrMut(fb, x, fb.height - 1);
        for (int k = 0; k < fb.height; k++, col += fb.bpp) {
            int y = fb.height - 1 - k;
            uint16_t v = rgb565In[y * fb.width + x];
            uint8_t r = static_cast<uint8_t>(((v >> 11) & 0x1F) << 3);
            uint8_t g = static_cast<uint8_t>(((v >> 5) & 0x3F) << 2);
            uint8_t b = static_cast<uint8_t>((v & 0x1F) << 3);
            if (scale < 100) {
                r = static_cast<uint8_t>((r * scale) / 100);
                g = static_cast<uint8_t>((g * scale) / 100);
                b = static_cast<uint8_t>((b * scale) / 100);
            }
            encodeFramebufferPixel(r, g, b, fb.format, encoded);
            for (int i = 0; i < fb.bpp; i++) col[i] = encoded[i];
        }
    }
}

uint64_t hashFramebufferDialogue(const FramebufferView &fb) {
    if (!fb.base || fb.width <= 0 || fb.height <= 0) return 0;
    // FNV-1a 64-bit hash over a 25x15 grid (375 pixels), quantized to 3-bit luma buckets
    // so subtle background animation doesn't trigger redundant API calls.
    uint64_t h = 14695981039346656037ULL;
    const int stepX = std::max(1, fb.width / 25);
    const int stepY = std::max(1, fb.height / 15);
    for (int y = stepY / 2; y < fb.height; y += stepY) {
        for (int x = stepX / 2; x < fb.width; x += stepX) {
            uint8_t r, g, b;
            readFramebufferPixelRGB(fb, x, y, r, g, b);
            uint8_t bucket = static_cast<uint8_t>(((r >> 5) << 4) | ((g >> 5) << 2) | (b >> 6));
            h ^= bucket;
            h *= 1099511628211ULL;
        }
    }
    return h;
}

}  // namespace tr
