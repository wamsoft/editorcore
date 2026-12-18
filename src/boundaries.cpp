#include "ec/boundaries.h"

#include <algorithm>
#include <string>

#include "ec/document.h"
#include "ec/utf8.h"

namespace ec {
namespace unicode {

namespace {
struct Row {
    uint32_t lo, hi;
    uint8_t gbp, flags;
};
const Row kTable[] = {
#include "grapheme_data.inc"
};
}  // namespace

GraphemeProps graphemeProps(uint32_t cp) {
    const Row* b = std::begin(kTable);
    const Row* e = std::end(kTable);
    const Row* it = std::upper_bound(b, e, cp, [](uint32_t v, const Row& r) { return v < r.lo; });
    if (it == b) return {};
    --it;
    if (cp > it->hi) return {};
    return {(GraphemeBreak)it->gbp, it->flags};
}

bool GraphemeBreaker::feed(uint32_t cp) {
    const GraphemeProps p = graphemeProps(cp);
    bool brk;
    if (!started_) {
        started_ = true;
        brk = true;  // GB1
    } else {
        const GraphemeBreak a = prev_.gbp, c = p.gbp;
        if (a == GB_CR && c == GB_LF) brk = false;                                        // GB3
        else if (a == GB_Control || a == GB_CR || a == GB_LF) brk = true;                 // GB4
        else if (c == GB_Control || c == GB_CR || c == GB_LF) brk = true;                 // GB5
        else if (a == GB_L && (c == GB_L || c == GB_V || c == GB_LV || c == GB_LVT)) brk = false;  // GB6
        else if ((a == GB_LV || a == GB_V) && (c == GB_V || c == GB_T)) brk = false;      // GB7
        else if ((a == GB_LVT || a == GB_T) && c == GB_T) brk = false;                    // GB8
        else if (c == GB_Extend || c == GB_ZWJ) brk = false;                              // GB9
        else if (c == GB_SpacingMark) brk = false;                                        // GB9a
        else if (a == GB_Prepend) brk = false;                                            // GB9b
        else if ((p.flags & F_InCBConsonant) && incb_ == 2) brk = false;                  // GB9c
        else if (a == GB_ZWJ && (p.flags & F_ExtPict) && emojiZwj_) brk = false;          // GB11
        else if (a == GB_RI && c == GB_RI && (riCount_ % 2) == 1) brk = false;            // GB12/13
        else brk = true;                                                                  // GB999
    }
    // --- state update ---
    riCount_ = (p.gbp == GB_RI) ? riCount_ + 1 : 0;
    if (p.flags & F_ExtPict) {
        emojiSeq_ = true;
        emojiZwj_ = false;
    } else if (p.gbp == GB_Extend && emojiSeq_) {
        // stays in ExtPict Extend*
    } else if (p.gbp == GB_ZWJ && emojiSeq_) {
        emojiSeq_ = false;
        emojiZwj_ = true;
    } else {
        emojiSeq_ = false;
        emojiZwj_ = false;
    }
    if (p.flags & F_InCBConsonant) incb_ = 1;
    else if (incb_ > 0 && (p.flags & F_InCBLinker)) incb_ = 2;
    else if (incb_ > 0 && (p.flags & F_InCBExtend)) { /* keep */ }
    else incb_ = 0;
    prev_ = p;
    return brk;
}

WordClass wordClass(uint32_t cp) {
    if (cp == '\n' || cp == '\r') return WordClass::Newline;
    if (cp == ' ' || cp == '\t' || cp == 0x3000 || cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x0B ||
        cp == 0x0C)
        return WordClass::Space;
    if (cp < 0x80) {
        if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || cp == '_')
            return WordClass::Alnum;
        return WordClass::Punct;
    }
    if (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7) return WordClass::Alnum;
    if (cp == 0x30FC || (cp >= 0x30A0 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF) ||
        (cp >= 0xFF66 && cp <= 0xFF9F))
        return WordClass::Katakana;
    if (cp >= 0x3040 && cp <= 0x309F) return WordClass::Hiragana;
    if (cp == 0x3005 || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x20000 && cp <= 0x3FFFF))
        return WordClass::Han;
    if ((cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x3130 && cp <= 0x318F))
        return WordClass::Hangul;
    if ((cp >= 0xFF10 && cp <= 0xFF19) || (cp >= 0xFF21 && cp <= 0xFF3A) || (cp >= 0xFF41 && cp <= 0xFF5A))
        return WordClass::Alnum;
    if ((cp >= 0x2010 && cp <= 0x2BFF) || (cp >= 0x3000 && cp <= 0x303F) || (cp >= 0xFF01 && cp <= 0xFF65) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0x1F000 && cp <= 0x1FAFF) || cp == 0xA1 || cp == 0xBF ||
        (cp >= 0xA2 && cp <= 0xBF))
        return WordClass::Punct;
    return WordClass::OtherLetter;
}

}  // namespace unicode

// ---------------------------------------------------------------------------

namespace {

constexpr size_t kBackWindow = 1024;  // bytes scanned back on the same line to find a safe start
constexpr size_t kSafeSearch = 64 * 1024;  // further bytes searched back for a pair of ASCII characters

/// Scan graphemes forward from a known boundary `start` up to `limit`.
/// Calls onBoundary(pos) for every boundary in (start, limit].
template <class F>
void scanForward(const Document& doc, size_t start, size_t limit, F&& onBoundary) {
    unicode::GraphemeBreaker br;
    const size_t len = doc.length();
    size_t pos = start;
    std::string chunk;
    size_t chunkStart = start;
    while (pos < len) {
        if (pos >= chunkStart + chunk.size() || pos + 4 > chunkStart + chunk.size()) {
            chunkStart = pos;
            chunk = doc.text(pos, 256);
        }
        size_t l;
        uint32_t cp = utf8::decode(chunk, pos - chunkStart, l);
        bool brk = br.feed(cp);
        if (brk && pos > start) {
            if (!onBoundary(pos)) return;
        }
        if (pos > limit) return;
        pos += l;
    }
    if (pos >= len) onBoundary(len);
}

size_t safeStartBefore(const Document& doc, size_t offset) {
    size_t line = doc.lineOf(offset);
    size_t ls = doc.lineStart(line);
    if (offset - ls <= kBackWindow) return ls;
    // Rules such as regional-indicator pairs (GB12/13) and emoji ZWJ sequences (GB11) depend on what
    // came before, so the scan must start on a real boundary. Between two ASCII characters there always
    // is one (no ASCII character extends a cluster, and a line holds no CR LF), so look back for such a
    // pair; failing that within kSafeSearch bytes, take the line start if it is near, else a code point.
    const size_t from = offset - kBackWindow;
    const size_t stop = from - ls > kSafeSearch ? from - kSafeSearch : ls;
    for (size_t p = from; p > stop; --p) {
        if ((unsigned char)doc.byteAt(p - 1) < 0x80 && (unsigned char)doc.byteAt(p) < 0x80) return p;
    }
    if (stop == ls) return ls;
    return doc.clampToCodePoint(from);
}

// Returns {last boundary < offset, whether offset itself is a boundary}.
std::pair<size_t, bool> boundaryInfo(const Document& doc, size_t offset) {
    size_t start = safeStartBefore(doc, offset);
    if (start == offset) {
        // offset is a line start: always a boundary (GB4/GB5 around line breaks)
        if (offset == 0) return {0, true};
        size_t s = safeStartBefore(doc, doc.prevCodePointStart(offset));
        size_t last = s;
        scanForward(doc, s, offset, [&](size_t b) {
            if (b < offset) { last = b; return true; }
            return false;
        });
        return {last, true};
    }
    size_t last = start;
    bool atOffset = false;
    scanForward(doc, start, offset, [&](size_t b) {
        if (b < offset) { last = b; return true; }
        atOffset = (b == offset);
        return false;
    });
    return {last, atOffset};
}

bool isWordish(unicode::WordClass c) {
    using unicode::WordClass;
    return c != WordClass::Space && c != WordClass::Newline && c != WordClass::Punct;
}

unicode::WordClass classAt(const Document& doc, size_t offset) { return unicode::wordClass(doc.codePointAt(offset)); }

}  // namespace

size_t UnicodeBoundaries::nextGrapheme(const Document& doc, size_t offset) const {
    const size_t len = doc.length();
    if (offset >= len) return len;
    size_t result = len;
    scanForward(doc, offset, len, [&](size_t b) {
        result = b;
        return false;
    });
    return result;
}

size_t UnicodeBoundaries::prevGrapheme(const Document& doc, size_t offset) const {
    if (offset == 0) return 0;
    offset = std::min(offset, doc.length());
    return boundaryInfo(doc, offset).first;
}

bool UnicodeBoundaries::isGraphemeBoundary(const Document& doc, size_t offset) const {
    if (offset == 0 || offset >= doc.length()) return true;
    return boundaryInfo(doc, offset).second;
}

size_t UnicodeBoundaries::nextWord(const Document& doc, size_t offset) const {
    using unicode::WordClass;
    const size_t len = doc.length();
    size_t pos = offset;
    if (pos >= len) return len;
    WordClass c = classAt(doc, pos);
    if (c == WordClass::Newline) return nextGrapheme(doc, pos);
    while (pos < len && c == WordClass::Space) {
        pos = nextGrapheme(doc, pos);
        if (pos < len) c = classAt(doc, pos);
    }
    if (pos >= len || c == WordClass::Newline) return pos;
    const WordClass run = c;
    while (pos < len && classAt(doc, pos) == run) pos = nextGrapheme(doc, pos);
    return pos;
}

size_t UnicodeBoundaries::prevWord(const Document& doc, size_t offset) const {
    using unicode::WordClass;
    size_t pos = std::min(offset, doc.length());
    if (pos == 0) return 0;
    size_t p = prevGrapheme(doc, pos);
    WordClass c = classAt(doc, p);
    if (c == WordClass::Newline) return p;
    while (c == WordClass::Space) {
        pos = p;
        if (pos == 0) return 0;
        p = prevGrapheme(doc, pos);
        c = classAt(doc, p);
    }
    if (c == WordClass::Newline) return pos;
    const WordClass run = c;
    while (pos > 0) {
        p = prevGrapheme(doc, pos);
        if (classAt(doc, p) != run) break;
        pos = p;
    }
    return pos;
}

namespace unicode {
bool isWordishClass(WordClass c) { return isWordish(c); }
}  // namespace unicode

}  // namespace ec
