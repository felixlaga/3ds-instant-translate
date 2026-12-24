#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "config.hpp"
#include "protocol.hpp"

namespace tr {

struct Rgb {
    uint8_t r, g, b;
    constexpr Rgb(uint8_t rr = 0, uint8_t gg = 0, uint8_t bb = 0) : r(rr), g(gg), b(bb) {}
};

// Abstract drawing surface so overlay rendering works identically on 3DS Screen and host unit tests.
class Canvas {
public:
    virtual ~Canvas() = default;
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual void fillRect(int x, int y, int w, int h, Rgb color) = 0;
    virtual void strokeRect(int x, int y, int w, int h, Rgb color) = 0;
    virtual void drawText(int x, int y, const std::string &text, Rgb color) = 0;
    virtual float measureText(const std::string &text) const = 0;
    virtual int lineHeight() const = 0;
};

struct OverlayState {
    OverlayLayout layout = OverlayLayout::InPlace;
    bool peekOriginal = false;
    int scrollLine = 0;
    int maxScrollLine = 0;
    std::string targetScreenName = "Top";
};

// Compute clamped on-screen box placement so translated cards never overflow 3DS screen bounds.
struct PlacedBox {
    int x, y, w, h;
    std::vector<std::string> lines;
};

std::vector<PlacedBox> layoutInPlaceBoxes(
    const TranslationResult &result,
    int screenW,
    int screenH,
    const Canvas &canvas);

// Render the top and bottom 3DS screens for an active translation result.
// Caller should first blit the captured RGB565 game background before calling renderOverlay().
void renderOverlayTop(
    Canvas &top,
    const TranslationResult &result,
    OverlayState &state,
    bool capturedWasTop);

void renderOverlayBottom(
    Canvas &bottom,
    const TranslationResult &result,
    OverlayState &state,
    bool capturedWasBottom);

// Render a sleek progress / status card on the bottom screen while translating over Wi-Fi.
void renderBusyCard(
    Canvas &bottom,
    const std::string &title,
    const std::string &subtitle,
    const std::string &hint = "Press [B] to cancel");

}  // namespace tr
