#pragma once

#include <cstdint>
#include <string>

namespace tr {

// Bit masks match CTRPluginFramework::Key and libctru HID KEY_* exactly.
namespace keys {
constexpr uint32_t A         = 1u << 0;
constexpr uint32_t B         = 1u << 1;
constexpr uint32_t Select    = 1u << 2;
constexpr uint32_t Start     = 1u << 3;
constexpr uint32_t DPadRight = 1u << 4;
constexpr uint32_t DPadLeft  = 1u << 5;
constexpr uint32_t DPadUp    = 1u << 6;
constexpr uint32_t DPadDown  = 1u << 7;
constexpr uint32_t R         = 1u << 8;
constexpr uint32_t L         = 1u << 9;
constexpr uint32_t X         = 1u << 10;
constexpr uint32_t Y         = 1u << 11;
constexpr uint32_t ZL        = 1u << 14;  // New 3DS only
constexpr uint32_t ZR        = 1u << 15;  // New 3DS only

// Default combos work on BOTH Old 3DS XL and New 3DS XL (no ZL/ZR required).
constexpr uint32_t DefaultTop    = L | R | Y;
constexpr uint32_t DefaultBottom = L | R | X;
constexpr uint32_t DefaultBoth   = L | R | A;
constexpr uint32_t DefaultMenu   = L | R | Start;
}  // namespace keys

std::string formatHotkey(uint32_t mask);
uint32_t parseHotkey(const std::string &text, uint32_t fallback);

// True if every key in `combo` is currently held AND at least one key in `combo` was newly pressed.
bool comboTriggered(uint32_t combo, uint32_t held, uint32_t pressed);

}  // namespace tr
