#include "overlay.hpp"

#include <algorithm>
#include <cstdio>

#include "text_wrap.hpp"

namespace tr {

namespace {
// Clean dark game-HUD palette with high contrast on Nintendo 3DS LCD screens
constexpr Rgb kBgDark(14, 18, 26);
constexpr Rgb kCardBg(20, 26, 36);
constexpr Rgb kCardBorder(82, 148, 226);
constexpr Rgb kHeaderBg(26, 38, 56);
constexpr Rgb kTextMain(244, 247, 252);
constexpr Rgb kTextMuted(152, 166, 186);
constexpr Rgb kAccent(96, 182, 255);
constexpr Rgb kWarn(255, 178, 86);
constexpr Rgb kErr(255, 108, 108);

std::string layoutLabel(OverlayLayout layout) {
    switch (layout) {
        case OverlayLayout::InPlace: return "In-Place";
        case OverlayLayout::SubtitleCard: return "Subtitle";
        case OverlayLayout::FullReader: return "Reader";
    }
    return "In-Place";
}
}  // namespace

std::vector<PlacedBox> layoutInPlaceBoxes(
    const TranslationResult &result,
    int screenW,
    int screenH,
    const Canvas &canvas) {
    std::vector<PlacedBox> placed;
    const int lh = std::max(12, canvas.lineHeight());
    const int padX = 5;
    const int padY = 3;
    const auto measure = [&](const std::string &s) { return canvas.measureText(s); };

    for (const auto &box : result.boxes) {
        int maxW = std::max(box.w, 120);
        if (maxW > screenW - 8) maxW = screenW - 8;

        auto lines = wrapTextLines(box.text, static_cast<float>(maxW - padX * 2), measure);
        if (lines.empty()) continue;

        float widest = 0.0f;
        for (const auto &ln : lines) {
            widest = std::max(widest, canvas.measureText(ln));
        }

        int finalW = std::max(box.w, static_cast<int>(widest) + padX * 2 + 2);
        finalW = std::min(finalW, screenW - 8);

        int finalH = static_cast<int>(lines.size()) * lh + padY * 2;
        if (finalH < box.h && finalH < screenH - 8) {
            finalH = std::min(box.h, finalH + 6);
        }
        if (finalH > screenH - 8) {
            finalH = screenH - 8;
            int maxLines = std::max(1, (finalH - padY * 2) / lh);
            if (static_cast<int>(lines.size()) > maxLines) {
                lines.resize(static_cast<size_t>(maxLines));
            }
        }

        int x = std::max(4, std::min(box.x, screenW - finalW - 4));
        int y = std::max(4, std::min(box.y, screenH - finalH - 4));

        placed.push_back(PlacedBox{x, y, finalW, finalH, std::move(lines)});
    }

    return placed;
}

static void drawBoxesOnCanvas(Canvas &canvas, const TranslationResult &result) {
    auto placed = layoutInPlaceBoxes(result, canvas.width(), canvas.height(), canvas);
    const int lh = std::max(12, canvas.lineHeight());
    for (const auto &pb : placed) {
        canvas.fillRect(pb.x, pb.y, pb.w, pb.h, kCardBg);
        canvas.strokeRect(pb.x, pb.y, pb.w, pb.h, kCardBorder);
        int ty = pb.y + 3;
        for (const auto &ln : pb.lines) {
            if (ty + lh > pb.y + pb.h + 2) break;
            canvas.drawText(pb.x + 5, ty, ln, kTextMain);
            ty += lh;
        }
    }
}

static void drawReaderPanel(
    Canvas &canvas,
    const std::string &headerTitle,
    const std::string &metaRight,
    const std::string &bodyText,
    Rgb bodyColor,
    OverlayState &state,
    const std::string &footerHint) {
    const int W = canvas.width();
    const int H = canvas.height();
    const int lh = std::max(12, canvas.lineHeight());
    const int headerH = 22;
    const int footerH = 20;

    canvas.fillRect(0, 0, W, H, kBgDark);
    canvas.fillRect(0, 0, W, headerH, kHeaderBg);
    canvas.drawText(8, 4, headerTitle, kAccent);
    if (!metaRight.empty()) {
        int mw = static_cast<int>(canvas.measureText(metaRight));
        canvas.drawText(std::max(8, W - mw - 8), 4, metaRight, kTextMuted);
    }

    const int bodyTop = headerH + 6;
    const int bodyBottom = H - footerH - 4;
    const int bodyAvailH = std::max(lh, bodyBottom - bodyTop);
    const int visibleLines = std::max(1, bodyAvailH / lh);

    auto lines = wrapTextLines(
        bodyText,
        static_cast<float>(W - 18),
        [&](const std::string &s) { return canvas.measureText(s); });

    state.maxScrollLine = std::max(0, static_cast<int>(lines.size()) - visibleLines);
    state.scrollLine = std::max(0, std::min(state.scrollLine, state.maxScrollLine));

    int ty = bodyTop;
    for (int i = state.scrollLine; i < static_cast<int>(lines.size()) && (i - state.scrollLine) < visibleLines; i++) {
        canvas.drawText(9, ty, lines[static_cast<size_t>(i)], bodyColor);
        ty += lh;
    }

    // Simple scrollbar indicator when text exceeds one screen
    if (state.maxScrollLine > 0) {
        int trackH = bodyAvailH;
        int thumbH = std::max(14, (trackH * visibleLines) / static_cast<int>(lines.size()));
        int thumbY = bodyTop + ((trackH - thumbH) * state.scrollLine) / state.maxScrollLine;
        canvas.fillRect(W - 5, bodyTop, 3, trackH, Rgb(36, 44, 58));
        canvas.fillRect(W - 5, thumbY, 3, thumbH, kAccent);
    }

    canvas.fillRect(0, H - footerH, W, footerH, kHeaderBg);
    canvas.drawText(8, H - footerH + 3, footerHint, kTextMuted);
}

void renderOverlayTop(
    Canvas &top,
    const TranslationResult &result,
    OverlayState &state,
    bool capturedWasTop) {
    if (state.peekOriginal) {
        // Leave original untouched screenshot visible with a minimal corner badge
        top.fillRect(top.width() - 106, 4, 102, 18, kBgDark);
        top.strokeRect(top.width() - 106, 4, 102, 18, kAccent);
        top.drawText(top.width() - 100, 6, "Original [X]", kAccent);
        return;
    }

    if (!result.ok) {
        if (state.layout == OverlayLayout::FullReader) {
            drawReaderPanel(top, "Translation Error", "", result.error, kErr, state,
                            "[B] Resume game   [Y] View   [R] Retry");
        }
        return;
    }

    if (result.empty) {
        top.fillRect(60, 96, 280, 44, kCardBg);
        top.strokeRect(60, 96, 280, 44, kWarn);
        top.drawText(76, 110, "No Japanese text detected on screen.", kWarn);
        return;
    }

    if (state.layout == OverlayLayout::InPlace) {
        if (capturedWasTop && !result.boxes.empty()) {
            drawBoxesOnCanvas(top, result);
        } else if (!result.summary.empty()) {
            // Draw sleek subtitle strip at bottom of top screen
            auto lines = wrapTextLines(
                result.summary,
                static_cast<float>(top.width() - 24),
                [&](const std::string &s) { return top.measureText(s); });
            int show = std::min(4, static_cast<int>(lines.size()));
            int lh = std::max(12, top.lineHeight());
            int boxH = show * lh + 10;
            int y = top.height() - boxH - 6;
            top.fillRect(6, y, top.width() - 12, boxH, kCardBg);
            top.strokeRect(6, y, top.width() - 12, boxH, kCardBorder);
            for (int i = 0; i < show; i++) {
                top.drawText(12, y + 5 + i * lh, lines[static_cast<size_t>(i)], kTextMain);
            }
        }
    } else if (state.layout == OverlayLayout::FullReader) {
        char meta[64];
        std::snprintf(meta, sizeof(meta), "%s %dms%s",
                      result.provider.empty() ? "AI" : result.provider.c_str(),
                      result.latencyMs,
                      result.cached ? " (cache)" : "");
        drawReaderPanel(
            top,
            "3DS Instant Translate (" + state.targetScreenName + ")",
            meta,
            result.summary,
            kTextMain,
            state,
            "[Up/Down] Scroll  [Y] Layout  [X] Original  [B] Resume");
    }
    // In SubtitleCard mode, top screen stays completely unobstructed over the captured frame!
}

void renderOverlayBottom(
    Canvas &bottom,
    const TranslationResult &result,
    OverlayState &state,
    bool capturedWasBottom) {
    if (state.peekOriginal) {
        bottom.fillRect(bottom.width() - 106, 4, 102, 18, kBgDark);
        bottom.strokeRect(bottom.width() - 106, 4, 102, 18, kAccent);
        bottom.drawText(bottom.width() - 100, 6, "Original [X]", kAccent);
        return;
    }

    if (state.layout == OverlayLayout::InPlace && capturedWasBottom && result.ok && !result.empty && !result.boxes.empty()) {
        drawBoxesOnCanvas(bottom, result);
        bottom.fillRect(0, bottom.height() - 18, bottom.width(), 18, kHeaderBg);
        bottom.drawText(6, bottom.height() - 16, "[B] Resume [Y] Layout [X] Orig [R] Retry", kTextMuted);
        return;
    }

    char meta[64];
    if (result.ok) {
        std::snprintf(meta, sizeof(meta), "%s | %dms%s",
                      layoutLabel(state.layout).c_str(),
                      result.latencyMs,
                      result.cached ? " *" : "");
    } else {
        std::snprintf(meta, sizeof(meta), "Error");
    }

    std::string body = !result.ok
                           ? result.error
                           : (result.empty ? "No Japanese text was detected.\nPress [L]/[R] to translate the other screen or [B] to resume."
                                           : result.summary);
    Rgb color = !result.ok ? kErr : (result.empty ? kWarn : kTextMain);

    drawReaderPanel(
        bottom,
        "English Translation",
        meta,
        body,
        color,
        state,
        "[B] Resume  [Y] Layout  [X] Orig  [R] Retry");
}

void renderBusyCard(
    Canvas &bottom,
    const std::string &title,
    const std::string &subtitle,
    const std::string &hint) {
    const int x = 14;
    const int y = 74;
    const int w = bottom.width() - 28;
    const int h = 88;
    bottom.fillRect(x, y, w, h, kCardBg);
    bottom.strokeRect(x, y, w, h, kCardBorder);
    bottom.fillRect(x + 1, y + 1, w - 2, 22, kHeaderBg);
    bottom.drawText(x + 10, y + 4, title, kAccent);
    bottom.drawText(x + 10, y + 32, subtitle, kTextMain);
    bottom.drawText(x + 10, y + 60, hint, kTextMuted);
}

}  // namespace tr
