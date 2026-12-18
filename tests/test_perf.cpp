#include <chrono>
#include <random>
#include "ec/editor.h"
#include "harness.h"
#include "../src/piece_table.h"
using namespace ec;
namespace { double msSince(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); } }
TEST(perf_breakdown) {
    std::string big;
    for (int i = 0; i < 200000; ++i) big += "line " + std::to_string(i) + " text text text\n";
    std::mt19937 rng(5);
    std::vector<size_t> pos(20000);
    for (auto& p : pos) p = rng() % big.size();
    {
        detail::PieceTable pt; pt.initFromFile(big.data(), big.size());
        auto t = std::chrono::steady_clock::now();
        for (size_t p : pos) pt.insert(p % pt.length(), "x");
        std::printf("  piece table only, 20000 random inserts: %.1f ms (%zu pieces)\n", msSince(t), pt.pieces.size());
    }
    {
        Document d(big);
        auto t = std::chrono::steady_clock::now();
        for (size_t p : pos) d.replace(p % d.length(), 0, "x");
        std::printf("  Document::replace, same inserts: %.1f ms\n", msSince(t));
    }
    {
        Document d(big);
        auto t = std::chrono::steady_clock::now();
        size_t p = big.size() / 2;
        for (int i = 0; i < 20000; ++i) { d.replace(p, 0, "x"); ++p; }
        std::printf("  Document::replace, 20000 sequential typing inserts: %.1f ms\n", msSince(t));
    }
    {
        Editor e; e.setText(big);
        SearchQuery q; q.pattern = "text";
        auto t = std::chrono::steady_clock::now();
        size_t n = e.replaceAll(q, "TEXT!");
        std::printf("  replaceAll %zu matches: %.1f ms\n", n, msSince(t));
        t = std::chrono::steady_clock::now();
        e.undo();
        std::printf("  undo: %.1f ms\n", msSince(t));
        CHECK(e.text() == big);
        t = std::chrono::steady_clock::now();
        e.redo();
        std::printf("  redo: %.1f ms\n", msSince(t));
    }
    {
        Editor e; e.setText(big);
        std::vector<Selection> s;
        for (size_t l = 0; l < 10000; ++l) s.push_back(Selection(e.document().lineStart(l * 20)));
        e.setSelections(s);
        auto t = std::chrono::steady_clock::now();
        for (int i = 0; i < 10; ++i) e.insertText("y");
        std::printf("  10 keystrokes with 10000 cursors: %.1f ms\n", msSince(t));
    }
}
