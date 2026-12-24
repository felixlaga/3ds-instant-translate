#include "text_wrap.hpp"

#include <cstdint>

namespace tr {

namespace {
size_t utf8CharLen(unsigned char lead) {
    if ((lead & 0x80) == 0) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

void pushBrokenWord(
    const std::string &word,
    float maxPixelWidth,
    const std::function<float(const std::string &)> &measureWidth,
    std::vector<std::string> &lines) {
    std::string cur;
    size_t i = 0;
    while (i < word.size()) {
        size_t len = utf8CharLen(static_cast<unsigned char>(word[i]));
        if (i + len > word.size()) len = word.size() - i;
        std::string next = cur + word.substr(i, len);
        if (!cur.empty() && measureWidth(next) > maxPixelWidth) {
            lines.push_back(cur);
            cur = word.substr(i, len);
        } else {
            cur = next;
        }
        i += len;
    }
    if (!cur.empty()) lines.push_back(cur);
}
}  // namespace

std::vector<std::string> wrapTextLines(
    const std::string &text,
    float maxPixelWidth,
    const std::function<float(const std::string &)> &measureWidth) {
    std::vector<std::string> lines;
    if (text.empty()) return lines;
    if (maxPixelWidth <= 8.0f) maxPixelWidth = 8.0f;

    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string para = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!para.empty() && para.back() == '\r') para.pop_back();

        if (para.empty()) {
            if (nl != std::string::npos) lines.push_back("");
        } else {
            std::string current;
            size_t i = 0;
            while (i < para.size()) {
                while (i < para.size() && para[i] == ' ') i++;
                if (i >= para.size()) break;
                size_t end = i;
                while (end < para.size() && para[end] != ' ') end++;
                std::string word = para.substr(i, end - i);
                i = end;

                std::string candidate = current.empty() ? word : (current + " " + word);
                if (measureWidth(candidate) <= maxPixelWidth) {
                    current = candidate;
                } else {
                    if (!current.empty()) {
                        lines.push_back(current);
                        current.clear();
                    }
                    if (measureWidth(word) <= maxPixelWidth) {
                        current = word;
                    } else {
                        pushBrokenWord(word, maxPixelWidth, measureWidth, lines);
                    }
                }
            }
            if (!current.empty()) lines.push_back(current);
        }

        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    return lines;
}

}  // namespace tr
