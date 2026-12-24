#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace tr {

namespace {
std::string trim(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) a++;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
    return s.substr(a, b - a);
}

std::string lower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
}  // namespace

Config parseConfig(const std::string &text) {
    Config cfg;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? text.size() : nl + 1;

        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') continue;

        size_t eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        std::string key = lower(trim(trimmed.substr(0, eq)));
        std::string val = trim(trimmed.substr(eq + 1));

        if (key == "mode") {
            std::string lv = lower(val);
            if (lv == "gemini" || lv == "gemini_direct" || lv == "direct") {
                cfg.mode = TranslateMode::GeminiDirect;
            } else {
                cfg.mode = TranslateMode::Relay;
            }
        } else if (key == "relay_url") {
            if (!val.empty()) cfg.relayUrl = val;
        } else if (key == "auth_token") {
            cfg.authToken = val;
        } else if (key == "api_key" || key == "gemini_api_key") {
            cfg.apiKey = val;
        } else if (key == "gemini_model") {
            if (!val.empty()) cfg.geminiModel = val;
        } else if (key == "target_lang") {
            if (!val.empty()) cfg.targetLang = val;
        } else if (key == "layout") {
            int n = std::atoi(val.c_str());
            if (n >= 0 && n <= 2) cfg.layout = static_cast<OverlayLayout>(n);
        } else if (key == "hotkey_top") {
            cfg.hotkeyTop = parseHotkey(val, cfg.hotkeyTop);
        } else if (key == "hotkey_bottom") {
            cfg.hotkeyBottom = parseHotkey(val, cfg.hotkeyBottom);
        } else if (key == "hotkey_both") {
            cfg.hotkeyBoth = parseHotkey(val, cfg.hotkeyBoth);
        } else if (key == "hotkey_menu") {
            cfg.hotkeyMenu = parseHotkey(val, cfg.hotkeyMenu);
        } else if (key == "auto_translate") {
            std::string lv = lower(val);
            cfg.autoTranslate = (lv == "1" || lv == "true" || lv == "on" || lv == "yes");
        } else if (key == "auto_interval_ms") {
            int ms = std::atoi(val.c_str());
            cfg.autoIntervalMs = static_cast<uint32_t>(std::max(1000, std::min(15000, ms)));
        } else if (key == "jpeg_quality") {
            int q = std::atoi(val.c_str());
            cfg.jpegQuality = std::max(40, std::min(95, q));
        } else if (key == "tls_insecure") {
            std::string lv = lower(val);
            cfg.tlsInsecure = (lv == "1" || lv == "true" || lv == "yes");
        } else if (key == "timeout_ms") {
            int ms = std::atoi(val.c_str());
            cfg.timeoutMs = static_cast<uint32_t>(std::max(3000, std::min(60000, ms)));
        }
    }
    return cfg;
}

std::string serializeConfig(const Config &cfg) {
    std::string out;
    out += "# 3DS Instant Translate configuration\n";
    out += "# Path on SD card: /3ds/3ds-translate/config.txt\n";
    out += "mode=" + std::string(cfg.mode == TranslateMode::GeminiDirect ? "gemini_direct" : "relay") + "\n";
    out += "relay_url=" + cfg.relayUrl + "\n";
    out += "auth_token=" + cfg.authToken + "\n";
    out += "api_key=" + cfg.apiKey + "\n";
    out += "gemini_model=" + cfg.geminiModel + "\n";
    out += "target_lang=" + cfg.targetLang + "\n";
    out += "layout=" + std::to_string(static_cast<int>(cfg.layout)) + "\n";
    out += "hotkey_top=" + formatHotkey(cfg.hotkeyTop) + "\n";
    out += "hotkey_bottom=" + formatHotkey(cfg.hotkeyBottom) + "\n";
    out += "hotkey_both=" + formatHotkey(cfg.hotkeyBoth) + "\n";
    out += "hotkey_menu=" + formatHotkey(cfg.hotkeyMenu) + "\n";
    out += "auto_translate=" + std::string(cfg.autoTranslate ? "1" : "0") + "\n";
    out += "auto_interval_ms=" + std::to_string(cfg.autoIntervalMs) + "\n";
    out += "jpeg_quality=" + std::to_string(cfg.jpegQuality) + "\n";
    out += "tls_insecure=" + std::string(cfg.tlsInsecure ? "1" : "0") + "\n";
    out += "timeout_ms=" + std::to_string(cfg.timeoutMs) + "\n";
    return out;
}

bool isConfigured(const Config &cfg, std::string &reason) {
    if (cfg.mode == TranslateMode::GeminiDirect) {
        if (cfg.apiKey.empty() || cfg.apiKey.find("YOUR") != std::string::npos) {
            reason = "Set api_key in /3ds/3ds-translate/config.txt\n(or edit it in the Settings menu).";
            return false;
        }
        return true;
    }
    if (cfg.relayUrl.empty() || cfg.relayUrl.find("YOUR-WORKER") != std::string::npos) {
        reason = "Set relay_url in /3ds/3ds-translate/config.txt\n(or switch to Direct Gemini mode in Settings).";
        return false;
    }
    return true;
}

}  // namespace tr
