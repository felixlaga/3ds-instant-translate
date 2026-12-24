#pragma once

#include <functional>
#include <string>
#include <vector>

namespace tr {

// Wrap UTF-8 text into lines that fit within `maxPixelWidth` using a caller-provided
// pixel-width measurement callback (e.g. CTRPF OSD::GetTextWidth on 3DS).
std::vector<std::string> wrapTextLines(
    const std::string &text,
    float maxPixelWidth,
    const std::function<float(const std::string &)> &measureWidth);

}  // namespace tr
