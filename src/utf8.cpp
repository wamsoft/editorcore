#include "ec/utf8.h"

namespace ec::utf8 {

uint32_t decode(std::string_view s, size_t pos, size_t& len) {
    len = 1;
    if (pos >= s.size()) return kReplacement;
    const unsigned char c0 = (unsigned char)s[pos];
    if (c0 < 0x80) return c0;
    int need;
    uint32_t cp, min;
    if (c0 >= 0xC2 && c0 <= 0xDF) { need = 1; cp = c0 & 0x1F; min = 0x80; }
    else if (c0 >= 0xE0 && c0 <= 0xEF) { need = 2; cp = c0 & 0x0F; min = 0x800; }
    else if (c0 >= 0xF0 && c0 <= 0xF4) { need = 3; cp = c0 & 0x07; min = 0x10000; }
    else return kReplacement;
    for (int i = 1; i <= need; ++i) {
        if (pos + i >= s.size()) return kReplacement;
        const unsigned char c = (unsigned char)s[pos + i];
        if (!isContinuation(c)) return kReplacement;
        cp = (cp << 6) | (c & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return kReplacement;
    len = (size_t)need + 1;
    return cp;
}

void append(std::string& out, uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = kReplacement;   // not a scalar value
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    } else {
        out += (char)(0xF0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3F));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
    }
}

size_t prevStart(std::string_view s, size_t pos) {
    if (pos == 0) return 0;
    // Walk back over at most 3 continuation bytes, then verify the lead decodes
    // to exactly the span; otherwise the previous byte is a scalar on its own.
    size_t start = pos - 1;
    int steps = 0;
    while (start > 0 && steps < 3 && isContinuation((unsigned char)s[start])) {
        --start;
        ++steps;
    }
    size_t len = 0;
    decode(s, start, len);
    if (start + len == pos) return start;
    return pos - 1;
}

size_t utf16Length(std::string_view s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size();) {
        size_t len;
        uint32_t cp = decode(s, i, len);
        n += cp >= 0x10000 ? 2 : 1;
        i += len;
    }
    return n;
}

std::u16string toUtf16(std::string_view s) {
    std::u16string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        size_t len;
        uint32_t cp = decode(s, i, len);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += (char16_t)(0xD800 + (cp >> 10));
            out += (char16_t)(0xDC00 + (cp & 0x3FF));
        } else {
            out += (char16_t)cp;
        }
        i += len;
    }
    return out;
}

std::string fromUtf16(std::u16string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            ++i;
        } else if (c >= 0xD800 && c <= 0xDFFF) {
            c = kReplacement;
        }
        append(out, c);
    }
    return out;
}

}  // namespace ec::utf8
