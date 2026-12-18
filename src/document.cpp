#include "ec/document.h"

#include <algorithm>

#include "ec/utf8.h"
#include "piece_table.h"

namespace ec {

size_t countLineBreaks(std::string_view s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n') ++n;
        else if (s[i] == '\r' && (i + 1 >= s.size() || s[i + 1] != '\n')) ++n;
    }
    return n;
}

static NewlineStyle detectNewline(std::string_view s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n') return NewlineStyle::LF;
        if (s[i] == '\r') return (i + 1 < s.size() && s[i + 1] == '\n') ? NewlineStyle::CRLF : NewlineStyle::CR;
    }
    return NewlineStyle::LF;
}

Document::Document() : Document(std::string()) {}

Document::Document(std::string text) : pt_(std::make_unique<detail::PieceTable>()) { reset(std::move(text)); }

Document::~Document() = default;
Document::Document(Document&&) noexcept = default;
Document& Document::operator=(Document&&) noexcept = default;

void Document::reset(std::string text) {
    newline_ = detectNewline(text);
    original_ = std::make_unique<std::string>(std::move(text));
    if (original_->empty()) pt_->initEmpty();
    else pt_->initFromFile(original_->data(), original_->size());
    lineStarts_ = computeLineStartsSlow();
    pendFrom_ = SIZE_MAX;
    pendDelta_ = 0;
    version_ = 0;
}

size_t Document::length() const { return pt_->length(); }

std::string Document::text() const { return pt_->getRange(0, length()); }

std::string Document::text(size_t offset, size_t count) const {
    if (offset >= length()) return {};
    return pt_->getRange(offset, count);
}

char Document::byteAt(size_t offset) const { return offset < length() ? pt_->charAt(offset) : '\0'; }

uint32_t Document::codePointAt(size_t offset, size_t* len) const {
    std::string s = text(offset, 4);
    size_t l = 1;
    uint32_t cp = utf8::decode(s, 0, l);
    if (len) *len = s.empty() ? 0 : l;
    return cp;
}

size_t Document::prevCodePointStart(size_t offset) const {
    if (offset == 0) return 0;
    size_t from = offset >= 4 ? offset - 4 : 0;
    std::string s = text(from, offset - from);
    return from + utf8::prevStart(s, s.size());
}

size_t Document::clampToCodePoint(size_t offset) const {
    if (offset >= length()) return length();
    if (!utf8::isContinuation((unsigned char)byteAt(offset))) return offset;
    // offset is inside a multibyte sequence only if a preceding lead byte
    // decodes to a scalar that covers it
    size_t lead = offset;
    for (int i = 0; i < 3 && lead > 0; ++i) {
        --lead;
        if (!utf8::isContinuation((unsigned char)byteAt(lead))) {
            size_t len = 0;
            codePointAt(lead, &len);
            return lead + len > offset ? lead : offset;
        }
    }
    return offset;
}

size_t Document::lineEndWithBreak(size_t line) const {
    return line + 1 < lineStarts_.size() ? lineStart(line + 1) : length();
}

size_t Document::lineEnd(size_t line) const {
    size_t s = lineStart(line);
    size_t e = lineEndWithBreak(line);
    if (line + 1 < lineStarts_.size()) {
        if (e > s && byteAt(e - 1) == '\n') --e;
        if (e > s && byteAt(e - 1) == '\r') --e;
    }
    return e;
}

size_t Document::lineOf(size_t offset) const {
    // binary search over the effective (shifted) values: last line start <= offset
    size_t lo = 0, hi = lineStarts_.size();
    while (hi - lo > 1) {
        const size_t mid = (lo + hi) / 2;
        if (lineStart(mid) <= offset) lo = mid;
        else hi = mid;
    }
    return lo;
}

std::string Document::lineText(size_t line) const {
    return text(lineStart(line), lineEnd(line) - lineStart(line));
}

std::string_view Document::newlineString() const {
    switch (newline_) {
        case NewlineStyle::CRLF: return "\r\n";
        case NewlineStyle::CR: return "\r";
        default: return "\n";
    }
}

std::vector<size_t> Document::lineStarts() const {
    std::vector<size_t> v(lineStarts_.size());
    for (size_t i = 0; i < v.size(); ++i) v[i] = lineStart(i);
    return v;
}

std::vector<size_t> Document::computeLineStartsSlow() const {
    std::vector<size_t> starts{0};
    std::string s = text();
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n') starts.push_back(i + 1);
        else if (s[i] == '\r' && (i + 1 >= s.size() || s[i + 1] != '\n')) starts.push_back(i + 1);
    }
    return starts;
}

TextChange Document::replace(size_t offset, size_t removeLength, std::string_view insert, ChangeOrigin origin) {
    const size_t len = length();
    offset = std::min(offset, len);
    removeLength = std::min(removeLength, len - offset);

    TextChange ch;
    ch.offset = offset;
    ch.removedLength = removeLength;
    ch.insertedLength = insert.size();
    ch.origin = origin;

    // --- line index: compute the affected old region before editing ---------
    size_t a = lineOf(offset);
    if (a > 0) --a;  // a CR at the end of the previous line may join an inserted LF
    const size_t b = lineOf(offset + removeLength);
    const size_t n = lineStarts_.size();
    const size_t startScan = lineStart(a);
    const size_t endOld = (b + 2 < n) ? lineStart(b + 2) : len;
    // old starts in (startScan, endOld] (indices [idxFirst, idxLast)) get replaced
    const size_t idxFirst = a + 1;
    const size_t idxLast = (b + 2 < n) ? b + 3 : n;
    const size_t removedLines = idxLast - idxFirst;
    std::vector<size_t> oldStarts(removedLines);   // starts of the old lines a+1 .. a+removedLines
    for (size_t k = 0; k < removedLines; ++k) oldStarts[k] = lineStart(idxFirst + k);

    if (removeLength) pt_->erase(offset, removeLength);
    if (!insert.empty()) pt_->insert(offset, std::string(insert));

    const ptrdiff_t delta = (ptrdiff_t)insert.size() - (ptrdiff_t)removeLength;
    const size_t endNew = (size_t)((ptrdiff_t)endOld + delta);
    const size_t newLen = length();
    std::string seg = text(startScan, std::min(endNew + 1, newLen) - startScan);
    std::vector<size_t> fresh;
    for (size_t p = startScan + 1; p <= endNew; ++p) {
        const char prev = seg[p - 1 - startScan];
        const bool hasCur = p < newLen;
        const char cur = hasCur ? seg[p - startScan] : '\0';
        if (prev == '\n' || (prev == '\r' && (!hasCur || cur != '\n'))) fresh.push_back(p);
    }
    // 1. re-base the pending shift so it starts exactly at idxLast
    if (pendFrom_ > n) pendFrom_ = n;
    if (pendDelta_ != 0) {
        if (pendFrom_ < idxLast)
            for (size_t i = pendFrom_; i < idxLast; ++i) lineStarts_[i] = (size_t)((ptrdiff_t)lineStarts_[i] + pendDelta_);
        else
            for (size_t i = idxLast; i < pendFrom_; ++i) lineStarts_[i] = (size_t)((ptrdiff_t)lineStarts_[i] - pendDelta_);
    }
    pendFrom_ = idxLast;
    // 2. the suffix moves by delta
    pendDelta_ += delta;
    // 3. splice the rescanned starts (absolute values; they lie before pendFrom_)
    const size_t replaced = idxLast - idxFirst;
    if (fresh.size() == replaced) {
        std::copy(fresh.begin(), fresh.end(), lineStarts_.begin() + (ptrdiff_t)idxFirst);
    } else {
        lineStarts_.erase(lineStarts_.begin() + (ptrdiff_t)idxFirst, lineStarts_.begin() + (ptrdiff_t)idxLast);
        lineStarts_.insert(lineStarts_.begin() + (ptrdiff_t)idxFirst, fresh.begin(), fresh.end());
    }
    pendFrom_ = idxFirst + fresh.size();

    // The rescan window is wider than the edit (one line before, one after, for
    // CR/LF joins). Report only lines whose content can have changed: drop
    // leading lines that end at or before the edit point with the same break,
    // and trailing lines that start after the removed range and only moved.
    size_t first = a, rem = removedLines, ins = fresh.size(), k = 0;
    while (rem > 0 && ins > 0 && oldStarts[k] == fresh[k] && fresh[k] <= offset) {
        ++first, ++k, --rem, --ins;
    }
    auto oldStartAt = [&](size_t rel) { return rel == 0 ? startScan : oldStarts[rel - 1]; };   // rel: from line a
    auto newStartAt = [&](size_t rel) { return rel == 0 ? startScan : fresh[rel - 1]; };
    while (rem > 0 && ins > 0) {
        const size_t o = oldStartAt(k + rem), n = newStartAt(k + ins);
        if (o < offset + removeLength || (ptrdiff_t)o + delta != (ptrdiff_t)n) break;
        // the old line ending this window must also end at the same (shifted) place:
        // its end is the old start of the line after it, which is outside the window
        // and shifted by delta, so equal starts are enough
        --rem, --ins;
    }
    ch.firstLine = first;
    ch.removedLines = rem;
    ch.insertedLines = ins;
    ch.version = ++version_;
    return ch;
}

}  // namespace ec
