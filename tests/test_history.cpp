// After every operation (typing coalescing off), undo then redo and compare with the
// snapshot taken before the operation. Reports the first failing op.
#include <map>
#include <random>
#include "ec/editor.h"
#include "harness.h"
using namespace ec;
namespace {
const char* kP[] = {"a", "b", " ", "\n", "\r\n", "\xE3\x81\x82", "\xF0\x9F\x98\x80", "e\xCC\x81", "\t", "xyz"};
std::string rt(std::mt19937& rng, int m) { std::string s; for (int i = 0, n = (int)(rng() % (unsigned)(m + 1)); i < n; ++i) s += kP[rng() % 10]; return s; }
}
TEST(history_each_op_undo_redo_exact) {
    for (unsigned seed = 1; seed <= 200; ++seed) {
        std::mt19937 rng(seed);
        Editor e;
        e.options().coalesceTyping = false;
        e.setText(rt(rng, 8));
        for (int step = 0; step < 200; ++step) {
            const std::string before = e.text();
            const size_t depth = e.undoDepth();
            const size_t len = e.document().length();
            auto rpos = [&] { return e.document().clampToCodePoint(len ? rng() % (len + 1) : 0); };
            const int op = (int)(rng() % 19);
            switch (op) {
                case 0: case 1: e.insertText(rt(rng, 2)); break;
                case 2: e.deleteBackward(); break;
                case 3: e.deleteForward(); break;
                case 4: e.deleteBackward(DeleteUnit::Word); break;
                case 5: e.setCursor(rpos()); break;
                case 6: e.setSelection(rpos(), rpos()); break;
                case 7: e.addSelection(Selection(rpos(), rpos())); break;
                case 8: e.insertNewline(); break;
                case 9: { bool lm; std::string c = e.copy(&lm); e.paste(c, lm); break; }
                case 10: e.duplicateLines(rng() % 2 ? Direction::Forward : Direction::Backward); break;
                case 11: e.moveLines(rng() % 2 ? Direction::Forward : Direction::Backward); break;
                case 12: e.deleteLines(); break;
                case 13: e.indentLines(2); break;
                case 14: e.unindentLines(2); break;
                case 15: { SearchQuery q; q.pattern = "a"; e.replaceAll(q, rt(rng, 1)); break; }
                case 16: { bool lm; e.cut(&lm); break; }
                case 17: e.insertTab(); break;
                case 18: e.setComposition("x", 1); e.commitComposition("y"); break;
            }
            if (e.undoDepth() == depth + 1) {
                const std::string after = e.text();
                e.undo();
                if (e.text() != before) {
                    std::printf("  seed %u step %d op %d: undo gives wrong text\n    before %s\n    after  %s\n    undone %s\n",
                                seed, step, op, th::show(before).c_str(), th::show(after).c_str(), th::show(e.text()).c_str());
                    CHECK(false);
                    return;
                }
                e.redo();
                if (e.text() != after) { std::printf("  seed %u step %d op %d: redo wrong\n", seed, step, op); CHECK(false); return; }
            } else if (e.undoDepth() == depth && e.text() != before) {
                std::printf("  seed %u step %d op %d: text changed without history\n    before %s\n    after  %s\n", seed, step, op,
                            th::show(before).c_str(), th::show(e.text()).c_str());
                CHECK(false);
                return;
            }
        }
    }
}

