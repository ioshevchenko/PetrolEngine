#include "Utf8.h"
#include <algorithm>
#include <cctype>

namespace core {
    size_t Utf8::len(const std::string_view text) {
        size_t n = 0;
        for (const unsigned char c : text) if ((c & 0xC0) != 0x80) ++n;
        return n;
    }

    std::string Utf8::toLower(const std::string_view text) {
        std::string r(text);
        for (auto& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return r;
    }

    std::string Utf8::toUpper(const std::string_view text) {
        std::string r(text);
        for (auto& c : r) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return r;
    }

    std::string Utf8::sub(const std::string_view text, int i, int j) {
        const int len = static_cast<int>(text.size());
        if (i < 0) i = std::max(0, len + i + 1);
        else if (i == 0) i = 1;
        if (j < 0) j = len + j + 1;
        if (j > len) j = len;
        if (i > j) return "";
        return std::string(text.substr(i - 1, j - i + 1));
    }

    std::vector<int> Utf8::byte(const std::string_view text, const size_t start, size_t end) {
        std::vector<int> result;
        if (text.empty()) return result;

        const size_t len = text.size();
        size_t i = 0;
        size_t charIndex = 1;

        if (end == 0) end = static_cast<size_t>(-1);

        while (i < len) {
            const unsigned char c = text[i];
            int code = 0;
            size_t charLen = 0;

            if (c <= 0x7F) {
                code = c;
                charLen = 1;
            } else if ((c & 0xE0) == 0xC0) {
                if (i + 1 >= len) break;
                code = (c & 0x1F) << 6 | text[i+1] & 0x3F;
                charLen = 2;
            } else if ((c & 0xF0) == 0xE0) {
                if (i + 2 >= len) break;
                code = (c & 0x0F) << 12 | (text[i+1] & 0x3F) << 6 | text[i+2] & 0x3F;
                charLen = 3;
            } else if ((c & 0xF8) == 0xF0) {
                if (i + 3 >= len) break;
                code = (c & 0x07) << 18 | (text[i+1] & 0x3F) << 12 | (text[i+2] & 0x3F) << 6 | text[i+3] & 0x3F;
                charLen = 4;
            } else {
                charLen = 1;
            }

            if (charIndex >= start && charIndex <= end) {
                result.push_back(code);
            }

            i += charLen;
            charIndex++;
            if (charIndex > end) break;
        }

        return result;
    }

    std::vector<std::string> Utf8::characters(std::string_view text) {
        std::vector<std::string> result;
        size_t i = 0;
        const size_t len = text.size();
        while (i < len) {
            unsigned char c = static_cast<unsigned char>(text[i]);
            size_t charLen = 0;
            if (c < 0x80) {
                charLen = 1;
            } else if ((c & 0xE0) == 0xC0) {
                charLen = 2;
            } else if ((c & 0xF0) == 0xE0) {
                charLen = 3;
            } else if ((c & 0xF8) == 0xF0) {
                charLen = 4;
            } else {
                // невалидный UTF-8, пропускаем один байт
                charLen = 1;
            }
            // проверяем, что не выходим за границы строки
            if (i + charLen > len) charLen = len - i;
            result.push_back(std::string(text.substr(i, charLen)));
            i += charLen;
        }
        return result;
    }
}
