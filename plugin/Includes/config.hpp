#pragma once

#include <cstdint>
#include <string>

#include "hotkeys.hpp"

namespace tr {

enum class TranslateMode : int {
    Relay = 0,         // Send raw JPEG to your Cloudflare Worker / Docker cloud relay
    GeminiDirect = 1,  // Send JPEG directly from 3DS over HTTPS to Google Gemini API (no server needed)
};

enum class OverlayLayout : int {
    InPlace = 0,       // Draw translation boxes directly over Japanese text + summary below
    SubtitleCard = 1,  // Keep top game clean, show crisp scrollable English card on touchscreen
    FullReader = 2,    // Large scrollable English reader on top screen
};

struct Config {
    TranslateMode mode = TranslateMode::Relay;
    std::string relayUrl = "https://YOUR-WORKER.workers.dev/translate";
    std::string authToken;
    std::string apiKey;
    std::string geminiModel = "gemini-2.5-flash";
    std::string targetLang = "en";

    OverlayLayout layout = OverlayLayout::InPlace;
    uint32_t hotkeyTop = keys::DefaultTop;
    uint32_t hotkeyBottom = keys::DefaultBottom;
    uint32_t hotkeyBoth = keys::DefaultBoth;
    uint32_t hotkeyMenu = keys::DefaultMenu;

    bool autoTranslate = false;
    uint32_t autoIntervalMs = 2500;
    int jpegQuality = 78;
    bool tlsInsecure = false;
    uint32_t timeoutMs = 15000;
};

Config parseConfig(const std::string &text);
std::string serializeConfig(const Config &cfg);

bool isConfigured(const Config &cfg, std::string &reason);

}  // namespace tr
