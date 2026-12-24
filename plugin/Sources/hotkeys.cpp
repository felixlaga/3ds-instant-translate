#include "hotkeys.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace tr {

namespace {
struct KeyEntry {
    const char *name;
    uint32_t bit;
};

static const KeyEntry kKeyTable[] = {
    {"L", keys::L},
    {"R", keys::R},
    {"ZL", keys::ZL},
    {"ZR", keys::ZR},
    {"Select", keys::Select},
    {"Start", keys::Start},
    {"Up", keys::DPadUp},
    {"Down", keys::DPadDown},
    {"Left", keys::DPadLeft},
    {"Right", keys::DPadRight},
    {"A", keys::A},
    {"B", keys::B},
    {"X", keys::X},
    {"Y", keys::Y},
};

static std::string toUpperTrim(const std::string &s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) start++;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) end--;
    std::string out;
    out.reserve(end - start);
    for (size_t i = start; i < end; i++) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(s[i]))));
    }
    return out;
}
}  // namespace

std::string formatHotkey(uint32_t mask) {
    if (mask == 0) return "Off";
    std::string out;
    for (const auto &entry : kKeyTable) {
        if (mask & entry.bit) {
            if (!out.empty()) out += "+";
            out += entry.name;
        }
    }
    return out.empty() ? "Off" : out;
}

uint32_t parseHotkey(const std::string &text, uint32_t fallback) {
    std::string upper = toUpperTrim(text);
    if (upper.empty()) return fallback;
    if (upper == "OFF" || upper == "NONE" || upper == "0") return 0;

    uint32_t mask = 0;
    size_t pos = 0;
    while (pos < upper.size()) {
        size_t plus = upper.find('+', pos);
        std::string tok = toUpperTrim(
            plus == std::string::npos ? upper.substr(pos) : upper.substr(pos, plus - pos));
        pos = (plus == std::string::npos) ? upper.size() : plus + 1;

        if (tok == "DPADUP") tok = "UP";
        else if (tok == "DPADDOWN") tok = "DOWN";
        else if (tok == "DPADLEFT") tok = "LEFT";
        else if (tok == "DPADRIGHT") tok = "RIGHT";

        for (const auto &entry : kKeyTable) {
            std::string entryUpper = toUpperTrim(entry.name);
            if (tok == entryUpper) {
                mask |= entry.bit;
                break;
            }
        }
    }
    return mask != 0 ? mask : fallback;
}

bool comboTriggered(uint32_t combo, uint32_t held, uint32_t pressed) {
    if (combo == 0) return false;
    return ((held & combo) == combo) && ((pressed & combo) != 0);
}

}  // namespace tr
