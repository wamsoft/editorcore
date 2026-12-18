#include <random>

#include "ec/document.h"
#include "harness.h"

using namespace ec;

TEST(document_basic_lines) {
    Document d("ab\ncd\r\nef\rgh");
    CHECK_EQ(d.lineCount(), (size_t)4);
    CHECK_EQ(d.lineText(0), std::string("ab"));
    CHECK_EQ(d.lineText(1), std::string("cd"));
    CHECK_EQ(d.lineText(2), std::string("ef"));
    CHECK_EQ(d.lineText(3), std::string("gh"));
    CHECK_EQ(d.lineOf(4), (size_t)1);
    CHECK_EQ(d.lineOf(6), (size_t)1);  // the LF of CRLF belongs to line 1
    CHECK_EQ(d.lineOf(7), (size_t)2);
    CHECK(d.newlineStyle() == NewlineStyle::LF);
}

TEST(document_crlf_join_and_split) {
    Document d("a\rb");
    CHECK_EQ(d.lineCount(), (size_t)2);
    // inserting LF right after CR joins them into one break: still 2 lines
    auto ch = d.replace(2, 0, "\n");
    CHECK_EQ(d.text(), std::string("a\r\nb"));
    CHECK_EQ(d.lineCount(), (size_t)2);
    CHECK_EQ(d.lineStarts(), d.computeLineStartsSlow());
    CHECK_EQ((long long)ch.insertedLines - (long long)ch.removedLines, 0LL);
    // inserting between CR and LF splits into two breaks
    d.replace(2, 0, "x");
    CHECK_EQ(d.text(), std::string("a\rx\nb"));
    CHECK_EQ(d.lineCount(), (size_t)3);
    CHECK_EQ(d.lineStarts(), d.computeLineStartsSlow());
}

TEST(document_trailing_break) {
    Document d("abc\n");
    CHECK_EQ(d.lineCount(), (size_t)2);
    CHECK_EQ(d.lineText(1), std::string(""));
    d.replace(3, 1, "");
    CHECK_EQ(d.lineCount(), (size_t)1);
}

TEST(document_random_edits_match_reference) {
    std::mt19937 rng(12345);
    const char* alphabet[] = {"a", "b", "\n", "\r", "\r\n", "あ", "😀", "e\xCC\x81", " "};
    for (int round = 0; round < 20; ++round) {
        std::string ref;
        Document d;
        for (int step = 0; step < 400; ++step) {
            const size_t len = ref.size();
            const size_t off = len ? rng() % (len + 1) : 0;
            const size_t rem = (len - off) ? rng() % std::min<size_t>(len - off + 1, 6) : 0;
            std::string ins;
            const int n = rng() % 4;
            for (int i = 0; i < n; ++i) ins += alphabet[rng() % (sizeof alphabet / sizeof *alphabet)];
            ref.replace(off, rem, ins);
            auto ch = d.replace(off, rem, ins);
            if (d.text() != ref) { CHECK_EQ(d.text(), ref); return; }
            if (d.lineStarts() != d.computeLineStartsSlow()) {
                CHECK_EQ(d.lineStarts(), d.computeLineStartsSlow());
                return;
            }
            CHECK_EQ(ch.offset, off);
        }
    }
}

TEST(document_change_line_mapping_reconstructs_lines) {
    // A consumer that only keeps a vector of line strings and applies
    // TextChange line mappings must stay in sync.
    std::mt19937 rng(777);
    const char* alphabet[] = {"x", "\n", "\r", "\r\n", "y"};
    Document d("one\ntwo\r\nthree\rfour");
    auto snapshotLines = [&] {
        std::vector<std::string> v;
        for (size_t i = 0; i < d.lineCount(); ++i) v.push_back(d.text(d.lineStart(i), d.lineEndWithBreak(i) - d.lineStart(i)));
        return v;
    };
    std::vector<std::string> mirror = snapshotLines();
    for (int step = 0; step < 3000; ++step) {
        const size_t len = d.length();
        const size_t off = len ? rng() % (len + 1) : 0;
        const size_t rem = (len - off) ? rng() % std::min<size_t>(len - off + 1, 4) : 0;
        std::string ins;
        for (int i = 0, n = rng() % 3; i < n; ++i) ins += alphabet[rng() % 5];
        auto ch = d.replace(off, rem, ins);
        // replace old lines [first, first+removed] with new lines [first, first+inserted]
        std::vector<std::string> fresh;
        for (size_t l = ch.firstLine; l <= ch.firstLine + ch.insertedLines; ++l)
            fresh.push_back(d.text(d.lineStart(l), d.lineEndWithBreak(l) - d.lineStart(l)));
        mirror.erase(mirror.begin() + (ptrdiff_t)ch.firstLine, mirror.begin() + (ptrdiff_t)(ch.firstLine + ch.removedLines + 1));
        mirror.insert(mirror.begin() + (ptrdiff_t)ch.firstLine, fresh.begin(), fresh.end());
        if (mirror != snapshotLines()) {
            CHECK_EQ(mirror, snapshotLines());
            return;
        }
    }
}

TEST(document_codepoint_helpers) {
    Document d("a\xE3\x81\x82\xF0\x9F\x98\x80" "b");  // a あ 😀 b
    size_t l = 0;
    CHECK_EQ(d.codePointAt(1, &l), (uint32_t)0x3042);
    CHECK_EQ(l, (size_t)3);
    CHECK_EQ(d.prevCodePointStart(8), (size_t)4);
    CHECK_EQ(d.clampToCodePoint(2), (size_t)1);
    CHECK_EQ(d.clampToCodePoint(6), (size_t)4);
    Document bad("\x80\x80z");  // stray continuation bytes: each is its own scalar
    CHECK_EQ(bad.clampToCodePoint(1), (size_t)1);
    CHECK_EQ(bad.prevCodePointStart(2), (size_t)1);
}
