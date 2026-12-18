#include <fstream>
#include <sstream>

#include "ec/boundaries.h"
#include "ec/document.h"
#include "ec/utf8.h"
#include "harness.h"

using namespace ec;

// Runs the official UAX #29 conformance file (GraphemeBreakTest.txt, Unicode 17.0)
// through both the raw segmenter and the Document-based boundary API.
TEST(grapheme_conformance_unicode17) {
    std::ifstream in(EC_UCD_DIR "/GraphemeBreakTest.txt");
    REQUIRE(in.good());
    std::string line;
    int cases = 0, bad = 0, badDoc = 0;
    UnicodeBoundaries ub;
    while (std::getline(in, line)) {
        const auto hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        std::istringstream ss(line);
        std::string tok;
        std::vector<uint32_t> cps;
        std::vector<bool> brk;  // brk[i]: boundary before cps[i]; brk[n]: at end
        while (ss >> tok) {
            if (tok == "\xC3\xB7") brk.push_back(true);        // ÷
            else if (tok == "\xC3\x97") brk.push_back(false);  // ×
            else cps.push_back((uint32_t)std::stoul(tok, nullptr, 16));
        }
        ++cases;
        unicode::GraphemeBreaker br;
        bool ok = true;
        for (size_t i = 0; i < cps.size(); ++i)
            if (br.feed(cps[i]) != brk[i]) ok = false;
        if (!ok) {
            if (++bad <= 5) std::printf("  segmenter mismatch: %s\n", line.c_str());
        }
        // Document path: collect boundaries via nextGrapheme
        std::string s;
        std::vector<size_t> byteAt;
        for (auto cp : cps) { byteAt.push_back(s.size()); utf8::append(s, cp); }
        byteAt.push_back(s.size());
        Document d(s);
        std::vector<size_t> expect, got;
        for (size_t i = 1; i <= cps.size(); ++i)
            if (brk[i]) expect.push_back(byteAt[i]);
        for (size_t p = 0; p < s.size();) { p = ub.nextGrapheme(d, p); got.push_back(p); }
        std::vector<size_t> gotBack;
        for (size_t p = s.size(); p > 0;) { gotBack.insert(gotBack.begin(), p); p = ub.prevGrapheme(d, p); }
        if (got != expect || gotBack != expect) {
            if (++badDoc <= 5) std::printf("  document mismatch: %s\n", line.c_str());
        }
    }
    std::printf("  %d conformance cases\n", cases);
    CHECK(cases > 700);
    CHECK_EQ(bad, 0);
    CHECK_EQ(badDoc, 0);
}

TEST(grapheme_typical_sequences) {
    UnicodeBoundaries ub;
    auto clusters = [&](const std::string& s) {
        Document d(s);
        std::vector<std::string> out;
        for (size_t p = 0; p < s.size();) {
            size_t n = ub.nextGrapheme(d, p);
            out.push_back(s.substr(p, n - p));
            p = n;
        }
        return out.size();
    };
    CHECK_EQ(clusters("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7"), (size_t)1);  // family ZWJ
    CHECK_EQ(clusters("\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8"), (size_t)2);  // JP US flags
    CHECK_EQ(clusters("\xD8\xA8\xD9\x8E\xD9\x90"), (size_t)1);         // Arabic beh + fatha + kasra
    CHECK_EQ(clusters("\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB7"), (size_t)1);  // Devanagari KSSA (GB9c)
    CHECK_EQ(clusters("\xE1\x84\x80\xE1\x85\xA1\xE1\x86\xA8"), (size_t)1);  // Hangul jamo L V T
    CHECK_EQ(clusters("\xE3\x81\x8B\xE3\x82\x99"), (size_t)1);          // か + combining dakuten
    CHECK_EQ(clusters("a\r\nb"), (size_t)3);
}

TEST(word_boundaries) {
    UnicodeBoundaries ub;
    Document d("foo_bar  baz, \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE6\x96\x87\n x");
    // foo_bar|  baz|, 日本語|の|文|
    CHECK_EQ(ub.nextWord(d, 0), (size_t)7);
    CHECK_EQ(ub.nextWord(d, 7), (size_t)12);
    CHECK_EQ(ub.nextWord(d, 12), (size_t)13);   // ","
    CHECK_EQ(ub.nextWord(d, 13), (size_t)23);   // " 日本語"
    CHECK_EQ(ub.nextWord(d, 23), (size_t)26);   // "の"
    CHECK_EQ(ub.prevWord(d, 23), (size_t)14);
    CHECK_EQ(ub.prevWord(d, 12), (size_t)9);
    CHECK_EQ(ub.prevWord(d, 9), (size_t)0);
}
