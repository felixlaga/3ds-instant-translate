#include "protocol.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "base64.hpp"

namespace tr {

namespace {

std::string trimLine(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

void replaceAll(std::string &s, const char *from, const char *to) {
    size_t flen = std::strlen(from);
    size_t tlen = std::strlen(to);
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, flen, to, tlen);
        pos += tlen;
    }
}

void clampBoxToScreen(TranslatedBox &box, int screenW, int screenH) {
    if (screenW <= 0) screenW = 400;
    if (screenH <= 0) screenH = 240;
    box.x = std::max(0, std::min(screenW - 1, box.x));
    box.y = std::max(0, std::min(screenH - 1, box.y));
    if (box.w <= 0) box.w = std::max(40, screenW - box.x);
    if (box.h <= 0) box.h = std::max(20, std::min(80, screenH - box.y));
    if (box.x + box.w > screenW) box.w = screenW - box.x;
    if (box.y + box.h > screenH) box.h = screenH - box.y;
}

// Append a Unicode codepoint as UTF-8.
void appendUtf8(std::string &out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Extract a JSON string literal starting right after the opening '"'.
bool readJsonString(const std::string &json, size_t startAfterQuote, std::string &out, size_t &endPos) {
    out.clear();
    size_t i = startAfterQuote;
    while (i < json.size()) {
        char c = json[i++];
        if (c == '"') {
            endPos = i;
            return true;
        }
        if (c == '\\' && i < json.size()) {
            char esc = json[i++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u':
                    if (i + 4 <= json.size()) {
                        int h0 = hexVal(json[i]), h1 = hexVal(json[i + 1]);
                        int h2 = hexVal(json[i + 2]), h3 = hexVal(json[i + 3]);
                        if (h0 >= 0 && h1 >= 0 && h2 >= 0 && h3 >= 0) {
                            uint32_t cp = static_cast<uint32_t>((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                            appendUtf8(out, cp);
                            i += 4;
                        }
                    }
                    break;
                default:
                    out.push_back(esc);
                    break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

std::string jsonEscape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

}  // namespace

std::string normalizeFor3DSFont(const std::string &input) {
    std::string s = input;
    replaceAll(s, "\r\n", "\n");
    replaceAll(s, "\r", "\n");
    replaceAll(s, "\xE2\x80\x98", "'");   // left single quote
    replaceAll(s, "\xE2\x80\x99", "'");   // right single quote
    replaceAll(s, "\xE2\x80\x9C", "\"");  // left double quote
    replaceAll(s, "\xE2\x80\x9D", "\"");  // right double quote
    replaceAll(s, "\xE2\x80\x93", "-");   // en dash
    replaceAll(s, "\xE2\x80\x94", "-");   // em dash
    replaceAll(s, "\xE2\x80\xA6", "..."); // ellipsis
    replaceAll(s, "\xE3\x80\x80", " ");   // fullwidth space
    replaceAll(s, "\xE3\x80\x8C", "\"");  // Japanese open quote
    replaceAll(s, "\xE3\x80\x8D", "\"");  // Japanese close quote
    replaceAll(s, "\xEF\xBC\x81", "!");
    replaceAll(s, "\xEF\xBC\x9F", "?");
    replaceAll(s, "\xEF\xBC\x9A", ":");
    return s;
}

TranslationResult parse3DST1(const std::string &payload, int screenW, int screenH) {
    TranslationResult res;
    std::string text = normalizeFor3DSFont(payload);

    // Strip optional markdown code fences if a direct LLM wrapped 3DST1 in ```...```
    size_t hdrPos = text.find("3DST1 ");
    if (hdrPos != std::string::npos) {
        text = text.substr(hdrPos);
    }

    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string ln = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        lines.push_back(trimLine(ln));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    if (lines.empty()) {
        res.error = "Empty response from translation server";
        return res;
    }

    if (lines[0].rfind("3DST1 ERR", 0) == 0) {
        res.ok = false;
        res.error = lines[0].size() > 10 ? lines[0].substr(10) : "Translation failed";
        return res;
    }

    if (lines[0].rfind("3DST1 OK", 0) != 0) {
        // Fallback: if plain translated English was returned directly, display it gracefully.
        std::string plain = trimLine(text);
        if (!plain.empty()) {
            res.ok = true;
            res.summary = plain;
            TranslatedBox b;
            b.x = 8;
            b.y = std::max(8, screenH - 76);
            b.w = std::max(40, screenW - 16);
            b.h = std::min(68, screenH - 16);
            b.text = plain;
            res.boxes.push_back(b);
            return res;
        }
        res.error = "Unexpected response format";
        return res;
    }

    res.ok = true;
    enum State { Top, InBox, InSummary } state = Top;
    TranslatedBox currentBox;

    for (size_t i = 1; i < lines.size(); i++) {
        const std::string &ln = lines[i];
        if (ln.empty() || ln == "```") continue;

        if (state == Top) {
            if (ln == "EMPTY") {
                res.empty = true;
            } else if (ln.rfind("META ", 0) == 0) {
                std::string meta = ln.substr(5);
                size_t mp = 0;
                while (mp < meta.size()) {
                    size_t sp = meta.find(' ', mp);
                    std::string kv = (sp == std::string::npos) ? meta.substr(mp) : meta.substr(mp, sp - mp);
                    size_t eq = kv.find('=');
                    if (eq != std::string::npos) {
                        std::string k = kv.substr(0, eq);
                        std::string v = kv.substr(eq + 1);
                        if (k == "provider") res.provider = v;
                        else if (k == "cached") res.cached = (v == "1" || v == "true");
                        else if (k == "ms") res.latencyMs = std::atoi(v.c_str());
                    }
                    if (sp == std::string::npos) break;
                    mp = sp + 1;
                }
            } else if (ln.rfind("BOX ", 0) == 0) {
                currentBox = TranslatedBox{};
                int x = 0, y = 0, w = 0, h = 0;
                if (std::sscanf(ln.c_str() + 4, "%d %d %d %d", &x, &y, &w, &h) == 4) {
                    currentBox.x = x;
                    currentBox.y = y;
                    currentBox.w = w;
                    currentBox.h = h;
                    clampBoxToScreen(currentBox, screenW, screenH);
                    state = InBox;
                }
            } else if (ln == "SUMMARY") {
                state = InSummary;
            }
        } else if (state == InBox) {
            if (ln == "END") {
                if (!currentBox.text.empty()) res.boxes.push_back(currentBox);
                state = Top;
            } else if (ln.rfind("T ", 0) == 0) {
                if (!currentBox.text.empty()) currentBox.text += "\n";
                currentBox.text += ln.substr(2);
            } else {
                if (!currentBox.text.empty()) currentBox.text += "\n";
                currentBox.text += ln;
            }
        } else if (state == InSummary) {
            if (ln == "END") {
                state = Top;
            } else {
                if (!res.summary.empty()) res.summary += "\n";
                res.summary += ln;
            }
        }
    }

    if (state == InBox && !currentBox.text.empty()) {
        res.boxes.push_back(currentBox);
    }

    if (res.summary.empty() && !res.boxes.empty()) {
        for (size_t i = 0; i < res.boxes.size(); i++) {
            if (i > 0) res.summary += "\n";
            res.summary += res.boxes[i].text;
        }
    }
    if (res.summary.empty() && res.boxes.empty()) {
        res.empty = true;
    }

    return res;
}

std::string buildGeminiDirectRequest(
    const uint8_t *jpegData,
    size_t jpegLen,
    int screenW,
    int screenH,
    const std::string &targetLang,
    const std::string &titleId) {
    char dims[64];
    std::snprintf(dims, sizeof(dims), "%dx%d", screenW, screenH);
    std::string prompt =
        "Translate all visible Japanese text in this Nintendo 3DS screenshot (" + std::string(dims) +
        (titleId.empty() ? "" : ", TitleID " + titleId) +
        ") into natural, concise " + (targetLang == "en" ? "English" : targetLang) +
        ". Reply ONLY in this exact plain-text format (no markdown):\n"
        "3DST1 OK\n"
        "BOX <x> <y> <w> <h>\n"
        "T <translated line>\n"
        "END\n"
        "SUMMARY\n"
        "<full English translation>\n"
        "END\n"
        "Pixel coordinates must be integers within 0.." + std::to_string(screenW) + " and 0.." +
        std::to_string(screenH) + ". Use ASCII punctuation. If no Japanese text is visible, reply:\n"
        "3DST1 OK\nEMPTY";

    std::string b64 = base64Encode(jpegData, jpegLen);
    std::string body;
    body.reserve(b64.size() + prompt.size() + 300);
    body += "{\"contents\":[{\"parts\":[{\"text\":\"";
    body += jsonEscape(prompt);
    body += "\"},{\"inlineData\":{\"mimeType\":\"image/jpeg\",\"data\":\"";
    body += b64;
    body += "\"}}]}],\"generationConfig\":{\"temperature\":0.1,\"maxOutputTokens\":500}}";
    return body;
}

TranslationResult parseGeminiDirectResponse(const std::string &jsonBody, int screenW, int screenH) {
    // Check for Gemini API error message first
    size_t errPos = jsonBody.find("\"error\"");
    if (errPos != std::string::npos && jsonBody.find("\"candidates\"") == std::string::npos) {
        size_t msgKey = jsonBody.find("\"message\"", errPos);
        if (msgKey != std::string::npos) {
            size_t q = jsonBody.find('"', jsonBody.find(':', msgKey) + 1);
            if (q != std::string::npos) {
                std::string errMsg;
                size_t endPos = 0;
                if (readJsonString(jsonBody, q + 1, errMsg, endPos)) {
                    TranslationResult r;
                    r.ok = false;
                    r.error = "Gemini: " + errMsg;
                    return r;
                }
            }
        }
    }

    // Extract first "text": "..." inside "candidates"
    size_t candPos = jsonBody.find("\"candidates\"");
    size_t searchFrom = (candPos == std::string::npos) ? 0 : candPos;
    size_t textKey = jsonBody.find("\"text\"", searchFrom);
    if (textKey == std::string::npos) {
        TranslationResult r;
        r.ok = false;
        r.error = "Gemini returned no text output";
        return r;
    }

    size_t colon = jsonBody.find(':', textKey + 6);
    if (colon == std::string::npos) {
        TranslationResult r;
        r.ok = false;
        r.error = "Malformed Gemini JSON";
        return r;
    }
    size_t q = jsonBody.find('"', colon + 1);
    if (q == std::string::npos) {
        TranslationResult r;
        r.ok = false;
        r.error = "Malformed Gemini text field";
        return r;
    }

    std::string extracted;
    size_t endPos = 0;
    if (!readJsonString(jsonBody, q + 1, extracted, endPos)) {
        TranslationResult r;
        r.ok = false;
        r.error = "Truncated Gemini response";
        return r;
    }

    TranslationResult parsed = parse3DST1(extracted, screenW, screenH);
    if (parsed.provider.empty()) parsed.provider = "gemini-direct";
    return parsed;
}

}  // namespace tr
