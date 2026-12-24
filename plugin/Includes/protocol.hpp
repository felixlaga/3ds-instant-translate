#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace tr {

struct TranslatedBox {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    std::string text;
};

struct TranslationResult {
    bool ok = false;
    bool empty = false;
    bool cached = false;
    int latencyMs = 0;
    std::string provider;
    std::string error;
    std::vector<TranslatedBox> boxes;
    std::string summary;
};

// Parse compact 3DST1 wire format returned by our cloud relay (or Gemini Direct prompt).
TranslationResult parse3DST1(const std::string &payload, int screenW, int screenH);

// Build JSON request body for Google Gemini Direct Vision API (no relay server needed).
std::string buildGeminiDirectRequest(
    const uint8_t *jpegData,
    size_t jpegLen,
    int screenW,
    int screenH,
    const std::string &targetLang,
    const std::string &titleId);

// Parse Google Gemini generateContent JSON response into TranslationResult.
TranslationResult parseGeminiDirectResponse(const std::string &jsonBody, int screenW, int screenH);

// Normalize common Japanese/typographic punctuation into crisp ASCII for 3DS fonts.
std::string normalizeFor3DSFont(const std::string &input);

}  // namespace tr
