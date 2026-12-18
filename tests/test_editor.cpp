#include "ec/editor.h"
#include "harness.h"

using namespace ec;

namespace {
std::string withCarets(const Editor& e) {
    // render the text with | for carets and [ ] for selections, for readable asserts
    std::string t = e.text(), out;
    for (size_t i = 0; i <= t.size(); ++i) {
        for (const auto& s : e.selections()) {
            if (s.empty() && s.head == i) out += '|';
            else if (!s.empty() && s.start() == i) out += '[';
        }
        for (const auto& s : e.selections())
            if (!s.empty() && s.end() == i) out += ']';
        if (i < t.size()) out += t[i];
    }
    return out;
}
}  // namespace

TEST(editor_typing_and_undo_coalescing) {
    Editor e;
    for (char c : std::string("hello world")) e.insertText(std::string(1, c));
    CHECK_EQ(e.text(), std::string("hello world"));
    // "hello " and "world" are separate steps (break at space -> letter)
    CHECK_EQ(e.undoDepth(), (size_t)2);
    e.undo();
    CHECK_EQ(e.text(), std::string("hello "));
    e.undo();
    CHECK_EQ(e.text(), std::string(""));
    e.redo();
    e.redo();
    CHECK_EQ(e.text(), std::string("hello world"));
    CHECK_EQ(withCarets(e), std::string("hello world|"));
}

TEST(editor_coalescing_breaks_on_move) {
    Editor e;
    e.insertText("a");
    e.insertText("b");
    e.moveLogical(MoveUnit::Grapheme, Direction::Backward, false);
    e.insertText("c");
    CHECK_EQ(e.text(), std::string("acb"));
    CHECK_EQ(e.undoDepth(), (size_t)2);
}

TEST(editor_backspace_graphemes) {
    Editor e;
    e.setText("x\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9" "e\xCC\x81\r\n");  // x 👨‍👩 é CRLF
    e.moveLogical(MoveUnit::Document, Direction::Forward, false);
    e.deleteBackward();
    CHECK_EQ(e.text(), std::string("x\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9" "e\xCC\x81"));
    e.deleteBackward();
    CHECK_EQ(e.text(), std::string("x\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9"));
    e.deleteBackward();
    CHECK_EQ(e.text(), std::string("x"));
    CHECK_EQ(e.undoDepth(), (size_t)1);  // consecutive backspaces coalesce
    e.undo();
    CHECK_EQ(e.text().size(), (size_t)17);
}

TEST(editor_multicursor_insert_and_delete) {
    Editor e;
    e.setText("ab\ncd\nef");
    e.setSelections({Selection(1), Selection(4), Selection(7)});
    e.insertText("X");
    CHECK_EQ(withCarets(e), std::string("aX|b\ncX|d\neX|f"));
    e.deleteBackward();
    CHECK_EQ(withCarets(e), std::string("a|b\nc|d\ne|f"));
    e.deleteForward();
    CHECK_EQ(withCarets(e), std::string("a|\nc|\ne|"));
    e.undo();
    CHECK_EQ(withCarets(e), std::string("a|b\nc|d\ne|f"));
}

TEST(editor_overlapping_deletes_merge) {
    Editor e;
    e.setText("abcdef");
    e.setSelections({Selection(2), Selection(3)});
    e.deleteBackward(DeleteUnit::Word);  // both want to delete back to 0
    CHECK_EQ(withCarets(e), std::string("|def"));
    CHECK_EQ(e.selections().size(), (size_t)1);
}

TEST(editor_selection_replace_and_normalize) {
    Editor e;
    e.setText("hello world");
    e.setSelections({Selection(0, 5), Selection(3, 8)});  // overlapping -> merged
    CHECK_EQ(e.selections().size(), (size_t)1);
    CHECK_EQ(withCarets(e), std::string("[hello wo]rld"));
    e.insertText("X");
    CHECK_EQ(withCarets(e), std::string("X|rld"));
}

TEST(editor_newline_autoindent) {
    Editor e;
    e.setText("    foo");
    e.moveLogical(MoveUnit::Document, Direction::Forward, false);
    e.insertNewline();
    CHECK_EQ(withCarets(e), std::string("    foo\n    |"));
    Editor c;
    c.setText("a\r\nb");
    c.setCursor(1);
    c.insertNewline();
    CHECK_EQ(c.text(), std::string("a\r\n\r\nb"));  // keeps the document's CRLF style
}

TEST(editor_smart_home) {
    Editor e;
    e.setText("  abc");
    e.setCursor(4);
    e.moveLogical(MoveUnit::LineEdge, Direction::Backward, false);
    CHECK_EQ(e.primary().head, (size_t)2);
    e.moveLogical(MoveUnit::LineEdge, Direction::Backward, false);
    CHECK_EQ(e.primary().head, (size_t)0);
    e.moveLogical(MoveUnit::LineEdge, Direction::Forward, true);
    CHECK_EQ(withCarets(e), std::string("[  abc]"));
}

TEST(editor_composition_not_in_history) {
    Editor e;
    e.setText("ab");
    e.setCursor(1);
    int changes = 0;
    e.addChangeListener([&](const std::vector<TextChange>&) { ++changes; });
    e.setComposition("\xE3\x81\x8B", 3);           // か (preedit)
    e.setComposition("\xE3\x81\x8B\xE3\x82\x93", 6);  // かん
    CHECK(e.composition().active);
    CHECK_EQ(e.text(), std::string("ab"));  // preedit never enters the document
    CHECK_EQ(changes, 0);
    e.commitComposition("\xE6\x84\x9F");  // 感
    CHECK(!e.composition().active);
    CHECK_EQ(e.text(), std::string("a\xE6\x84\x9F" "b"));
    CHECK_EQ(changes, 1);
    e.setComposition("x", 1);
    e.cancelComposition();
    CHECK_EQ(e.text(), std::string("a\xE6\x84\x9F" "b"));
    e.undo();
    CHECK_EQ(e.text(), std::string("ab"));
}

TEST(editor_composition_replaces_selection_first) {
    Editor e;
    e.setText("hello");
    e.setSelection(1, 4);
    e.setComposition("x", 1);
    CHECK_EQ(e.text(), std::string("ho"));
    e.commitComposition("y");
    CHECK_EQ(e.text(), std::string("hyo"));
    e.undo();
    e.undo();
    CHECK_EQ(e.text(), std::string("hello"));
}

TEST(editor_clipboard_line_mode) {
    Editor e;
    e.setText("one\ntwo\nthree");
    e.setCursor(5);  // in "two"
    bool lineMode = false;
    std::string clip = e.copy(&lineMode);
    CHECK(lineMode);
    CHECK_EQ(clip, std::string("two\n"));
    e.setCursor(0);
    e.paste(clip, true);  // pasted above "one", caret stays on "one"
    CHECK_EQ(withCarets(e), std::string("two\n|one\ntwo\nthree"));
    e.cut(&lineMode);
    CHECK_EQ(e.text(), std::string("two\ntwo\nthree"));
}

TEST(editor_paste_distributes_lines) {
    Editor e;
    e.setText("a\nb\nc");
    e.setSelections({Selection(1), Selection(3), Selection(5)});
    e.paste("1\n2\n3");
    CHECK_EQ(e.text(), std::string("a1\nb2\nc3"));
}

TEST(editor_line_operations) {
    Editor e;
    e.setText("l1\nl2\nl3");
    e.setCursor(4);  // l2
    e.moveLines(Direction::Backward);
    CHECK_EQ(withCarets(e), std::string("l|2\nl1\nl3"));
    e.moveLines(Direction::Forward);
    e.moveLines(Direction::Forward);
    CHECK_EQ(withCarets(e), std::string("l1\nl3\nl|2"));
    e.duplicateLines(Direction::Forward);
    CHECK_EQ(withCarets(e), std::string("l1\nl3\nl2\nl|2"));
    e.deleteLines();
    CHECK_EQ(e.text(), std::string("l1\nl3\nl2"));
    e.selectAll();
    e.indentLines(2);
    CHECK_EQ(e.text(), std::string("  l1\n  l3\n  l2"));
    e.unindentLines(2);
    CHECK_EQ(e.text(), std::string("l1\nl3\nl2"));
    e.indentLines(4, true);   // one tab per level
    CHECK_EQ(e.text(), std::string("\tl1\n\tl3\n\tl2"));
    e.insertTab(false, 4);    // multi-line selection: indents with a tab too
    CHECK_EQ(e.text(), std::string("\t\tl1\n\t\tl3\n\t\tl2"));
    e.unindentLines(4);
    e.unindentLines(4);
    CHECK_EQ(e.text(), std::string("l1\nl3\nl2"));
    while (e.canUndo()) e.undo();
    CHECK_EQ(e.text(), std::string("l1\nl2\nl3"));
}

TEST(editor_search_and_replace) {
    Editor e;
    e.setText("cafe\xCC\x81 cafe Cafe cafeteria");  // "café" written with a combining accent
    SearchQuery q;
    q.pattern = "cafe";
    // the first "cafe" is inside the grapheme "é": not a match
    CHECK_EQ(e.findAll(q).size(), (size_t)2);
    q.caseSensitive = false;
    CHECK_EQ(e.findAll(q).size(), (size_t)3);
    q.wholeWord = true;
    CHECK_EQ(e.findAll(q).size(), (size_t)2);
    q = SearchQuery{};
    q.pattern = "c(a)fe";
    q.regex = true;
    q.wholeWord = true;
    CHECK_EQ(e.replaceAll(q, "<$1>"), (size_t)1);
    CHECK_EQ(e.text(), std::string("cafe\xCC\x81 <a> Cafe cafeteria"));
    CHECK_EQ(e.undoDepth(), (size_t)1);
}

TEST(editor_select_next_occurrence) {
    Editor e;
    e.setText("foo bar foo baz foo");
    e.setCursor(1);
    CHECK(e.selectNextOccurrence());
    CHECK_EQ(withCarets(e), std::string("[foo] bar foo baz foo"));
    CHECK(e.selectNextOccurrence());
    CHECK(e.selectNextOccurrence());
    CHECK_EQ(e.selections().size(), (size_t)3);
    e.insertText("x");
    CHECK_EQ(e.text(), std::string("x bar x baz x"));
}

TEST(editor_transaction_groups_commands) {
    Editor e;
    e.beginTransaction();
    e.insertText("a");
    e.insertNewline();
    e.insertText("b");
    e.endTransaction();
    CHECK_EQ(e.undoDepth(), (size_t)1);
    e.undo();
    CHECK_EQ(e.text(), std::string(""));
}

TEST(editor_modified_flag) {
    Editor e;
    e.insertText("a");
    e.markSaved();
    CHECK(!e.isModified());
    e.insertText("b");  // must not coalesce into the saved step
    CHECK(e.isModified());
    e.undo();
    CHECK(!e.isModified());
}

TEST(editor_word_movement_and_selection) {
    Editor e;
    e.setText("hello, world");
    e.setCursor(0);
    e.moveLogical(MoveUnit::Word, Direction::Forward, true);
    CHECK_EQ(withCarets(e), std::string("[hello], world"));
    e.selectWordAt(9);
    CHECK_EQ(withCarets(e), std::string("hello, [world]"));
}

TEST(editor_add_cursors_repeats_and_snaps_to_graphemes) {
    Editor e;
    e.setText("abc\ndef\nghi\njkl");
    e.setCursor(1);
    e.addCursorsOnLines(1);
    e.addCursorsOnLines(1);
    CHECK_EQ(e.selections().size(), (size_t)3);
    e.insertText("X");
    CHECK_EQ(e.text(), std::string("aXbc\ndXef\ngXhi\njkl"));
    e.addCursorsOnLines(-1);  // from the primary (last added, line 2) upwards: already there, merges
    CHECK_EQ(e.selections().size(), (size_t)3);
    // a host-supplied offset between the two regional indicators of a flag
    e.setText("a\xF0\x9F\x87\xAF\xF0\x9F\x87\xB5" "b");
    e.setCursor(5);
    CHECK_EQ(e.primary().head, (size_t)1);
    e.setSelection(0, 7);
    CHECK_EQ(e.primary().head, (size_t)1);
}

TEST(editor_regex_replace_sees_context) {
    // lookahead, \b and ^ / $ around the match: the replacement is expanded against the whole text
    Editor e;
    e.setText("foobar foobaz");
    SearchQuery q;
    q.regex = true;
    q.pattern = "(foo)(?=bar)";
    CHECK_EQ(e.replaceAll(q, "<$1>"), (size_t)1);
    CHECK_EQ(e.text(), std::string("<foo>bar foobaz"));
    e.setText("ab ab");
    q.pattern = "(ab)$";
    CHECK_EQ(e.findAll(q).size(), (size_t)1);
    CHECK_EQ(e.expandReplacement(q, e.findAll(q)[0], "[$1]"), std::string("[ab]"));
    CHECK_EQ(e.replaceAll(q, "[$1]"), (size_t)1);
    CHECK_EQ(e.text(), std::string("ab [ab]"));
    q.regex = false;
    CHECK_EQ(e.expandReplacement(q, Range{0, 2}, "$1"), std::string("$1"));
}

TEST(editor_bad_arguments_are_clamped) {
    Editor e;
    e.setText("ab\ncd");
    e.setCursor(1);
    e.insertTab(true, 0);   // width 0: treated as 1, no division by zero
    CHECK_EQ(e.text(), std::string("a b\ncd"));
    e.setCursor(0);
    e.indentLines(-5);      // negative width: one space
    CHECK_EQ(e.text(), std::string(" a b\ncd"));
    e.unindentLines(0);
    CHECK_EQ(e.text(), std::string("a b\ncd"));
    e.setCursor(0);
    e.addCursorsOnLines(2147483647);   // no overflow; stops at the last line
    CHECK_EQ(e.selections().size(), (size_t)2);
    e.addCursorsOnLines(-2147483647 - 1);
    CHECK_EQ(e.selections().size(), (size_t)2);
}
