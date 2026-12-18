#include "ec/editor.h"

#include <algorithm>
#include <cassert>
#include <numeric>
#include <regex>

#include "ec/utf8.h"

namespace ec {

namespace {

bool isSpaceOrTab(char c) { return c == ' ' || c == '\t'; }

std::string normalizeNewlines(std::string_view s, std::string_view nl) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out += nl;
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else if (s[i] == '\n') {
            out += nl;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::vector<std::string> splitLines(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' || s[i] == '\n') {
            out.push_back(cur);
            cur.clear();
            if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else {
            cur += s[i];
        }
    }
    out.push_back(cur);
    return out;
}

bool endsWithBreak(std::string_view s) { return !s.empty() && (s.back() == '\n' || s.back() == '\r'); }

std::string stripTrailingBreak(std::string s) {
    if (!s.empty() && s.back() == '\n') s.pop_back();
    if (!s.empty() && s.back() == '\r') s.pop_back();
    return s;
}

std::string trailingBreak(std::string_view s) {
    if (s.size() >= 2 && s[s.size() - 2] == '\r' && s.back() == '\n') return "\r\n";
    if (endsWithBreak(s)) return std::string(1, s.back());
    return {};
}

char asciiLower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

}  // namespace

Editor::Editor(std::shared_ptr<const ITextBoundaries> boundaries)
    : boundaries_(boundaries ? std::move(boundaries) : std::make_shared<UnicodeBoundaries>()) {}

void Editor::setText(std::string text) {
    doc_.reset(std::move(text));
    sels_ = {Selection{}};
    primary_ = 0;
    comp_ = {};
    undo_.clear();
    redo_.clear();
    savePoint_ = 0;
    current_.reset();
    txDepth_ = 0;
    coalesceOpen_ = false;
    pending_.clear();
    notifySelection();
}

// ---------------------------------------------------------------------------
// selections

void Editor::normalizeSelections() {
    const size_t len = doc_.length();
    if (sels_.empty()) sels_.push_back(Selection{});
    if (primary_ >= sels_.size()) primary_ = sels_.size() - 1;
    for (auto& s : sels_) {
        s.anchor = doc_.clampToCodePoint(std::min(s.anchor, len));
        s.head = doc_.clampToCodePoint(std::min(s.head, len));
    }
    std::vector<size_t> idx(sels_.size());
    std::iota(idx.begin(), idx.end(), 0);
    std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        if (sels_[a].start() != sels_[b].start()) return sels_[a].start() < sels_[b].start();
        return sels_[a].end() < sels_[b].end();
    });
    std::vector<Selection> out;
    size_t newPrimary = 0;
    for (size_t i : idx) {
        const Selection& s = sels_[i];
        if (!out.empty()) {
            Selection& t = out.back();
            const bool touch = s.start() < t.end() || (s.start() == t.end() && (s.empty() || t.empty())) ||
                               (s.start() == t.start());
            if (touch) {
                const size_t st = std::min(t.start(), s.start());
                const size_t en = std::max(t.end(), s.end());
                const bool backward = (i == primary_) ? (s.head < s.anchor) : (t.head < t.anchor);
                const Selection keep = (i == primary_) ? s : t;
                t = keep;
                t.anchor = backward ? en : st;
                t.head = backward ? st : en;
                if (i == primary_) newPrimary = out.size() - 1;
                continue;
            }
        }
        if (i == primary_) newPrimary = out.size();
        out.push_back(s);
    }
    sels_ = std::move(out);
    primary_ = newPrimary;
}

void Editor::notifySelection() {
    for (auto& l : selectionListeners_) l();
}

void Editor::setSelections(std::vector<Selection> sels, size_t primary) {
    endCompositionSilently();
    sels_ = std::move(sels);
    primary_ = primary == SIZE_MAX ? (sels_.empty() ? 0 : sels_.size() - 1) : primary;
    // positions from the host may fall inside a grapheme cluster (e.g. between
    // the two halves of a flag): move them to the cluster start
    const size_t len = doc_.length();
    auto snap = [&](size_t o) {
        o = doc_.clampToCodePoint(std::min(o, len));
        return boundaries_->isGraphemeBoundary(doc_, o) ? o : boundaries_->prevGrapheme(doc_, o);
    };
    for (auto& s : sels_) {
        s.anchor = snap(s.anchor);
        s.head = snap(s.head);
    }
    normalizeSelections();
    coalesceOpen_ = false;
    notifySelection();
}

void Editor::setCursor(size_t offset) { setSelections({Selection(offset)}); }
void Editor::setSelection(size_t anchor, size_t head) { setSelections({Selection(anchor, head)}); }

void Editor::addSelection(Selection s) {
    auto v = sels_;
    v.push_back(s);
    const size_t last = v.size() - 1;   // before the call: argument evaluation order is unspecified
    setSelections(std::move(v), last);
}

void Editor::collapseToPrimary() { setSelections({primary()}); }

void Editor::selectAll() { setSelection(0, doc_.length()); }

void Editor::selectWordAt(size_t offset) {
    using unicode::WordClass;
    const size_t len = doc_.length();
    offset = doc_.clampToCodePoint(std::min(offset, len));
    if (len == 0) return setCursor(0);
    size_t probe = offset;
    if (probe >= len || unicode::wordClass(doc_.codePointAt(probe)) == WordClass::Newline) {
        if (probe == 0) return setCursor(offset);
        probe = boundaries_->prevGrapheme(doc_, probe);
    }
    const WordClass c = unicode::wordClass(doc_.codePointAt(probe));
    if (c == WordClass::Newline) return setCursor(offset);
    size_t s = probe, e = boundaries_->nextGrapheme(doc_, probe);
    while (s > 0) {
        size_t p = boundaries_->prevGrapheme(doc_, s);
        if (unicode::wordClass(doc_.codePointAt(p)) != c) break;
        s = p;
    }
    while (e < len && unicode::wordClass(doc_.codePointAt(e)) == c) e = boundaries_->nextGrapheme(doc_, e);
    setSelection(s, e);
}

void Editor::selectLineAt(size_t offset) {
    const size_t line = doc_.lineOf(std::min(offset, doc_.length()));
    setSelection(doc_.lineStart(line), doc_.lineEndWithBreak(line));
}

bool Editor::selectNextOccurrence() {
    const Selection p = primary();
    if (p.empty()) {
        const auto before = sels_;
        const size_t prim = primary_;
        selectWordAt(p.head);
        if (primary().empty()) return false;
        // keep other carets: replace only the primary
        auto v = before;
        v[prim] = primary();
        setSelections(std::move(v), prim);
        return true;
    }
    SearchQuery q;
    q.pattern = doc_.text(p.range());
    const auto matches = rawFind(q);
    if (matches.empty()) return false;
    auto isSelected = [&](const Range& r) {
        return std::any_of(sels_.begin(), sels_.end(), [&](const Selection& s) { return s.range() == r; });
    };
    auto it = std::find_if(matches.begin(), matches.end(), [&](const Range& r) { return r.start >= p.end() && !isSelected(r); });
    if (it == matches.end())
        it = std::find_if(matches.begin(), matches.end(), [&](const Range& r) { return !isSelected(r); });
    if (it == matches.end()) return false;
    addSelection(Selection(it->start, it->end));
    return true;
}

void Editor::addCursorsOnLines(int delta) {
    const Selection p = primary();
    const size_t line = doc_.lineOf(p.head);
    size_t col = 0;
    for (size_t o = doc_.lineStart(line); o < p.head; o = boundaries_->nextGrapheme(doc_, o)) ++col;
    auto v = sels_;
    // no more lines than the document has (also keeps delta + step from overflowing)
    const long long lines = (long long)doc_.lineCount();
    const long long d = std::clamp<long long>(delta, -lines, lines);
    const long long step = d >= 0 ? 1 : -1;
    for (long long k = step; k != d + step; k += step) {
        const long long target = (long long)line + k;
        if (target < 0 || target >= (long long)doc_.lineCount()) break;
        size_t o = doc_.lineStart((size_t)target);
        const size_t end = doc_.lineEnd((size_t)target);
        for (size_t c = 0; c < col && o < end; ++c) o = std::min(end, boundaries_->nextGrapheme(doc_, o));
        v.push_back(Selection(o));
    }
    // the farthest new caret becomes primary, so repeating the command keeps extending
    // (computed before the call: the order the arguments are evaluated in is unspecified)
    const size_t newPrimary = v.size() > sels_.size() ? v.size() - 1 : primary_;
    setSelections(std::move(v), newPrimary);
}

// ---------------------------------------------------------------------------
// movement

void Editor::moveLogical(MoveUnit unit, Direction dir, bool extend) {
    endCompositionSilently();
    const bool fwd = dir == Direction::Forward;
    for (auto& s : sels_) {
        size_t h = s.head;
        if (!extend && !s.empty() && unit == MoveUnit::Grapheme) {
            h = fwd ? s.end() : s.start();
        } else {
            switch (unit) {
                case MoveUnit::Grapheme:
                    h = fwd ? boundaries_->nextGrapheme(doc_, h) : boundaries_->prevGrapheme(doc_, h);
                    break;
                case MoveUnit::Word:
                    h = fwd ? boundaries_->nextWord(doc_, h) : boundaries_->prevWord(doc_, h);
                    break;
                case MoveUnit::LineEdge: {
                    const size_t line = doc_.lineOf(h);
                    if (fwd) {
                        h = doc_.lineEnd(line);
                    } else {
                        // smart home: first non-blank, then column 0
                        size_t ls = doc_.lineStart(line), le = doc_.lineEnd(line), fnb = ls;
                        while (fnb < le && isSpaceOrTab(doc_.byteAt(fnb))) ++fnb;
                        h = (h == fnb) ? ls : fnb;
                    }
                    break;
                }
                case MoveUnit::Document:
                    h = fwd ? doc_.length() : 0;
                    break;
            }
        }
        s.head = h;
        if (!extend) s.anchor = h;
        s.affinity = Affinity::Downstream;
        s.preferredX = kNoPreferredX;
    }
    normalizeSelections();
    coalesceOpen_ = false;
    notifySelection();
}

void Editor::moveHeads(const std::function<TextPosition(const Selection&)>& f, bool extend, bool keepPreferredX) {
    endCompositionSilently();
    for (auto& s : sels_) {
        const TextPosition p = f(s);
        s.head = p.offset;
        s.affinity = p.affinity;
        if (!extend) s.anchor = p.offset;
        if (!keepPreferredX) s.preferredX = kNoPreferredX;
    }
    normalizeSelections();
    coalesceOpen_ = false;
    notifySelection();
}

void Editor::setPreferredX(size_t index, float x) {
    if (index < sels_.size()) sels_[index].preferredX = x;
}

// ---------------------------------------------------------------------------
// history plumbing

void Editor::openBatch(Kind kind) {
    if (current_) return;  // inside a transaction: everything joins it
    const bool canMerge = opts_.coalesceTyping && coalesceOpen_ && kind != Kind::Other && !undo_.empty() &&
                          undo_.back().kind == kind && undo_.back().after == sels_ && redo_.empty() &&
                          savePoint_ != (long long)undo_.size();
    if (canMerge) {
        current_ = std::move(undo_.back());
        undo_.pop_back();
    } else {
        current_ = Batch{};
        current_->kind = kind;
        current_->before = sels_;
        current_->primaryBefore = primary_;
    }
}

void Editor::closeBatch() {
    if (txDepth_ > 0 || !current_) return;
    Batch b = std::move(*current_);
    current_.reset();
    if (b.ops.empty()) {
        coalesceOpen_ = false;
        notifySelection();
        return;
    }
    b.after = sels_;
    b.primaryAfter = primary_;
    const Kind kind = b.kind;
    if (savePoint_ > (long long)undo_.size()) savePoint_ = -1;
    undo_.push_back(std::move(b));
    redo_.clear();
    coalesceOpen_ = kind != Kind::Other;
    emitChanges();
    notifySelection();
}

void Editor::emitChanges() {
    if (pending_.empty()) return;
    std::vector<TextChange> ch;
    ch.swap(pending_);
    for (auto& l : changeListeners_) l(ch);
}

void Editor::beginTransaction() {
    if (txDepth_++ == 0) {
        endCompositionSilently();
        openBatch(Kind::Other);
    }
}

void Editor::endTransaction() {
    if (txDepth_ == 0) return;
    if (--txDepth_ == 0) closeBatch();
}

size_t Editor::mapOffset(size_t pos, size_t offset, size_t removeLen, size_t insertLen, bool stickRight) const {
    if (pos < offset || (pos == offset && !stickRight)) return pos;
    if (pos >= offset + removeLen) return pos - removeLen + insertLen;
    return offset;  // inside the removed range
}

void Editor::rawReplace(size_t offset, size_t removeLen, std::string_view insert) {
    assert(current_);
    std::string removed = doc_.text(offset, removeLen);
    pending_.push_back(doc_.replace(offset, removeLen, insert, origin_));
    for (auto& s : sels_) {
        s.anchor = mapOffset(s.anchor, offset, removeLen, insert.size(), removeLen > 0);
        s.head = mapOffset(s.head, offset, removeLen, insert.size(), removeLen > 0);
    }
    current_->ops.push_back({offset, std::move(removed), std::string(insert)});
}

bool Editor::undo() {
    endCompositionSilently();
    if (current_ || undo_.empty()) return false;
    Batch b = std::move(undo_.back());
    undo_.pop_back();
    for (auto it = b.ops.rbegin(); it != b.ops.rend(); ++it)
        pending_.push_back(doc_.replace(it->offset, it->inserted.size(), it->removed, ChangeOrigin::Undo));
    sels_ = b.before;
    primary_ = b.primaryBefore;
    redo_.push_back(std::move(b));
    coalesceOpen_ = false;
    emitChanges();
    notifySelection();
    return true;
}

bool Editor::redo() {
    endCompositionSilently();
    if (current_ || redo_.empty()) return false;
    Batch b = std::move(redo_.back());
    redo_.pop_back();
    for (const auto& op : b.ops)
        pending_.push_back(doc_.replace(op.offset, op.removed.size(), op.inserted, ChangeOrigin::Redo));
    sels_ = b.after;
    primary_ = b.primaryAfter;
    undo_.push_back(std::move(b));
    coalesceOpen_ = false;
    emitChanges();
    notifySelection();
    return true;
}

// ---------------------------------------------------------------------------
// editing

namespace {
struct RangeEdit {
    Range range;
    std::string text;
    size_t sel;  // owning selection index
};
}  // namespace

void Editor::applyEdits(const std::vector<std::pair<Range, std::string>>& edits) {
    // edits are sorted and disjoint. A few edits are applied one by one (each is
    // cheap and gives precise change records). Many edits are folded into one
    // replacement of the covering span, so the cost is linear in the span size
    // instead of (number of edits) x (piece table + line index update).
    constexpr size_t kSpanThreshold = 32;
    if (edits.empty()) return;
    if (edits.size() <= kSpanThreshold) {
        for (auto it = edits.rbegin(); it != edits.rend(); ++it) rawReplace(it->first.start, it->first.length(), it->second);
        return;
    }
    const size_t s = edits.front().first.start, e = edits.back().first.end;
    const std::string seg = doc_.text(s, e - s);
    std::string out;
    out.reserve(seg.size());
    size_t cur = s;
    for (const auto& [r, t] : edits) {
        out.append(seg, cur - s, r.start - cur);
        out += t;
        cur = r.end;
    }
    out.append(seg, cur - s, e - cur);
    rawReplace(s, e - s, out);
}

void Editor::replaceSelections(const std::function<std::string(size_t)>& f, Kind kind) {
    std::vector<RangeEdit> edits;
    for (size_t i = 0; i < sels_.size(); ++i) edits.push_back({sels_[i].range(), f(i), i});
    // ranges come from normalized selections, so they are sorted and disjoint
    openBatch(kind);
    std::vector<std::pair<Range, std::string>> plain;
    plain.reserve(edits.size());
    for (auto& e : edits) plain.push_back({e.range, e.text});
    applyEdits(plain);
    ptrdiff_t cum = 0;
    for (auto& e : edits) {
        const size_t caret = (size_t)((ptrdiff_t)e.range.start + cum) + e.text.size();
        Selection& s = sels_[e.sel];
        s = Selection(caret);
        cum += (ptrdiff_t)e.text.size() - (ptrdiff_t)e.range.length();
    }
    normalizeSelections();
    closeBatch();
}

void Editor::insertText(std::string_view utf8) {
    endCompositionSilently();
    if (utf8.empty() && std::all_of(sels_.begin(), sels_.end(), [](const Selection& s) { return s.empty(); })) return;
    const std::string text = normalizeNewlines(utf8, doc_.newlineString());
    const bool typing = !text.empty() && countLineBreaks(text) == 0 && text.size() <= 16;
    // break typing coalescing at a space -> non-space transition (word granularity)
    if (typing && coalesceOpen_ && !undo_.empty() && undo_.back().kind == Kind::Typing) {
        const auto& ops = undo_.back().ops;
        if (!ops.empty() && !ops.back().inserted.empty()) {
            const bool prevSpace = isSpaceOrTab(ops.back().inserted.back());
            if (prevSpace && !isSpaceOrTab(text.front())) coalesceOpen_ = false;
        }
    }
    replaceSelections([&](size_t) { return text; }, typing ? Kind::Typing : Kind::Other);
}

void Editor::insertNewline(bool autoIndent) {
    endCompositionSilently();
    const std::string nl(doc_.newlineString());
    replaceSelections(
        [&](size_t i) {
            std::string t = nl;
            if (autoIndent && opts_.autoIndent) {
                const size_t st = sels_[i].start();
                const size_t ls = doc_.lineStart(doc_.lineOf(st));
                for (size_t o = ls; o < st && isSpaceOrTab(doc_.byteAt(o)); ++o) t += doc_.byteAt(o);
            }
            return t;
        },
        Kind::Other);
}

void Editor::insertTab(bool useSpaces, int width) {
    width = std::clamp(width, 1, 64);
    endCompositionSilently();
    const bool multiLine = std::any_of(sels_.begin(), sels_.end(), [&](const Selection& s) {
        return doc_.lineOf(s.start()) != doc_.lineOf(s.end());
    });
    if (multiLine) return indentLines(width, !useSpaces);
    if (!useSpaces) return insertText("\t");
    replaceSelections(
        [&](size_t i) {
            const size_t st = sels_[i].start();
            size_t col = 0;
            for (size_t o = doc_.lineStart(doc_.lineOf(st)); o < st; o = boundaries_->nextGrapheme(doc_, o))
                col = doc_.byteAt(o) == '\t' ? (col / width + 1) * width : col + 1;
            return std::string((size_t)(width - (int)(col % width)), ' ');
        },
        Kind::Other);
}

void Editor::deleteRanges(std::vector<Selection> v, Kind kind) {
    if (std::all_of(v.begin(), v.end(), [](const Selection& s) { return s.empty(); })) return;  // nothing to delete
    // open the batch while the carets are still in place: they are what undo
    // restores, and what typing/backspace coalescing compares against
    openBatch(kind);
    sels_ = std::move(v);
    normalizeSelections();  // overlapping ranges from several carets merge here
    replaceSelections([](size_t) { return std::string(); }, kind);
}

void Editor::deleteBackward(DeleteUnit unit) {
    endCompositionSilently();
    std::vector<Range> ranges;
    for (const auto& s : sels_) {
        if (!s.empty()) { ranges.push_back(s.range()); continue; }
        const size_t h = s.head;
        size_t from = h;
        switch (unit) {
            case DeleteUnit::Grapheme: from = boundaries_->prevGrapheme(doc_, h); break;
            case DeleteUnit::Word: from = boundaries_->prevWord(doc_, h); break;
            case DeleteUnit::LineStart: {
                const size_t ls = doc_.lineStart(doc_.lineOf(h));
                from = (h == ls) ? boundaries_->prevGrapheme(doc_, h) : ls;
                break;
            }
            case DeleteUnit::LineEnd: from = h; break;
        }
        ranges.push_back({from, h});
    }
    std::vector<Selection> v;
    for (auto& r : ranges) v.push_back(Selection(r.start, r.end));
    deleteRanges(std::move(v), Kind::DeleteBack);
}

void Editor::deleteForward(DeleteUnit unit) {
    endCompositionSilently();
    std::vector<Selection> v;
    for (const auto& s : sels_) {
        if (!s.empty()) { v.push_back(s); continue; }
        const size_t h = s.head;
        size_t to = h;
        switch (unit) {
            case DeleteUnit::Grapheme: to = boundaries_->nextGrapheme(doc_, h); break;
            case DeleteUnit::Word: to = boundaries_->nextWord(doc_, h); break;
            case DeleteUnit::LineEnd: {
                const size_t le = doc_.lineEnd(doc_.lineOf(h));
                to = (h == le) ? boundaries_->nextGrapheme(doc_, h) : le;
                break;
            }
            case DeleteUnit::LineStart: to = h; break;
        }
        v.push_back(Selection(h, to));
    }
    deleteRanges(std::move(v), Kind::DeleteFwd);
}

void Editor::replaceRange(Range r, std::string_view utf8) {
    endCompositionSilently();
    const size_t len = doc_.length();
    r.start = doc_.clampToCodePoint(std::min(r.start, len));
    r.end = doc_.clampToCodePoint(std::min(std::max(r.end, r.start), len));
    const ChangeOrigin saved = origin_;
    origin_ = ChangeOrigin::Programmatic;
    openBatch(Kind::Other);
    rawReplace(r.start, r.length(), utf8);
    normalizeSelections();
    closeBatch();
    origin_ = saved;
}

std::vector<size_t> Editor::selectedLines() const {
    std::vector<size_t> lines;
    for (const auto& s : sels_) {
        size_t a = doc_.lineOf(s.start());
        size_t b = doc_.lineOf(s.end());
        // a multi-line selection ending at column 0 does not include that line
        if (b > a && doc_.lineStart(b) == s.end()) --b;
        for (size_t l = a; l <= b; ++l) lines.push_back(l);
    }
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return lines;
}

void Editor::indentLines(int width, bool useTabs) {
    width = std::clamp(width, 1, 64);
    endCompositionSilently();
    const auto lines = selectedLines();
    const std::string pad = useTabs ? std::string("\t") : std::string((size_t)width, ' ');
    const bool many = lines.size() > 1;
    openBatch(Kind::Other);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        if (many && doc_.lineStart(*it) == doc_.lineEnd(*it)) continue;  // skip blank lines
        rawReplace(doc_.lineStart(*it), 0, pad);  // positions at column 0 stay at column 0
    }
    normalizeSelections();
    closeBatch();
}

void Editor::unindentLines(int width) {
    width = std::clamp(width, 1, 64);
    endCompositionSilently();
    const auto lines = selectedLines();
    openBatch(Kind::Other);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        const size_t ls = doc_.lineStart(*it), le = doc_.lineEnd(*it);
        size_t n = 0;
        if (ls < le && doc_.byteAt(ls) == '\t') n = 1;
        else while (n < (size_t)width && ls + n < le && doc_.byteAt(ls + n) == ' ') ++n;
        if (n) rawReplace(ls, n, {});
    }
    normalizeSelections();
    closeBatch();
}

namespace {
struct Block { size_t first, last; };
std::vector<Block> toBlocks(const std::vector<size_t>& lines) {
    std::vector<Block> out;
    for (size_t l : lines) {
        if (!out.empty() && out.back().last + 1 == l) out.back().last = l;
        else out.push_back({l, l});
    }
    return out;
}
}  // namespace

void Editor::deleteLines() {
    endCompositionSilently();
    const auto blocks = toBlocks(selectedLines());
    openBatch(Kind::Other);
    for (auto it = blocks.rbegin(); it != blocks.rend(); ++it) {
        size_t st = doc_.lineStart(it->first);
        const size_t en = doc_.lineEndWithBreak(it->last);
        if (en == doc_.length() && it->first > 0 && !endsWithBreak(doc_.text(st, en - st)))
            st = doc_.lineEnd(it->first - 1);  // last line without break: eat the previous break
        for (auto& s : sels_) {
            if (s.start() >= st && s.end() <= en) s = Selection(st);
        }
        rawReplace(st, en - st, {});
    }
    // carets end up at the start of the line that followed
    for (auto& s : sels_) {
        size_t l = doc_.lineOf(s.head);
        if (s.head != doc_.lineStart(l) && s.head == doc_.lineEnd(l) && l + 1 < doc_.lineCount()) {
            s = Selection(doc_.lineStart(l + 1));
        }
    }
    normalizeSelections();
    closeBatch();
}

void Editor::duplicateLines(Direction dir) {
    endCompositionSilently();
    const auto blocks = toBlocks(selectedLines());
    const auto before = sels_;
    // every selection lies inside exactly one block (its lines are all selected)
    std::vector<size_t> owner(before.size(), 0);
    for (size_t i = 0; i < before.size(); ++i) {
        const size_t l = doc_.lineOf(before[i].start());
        for (size_t bi = 0; bi < blocks.size(); ++bi)
            if (blocks[bi].first <= l && l <= blocks[bi].last) owner[i] = bi;
    }
    std::vector<size_t> inserted(blocks.size());
    openBatch(Kind::Other);
    // descending: when block bi is edited, everything before it is still original
    for (size_t bi = blocks.size(); bi-- > 0;) {
        const Block& b = blocks[bi];
        const size_t st = doc_.lineStart(b.first);
        const size_t en = doc_.lineEndWithBreak(b.last);
        const std::string seg = doc_.text(st, en - st);
        if (endsWithBreak(seg)) {
            inserted[bi] = seg.size();
            rawReplace(st, 0, seg);  // copy above, original below
        } else {
            // last line of the document: append "<break><content>" below it
            const std::string copy = std::string(doc_.newlineString()) + seg;
            inserted[bi] = copy.size();
            rawReplace(en, 0, copy);
        }
    }
    // Upper text keeps the original offsets; the lower copy is `inserted` bytes
    // further down. Forward puts the carets on the lower copy.
    std::vector<Selection> out = before;
    for (size_t i = 0; i < before.size(); ++i) {
        size_t shift = 0;
        for (size_t bj = 0; bj < owner[i]; ++bj) shift += inserted[bj];
        if (dir == Direction::Forward) shift += inserted[owner[i]];
        out[i].anchor = before[i].anchor + shift;
        out[i].head = before[i].head + shift;
    }
    sels_ = out;
    normalizeSelections();
    closeBatch();
}

void Editor::moveLines(Direction dir) {
    endCompositionSilently();
    const auto blocks = toBlocks(selectedLines());
    if (blocks.empty()) return;
    if (dir == Direction::Backward && blocks.front().first == 0) return;
    if (dir == Direction::Forward && blocks.back().last + 1 >= doc_.lineCount()) return;
    const auto before = sels_;
    struct Move { size_t oldStart, oldEnd, newStart; };
    std::vector<Move> moves;
    openBatch(Kind::Other);
    for (size_t bi = blocks.size(); bi-- > 0;) {
        const Block& b = blocks[bi];
        const size_t bs = doc_.lineStart(b.first);
        const size_t be = doc_.lineEndWithBreak(b.last);
        const std::string block = doc_.text(bs, be - bs);
        if (dir == Direction::Backward) {
            const size_t ps = doc_.lineStart(b.first - 1);
            const std::string prev = doc_.text(ps, bs - ps);
            std::string nt;
            if (endsWithBreak(block)) nt = block + prev;
            else nt = block + trailingBreak(prev) + stripTrailingBreak(prev);
            rawReplace(ps, nt.size(), nt);
            moves.push_back({bs, be, ps});
        } else {
            const size_t ns = be;
            const size_t ne = doc_.lineEndWithBreak(b.last + 1);
            const std::string next = doc_.text(ns, ne - ns);
            std::string nt;
            size_t newBlockStart;
            if (endsWithBreak(next)) {
                nt = next + block;
                newBlockStart = bs + next.size();
            } else {
                const std::string brk = trailingBreak(block);
                nt = next + brk + stripTrailingBreak(block);
                newBlockStart = bs + next.size() + brk.size();
            }
            rawReplace(bs, nt.size(), nt);
            moves.push_back({bs, be, newBlockStart});
        }
    }
    std::vector<Selection> out = before;
    for (size_t i = 0; i < before.size(); ++i) {
        for (const auto& m : moves) {
            if (before[i].start() >= m.oldStart && before[i].end() <= m.oldEnd) {
                out[i].anchor = before[i].anchor - m.oldStart + m.newStart;
                out[i].head = before[i].head - m.oldStart + m.newStart;
            }
        }
    }
    sels_ = out;
    normalizeSelections();
    closeBatch();
}

// ---------------------------------------------------------------------------
// clipboard

std::string Editor::copy(bool* lineMode) const {
    const bool allEmpty = std::all_of(sels_.begin(), sels_.end(), [](const Selection& s) { return s.empty(); });
    if (lineMode) *lineMode = allEmpty;
    std::string out;
    if (allEmpty) {
        std::vector<size_t> lines;
        for (const auto& s : sels_) lines.push_back(doc_.lineOf(s.head));
        lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
        for (size_t l : lines) {
            out += doc_.lineText(l);
            out += doc_.newlineString();
        }
        return out;
    }
    bool first = true;
    for (const auto& s : sels_) {
        if (s.empty()) continue;
        if (!first) out += doc_.newlineString();
        out += doc_.text(s.range());
        first = false;
    }
    return out;
}

std::string Editor::cut(bool* lineMode) {
    bool lm = false;
    std::string t = copy(&lm);
    if (lineMode) *lineMode = lm;
    if (lm) deleteLines();
    else replaceSelections([](size_t) { return std::string(); }, Kind::Other);
    return t;
}

void Editor::paste(std::string_view text, bool lineMode) {
    endCompositionSilently();
    const std::string t = normalizeNewlines(text, doc_.newlineString());
    const bool allEmpty = std::all_of(sels_.begin(), sels_.end(), [](const Selection& s) { return s.empty(); });
    if (lineMode && allEmpty) {
        std::string block = t;
        if (!endsWithBreak(block)) block += doc_.newlineString();
        std::vector<size_t> lines;
        for (const auto& s : sels_) lines.push_back(doc_.lineOf(s.head));
        lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
        // a caret moves down by one block per pasted line start at or before it
        std::vector<size_t> shift(sels_.size(), 0);
        for (size_t i = 0; i < sels_.size(); ++i)
            for (size_t l : lines)
                if (doc_.lineStart(l) <= sels_[i].head) shift[i] += block.size();
        const auto before = sels_;
        openBatch(Kind::Other);
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) rawReplace(doc_.lineStart(*it), 0, block);
        for (size_t i = 0; i < before.size(); ++i) sels_[i] = Selection(before[i].head + shift[i]);
        normalizeSelections();
        closeBatch();
        return;
    }
    auto lines = splitLines(t);
    if (sels_.size() > 1 && lines.size() == sels_.size()) {
        replaceSelections([&](size_t i) { return lines[i]; }, Kind::Other);
        return;
    }
    replaceSelections([&](size_t) { return t; }, Kind::Other);
}

// ---------------------------------------------------------------------------
// IME composition

void Editor::endCompositionSilently() {
    if (!comp_.active) return;
    comp_ = {};
    for (auto& l : compositionListeners_) l();
}

void Editor::setComposition(std::string_view text, size_t caretBytes, size_t selLen) {
    if (text.empty()) {
        cancelComposition();
        return;
    }
    if (!comp_.active) {
        coalesceOpen_ = coalesceOpen_ && !undo_.empty() && undo_.back().kind == Kind::Typing;
        if (std::any_of(sels_.begin(), sels_.end(), [](const Selection& s) { return !s.empty(); }))
            replaceSelections([](size_t) { return std::string(); }, Kind::Other);
    }
    comp_.active = true;
    comp_.text = std::string(text);
    comp_.caret = std::min(caretBytes, comp_.text.size());
    comp_.selectionLength = std::min(selLen, comp_.text.size() - comp_.caret);
    for (auto& l : compositionListeners_) l();
}

void Editor::commitComposition(std::string_view text) {
    const bool was = comp_.active;
    comp_ = {};
    if (was) for (auto& l : compositionListeners_) l();
    if (!text.empty()) insertText(text);
}

void Editor::cancelComposition() {
    if (!comp_.active) return;
    comp_ = {};
    for (auto& l : compositionListeners_) l();
}

// ---------------------------------------------------------------------------
// search

std::vector<Range> Editor::rawFind(const SearchQuery& q) const {
    std::vector<Range> out;
    if (q.pattern.empty()) return out;
    const std::string text = doc_.text();
    if (q.regex) {
        auto flags = std::regex::ECMAScript;
        if (!q.caseSensitive) flags |= std::regex::icase;
        const std::regex re(q.pattern, flags);
        for (auto it = std::sregex_iterator(text.begin(), text.end(), re); it != std::sregex_iterator(); ++it) {
            const size_t s = (size_t)it->position(0), e = s + (size_t)it->length(0);
            if (s == e) continue;  // skip empty matches
            out.push_back({s, e});
        }
    } else if (q.caseSensitive) {
        for (size_t p = text.find(q.pattern); p != std::string::npos; p = text.find(q.pattern, p + q.pattern.size()))
            out.push_back({p, p + q.pattern.size()});
    } else {
        std::string lt = text, lp = q.pattern;
        std::transform(lt.begin(), lt.end(), lt.begin(), asciiLower);
        std::transform(lp.begin(), lp.end(), lp.begin(), asciiLower);
        for (size_t p = lt.find(lp); p != std::string::npos; p = lt.find(lp, p + lp.size())) out.push_back({p, p + lp.size()});
    }
    // never split a grapheme cluster (e.g. "e" inside "é", or a ZWJ emoji)
    auto boundaryOk = [&](size_t pos) { return boundaries_->isGraphemeBoundary(doc_, pos); };
    auto wordBoundary = [&](size_t pos) {
        if (pos == 0 || pos >= text.size()) return true;
        size_t l;
        const auto b = unicode::wordClass(utf8::decode(text, pos, l));
        const auto a = unicode::wordClass(utf8::decode(text, utf8::prevStart(text, pos), l));
        return !(unicode::isWordishClass(a) && unicode::isWordishClass(b) && a == b);
    };
    out.erase(std::remove_if(out.begin(), out.end(),
                             [&](const Range& r) {
                                 if (!boundaryOk(r.start) || !boundaryOk(r.end)) return true;
                                 if (q.wholeWord && (!wordBoundary(r.start) || !wordBoundary(r.end))) return true;
                                 return false;
                             }),
              out.end());
    return out;
}

std::vector<Range> Editor::findAll(const SearchQuery& q) const { return rawFind(q); }

std::optional<Range> Editor::find(const SearchQuery& q, size_t from, Direction dir, bool wrap) const {
    const auto m = rawFind(q);
    if (m.empty()) return std::nullopt;
    if (dir == Direction::Forward) {
        for (const auto& r : m)
            if (r.start >= from) return r;
        return wrap ? std::optional<Range>(m.front()) : std::nullopt;
    }
    for (auto it = m.rbegin(); it != m.rend(); ++it)
        if (it->end <= from) return *it;
    return wrap ? std::optional<Range>(m.back()) : std::nullopt;
}

bool Editor::findNext(const SearchQuery& q, Direction dir) {
    const Selection p = primary();
    const auto r = find(q, dir == Direction::Forward ? p.end() : p.start(), dir);
    if (!r) return false;
    setSelection(r->start, r->end);
    return true;
}

namespace {

// $1.. of `replacement` expanded against the match at `r`, matched again in the whole text so that
// lookahead, \b, ^ and $ see the same context the search saw (not just the matched bytes)
std::string formatMatch(const std::string& text, const std::regex& re, Range r, std::string_view replacement) {
    if (r.start > text.size()) return std::string(replacement);
    auto flags = std::regex_constants::match_continuous;
    if (r.start > 0) flags |= std::regex_constants::match_prev_avail;
    std::smatch m;
    if (std::regex_search(text.begin() + (ptrdiff_t)r.start, text.end(), m, re, flags) &&
        (size_t)m.length(0) == r.length())
        return m.format(std::string(replacement));
    return std::string(replacement);
}

}  // namespace

std::string Editor::expandReplacement(const SearchQuery& q, Range match, std::string_view replacement) const {
    if (!q.regex) return std::string(replacement);
    auto flags = std::regex::ECMAScript;
    if (!q.caseSensitive) flags |= std::regex::icase;
    return formatMatch(doc_.text(), std::regex(q.pattern, flags), match, replacement);
}

size_t Editor::replaceAll(const SearchQuery& q, std::string_view replacement) {
    endCompositionSilently();
    const auto matches = rawFind(q);
    if (matches.empty()) return 0;
    std::vector<std::string> repl(matches.size(), std::string(replacement));
    if (q.regex) {
        const std::string text = doc_.text();
        auto flags = std::regex::ECMAScript;
        if (!q.caseSensitive) flags |= std::regex::icase;
        const std::regex re(q.pattern, flags);
        for (size_t i = 0; i < matches.size(); ++i) repl[i] = formatMatch(text, re, matches[i], replacement);
    }
    std::vector<std::pair<Range, std::string>> edits;
    edits.reserve(matches.size());
    for (size_t i = 0; i < matches.size(); ++i) edits.push_back({matches[i], std::move(repl[i])});
    // map selections through all edits (a position inside a match goes to the end of its replacement)
    auto mapPos = [&](size_t p) {
        ptrdiff_t delta = 0;
        for (const auto& [r, t] : edits) {
            if (r.end <= p) delta += (ptrdiff_t)t.size() - (ptrdiff_t)r.length();
            else if (r.start < p) return (size_t)((ptrdiff_t)r.start + delta) + t.size();
            else break;
        }
        return (size_t)((ptrdiff_t)p + delta);
    };
    std::vector<Selection> mapped = sels_;
    for (auto& sel : mapped) { sel.anchor = mapPos(sel.anchor); sel.head = mapPos(sel.head); }
    openBatch(Kind::Other);
    applyEdits(edits);
    sels_ = std::move(mapped);
    normalizeSelections();
    closeBatch();
    return matches.size();
}

}  // namespace ec
