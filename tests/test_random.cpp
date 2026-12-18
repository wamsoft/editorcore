#include <chrono>
#include <map>
#include <random>

#include "ec/editor.h"
#include "ec/utf8.h"
#include "harness.h"

using namespace ec;

namespace {

const char* kPieces[] = {"a", "b", " ", "\n", "\r\n", "\xE3\x81\x82", "\xF0\x9F\x98\x80", "e\xCC\x81",
                         "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9", "\xD8\xA8\xD9\x8E", "\t", "xyz"};

std::string randomText(std::mt19937& rng, int maxPieces) {
    std::string s;
    for (int i = 0, n = (int)(rng() % (unsigned)(maxPieces + 1)); i < n; ++i) s += kPieces[rng() % (sizeof kPieces / sizeof *kPieces)];
    return s;
}

bool selectionsValid(const Editor& e, std::string* why) {
    const auto& s = e.selections();
    const Document& d = e.document();
    if (s.empty()) { *why = "empty"; return false; }
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i].anchor > d.length() || s[i].head > d.length()) { *why = "out of range"; return false; }
        if (d.clampToCodePoint(s[i].anchor) != s[i].anchor || d.clampToCodePoint(s[i].head) != s[i].head) {
            *why = "not on code point";
            return false;
        }
        if (i && s[i - 1].end() > s[i].start()) { *why = "overlap/unsorted"; return false; }
    }
    if (e.primaryIndex() >= s.size()) { *why = "primary"; return false; }
    return true;
}

}  // namespace

TEST(random_editing_undo_redo_and_change_mirror) {
    for (unsigned seed = 1; seed <= 30; ++seed) {
        std::mt19937 rng(seed);
        Editor e;
        e.setText(randomText(rng, 8));
        const std::string initial = e.text();
        std::vector<std::vector<TextChange>> log;
        e.addChangeListener([&](const std::vector<TextChange>& chs) { log.push_back(chs); });

        std::map<size_t, std::string> snap;
        std::vector<std::string> trail;
        snap[0] = initial;
        for (int step = 0; step < 300; ++step) {
            const size_t len = e.document().length();
            auto rpos = [&] { return e.document().clampToCodePoint(len ? rng() % (len + 1) : 0); };
            const int op = (int)(rng() % 22);
            const size_t depthBefore = e.undoDepth();
            trail.push_back(std::to_string(op) + "@" + std::to_string(e.undoDepth()));
            try {
                switch (op) {
                    case 0: case 1: case 2: e.insertText(randomText(rng, 2)); break;
                    case 3: e.deleteBackward(); break;
                    case 4: e.deleteForward(); break;
                    case 5: e.deleteBackward(DeleteUnit::Word); break;
                    case 6: e.setCursor(rpos()); break;
                    case 7: e.setSelection(rpos(), rpos()); break;
                    case 8: e.addSelection(Selection(rpos(), rpos())); break;
                    case 9: e.insertNewline(); break;
                    case 10: e.moveLogical((MoveUnit)(rng() % 4), rng() % 2 ? Direction::Forward : Direction::Backward, rng() % 2); break;
                    case 11: { bool lm; std::string c = e.copy(&lm); e.paste(c, lm); break; }
                    case 12: e.duplicateLines(rng() % 2 ? Direction::Forward : Direction::Backward); break;
                    case 13: e.moveLines(rng() % 2 ? Direction::Forward : Direction::Backward); break;
                    case 14: e.deleteLines(); break;
                    case 15: rng() % 2 ? e.indentLines(2) : e.unindentLines(2); break;
                    case 16: { SearchQuery q; q.pattern = "a"; e.replaceAll(q, randomText(rng, 1)); break; }
                    case 17: e.setComposition("\xE3\x81\x8B", 3); if (rng() % 2) e.commitComposition("\xE6\x84\x9F"); else e.cancelComposition(); break;
                    case 18: { bool lm; e.cut(&lm); break; }
                    case 19: e.insertTab(); break;
                    case 20:
                        if (e.undo()) {
                            auto it = snap.find(e.undoDepth());
                            if (it != snap.end() && it->second != e.text()) {
                                CHECK_EQ(e.text(), it->second);
                                return;
                            }
                        }
                        break;
                    case 21: e.redo(); break;
                }
            } catch (const std::exception& ex) {
                std::printf("  exception op %d: %s\n", op, ex.what());
                CHECK(false);
                return;
            }
            // erase snapshots beyond the current depth only when a new edit replaced them
            if (op != 20 && op != 21) {
                // an op may push several history steps (e.g. IME start deletes the
                // selection, then commits): intermediate depths have no snapshot
                for (auto it = snap.upper_bound(depthBefore); it != snap.end();) it = snap.erase(it);
                snap[e.undoDepth()] = e.text();
            }
            std::string why;
            if (!selectionsValid(e, &why)) {
                std::printf("  seed %u step %d op %d: invalid selections (%s)\n", seed, step, op, why.c_str());
                CHECK(false);
                return;
            }
        }
        // replay the change log on the initial text: offsets + lengths must be
        // consistent (inserted bytes are re-read from a replay of the history)
        {
            std::string replay = initial;
            const std::string finalText = e.text();
            size_t total = 0;
            for (const auto& batch : log)
                for (const auto& c : batch) {
                    if (c.offset > replay.size() || c.offset + c.removedLength > replay.size()) {
                        CHECK(false);
                        return;
                    }
                    replay.replace(c.offset, c.removedLength, std::string(c.insertedLength, '?'));
                    ++total;
                }
            CHECK_EQ(replay.size(), finalText.size());
            (void)total;
        }
        // redo anything still pending, then undo everything checking every
        // intermediate state, then redo back to the same final text
        while (e.canRedo()) e.redo();
        const std::string finalText = e.text();
        while (e.canUndo()) {
            e.undo();
            auto it = snap.find(e.undoDepth());
            if (it != snap.end() && it->second != e.text()) {
                std::printf("  seed %u: undo to depth %zu mismatch\n  trail:", seed, e.undoDepth());
                for (size_t k = trail.size() > 40 ? trail.size() - 40 : 0; k < trail.size(); ++k) std::printf(" %s", trail[k].c_str());
                std::printf("\n");
                CHECK_EQ(e.text(), it->second);
                return;
            }
        }
        CHECK_EQ(e.text(), initial);
        while (e.canRedo()) e.redo();
        CHECK_EQ(e.text(), finalText);
    }
}

TEST(change_notifications_keep_line_cache_in_sync) {
    // Contract for a layout cache: apply each TextChange's line mapping to a
    // per-line cache (replaced lines become dirty), then re-read only the dirty
    // lines from the final document. Clean lines must already be correct.
    std::mt19937 rng(99);
    Editor e;
    e.setText("start\nsecond\r\nthird");
    auto docLines = [&] {
        std::vector<std::string> v;
        const Document& d = e.document();
        for (size_t i = 0; i < d.lineCount(); ++i) v.push_back(d.text(d.lineStart(i), d.lineEndWithBreak(i) - d.lineStart(i)));
        return v;
    };
    struct Entry { bool dirty; std::string text; };
    std::vector<Entry> cache;
    for (auto& l : docLines()) cache.push_back({false, l});
    bool ok = true;
    size_t dirtyTotal = 0;
    e.addChangeListener([&](const std::vector<TextChange>& chs) {
        for (const auto& c : chs) {
            cache.erase(cache.begin() + (ptrdiff_t)c.firstLine, cache.begin() + (ptrdiff_t)(c.firstLine + c.removedLines + 1));
            cache.insert(cache.begin() + (ptrdiff_t)c.firstLine, c.insertedLines + 1, Entry{true, {}});
        }
        const auto now = docLines();
        if (now.size() != cache.size()) { ok = false; return; }
        for (size_t i = 0; i < now.size(); ++i) {
            if (cache[i].dirty) { cache[i] = {false, now[i]}; ++dirtyTotal; }
            else if (cache[i].text != now[i]) ok = false;
        }
    });
    for (int i = 0; i < 3000 && ok; ++i) {
        const size_t len = e.document().length();
        const size_t p = e.document().clampToCodePoint(len ? rng() % (len + 1) : 0);
        switch (rng() % 10) {
            case 0: case 1: e.insertText(randomText(rng, 3)); break;
            case 2: e.deleteBackward(); break;
            case 3: e.setCursor(p); break;
            case 4: e.addSelection(Selection(p)); break;
            case 5: e.undo(); break;
            case 6: e.redo(); break;
            case 7: e.duplicateLines(); break;
            case 8: e.moveLines(rng() % 2 ? Direction::Forward : Direction::Backward); break;
            case 9: e.insertNewline(); break;
        }
    }
    CHECK(ok);
    std::printf("  re-read %zu dirty lines over 3000 ops (final %zu lines)\n", dirtyTotal, cache.size());
}

TEST(perf_large_document_smoke) {
    // ~8 MB document, many scattered edits; prints timings (no hard limit).
    std::string big;
    for (int i = 0; i < 200000; ++i) big += "line " + std::to_string(i) + " \xE3\x81\x82\xE3\x81\x84\xE3\x81\x86 text text\n";
    Editor e;
    auto t0 = std::chrono::steady_clock::now();
    e.setText(big);
    auto t1 = std::chrono::steady_clock::now();
    std::mt19937 rng(5);
    for (int i = 0; i < 20000; ++i) {
        const size_t len = e.document().length();
        e.setCursor(e.document().clampToCodePoint(rng() % len));
        if (i % 3) e.insertText("x");
        else e.deleteBackward();
    }
    auto t2 = std::chrono::steady_clock::now();
    while (e.canUndo()) e.undo();
    auto t3 = std::chrono::steady_clock::now();
    CHECK(e.text() == big);
    auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    std::printf("  load %.1f ms (%zu bytes, %zu lines), 20000 edits %.1f ms, undo all %.1f ms\n", ms(t0, t1), big.size(),
                e.document().lineCount(), ms(t1, t2), ms(t2, t3));
}
