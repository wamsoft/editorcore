# editorcore

A GUI-independent C++17 text editing core: a document, multiple selections, editing commands, undo/redo, search, clipboard semantics and IME composition state. It does no drawing, font handling or event-loop work. A host (an SDL3 app, kzpocket-app, …) owns layout and input, and drives the core through the API below.

The text buffer (a piece table) is taken from [kenjinote/miu](https://github.com/kenjinote/miu) (MIT). The rest is written for editorcore, using miu as a reference. [`NOTICE.md`](NOTICE.md) says exactly what comes from where. editorcore is not part of miu and is not endorsed by its author.

It is the editing core of [kakupad](https://github.com/wamsoft/kakupad).

## Use it

```cmake
include(FetchContent)
FetchContent_Declare(editorcore GIT_REPOSITORY https://github.com/wamsoft/editorcore.git GIT_TAG <commit>)
FetchContent_MakeAvailable(editorcore)
target_link_libraries(myapp PRIVATE editorcore::editorcore)
```

or `cmake --install` it and use `find_package(editorcore CONFIG REQUIRED)`. C++17, no dependencies.

## Build and test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release
```

On Windows, `build.ps1` does the same with the Visual Studio toolchain:

```powershell
pwsh -File build.ps1                 # Release build + all tests
pwsh -File build.ps1 -Filter editor  # only test cases whose name contains "editor"
pwsh -File build.ps1 -Config Debug
```

`build.ps1` finds Visual Studio with vswhere and uses its bundled CMake and Ninja. It sets `VSLANG=1033` so that cl's `/showIncludes` output matches the prefix Ninja expects. Without that, on a Japanese system header dependencies are silently not tracked: edited headers then do not trigger recompiles and you get ODR crashes.

There are no external dependencies. The Unicode data (17.0) lives in `tools/ucd/`, and `tools/gen_grapheme.py` regenerates `src/grapheme_data.inc` from it.

## Concepts

| Concept | Rule |
|---|---|
| Position | UTF-8 **byte offset** into the document, always on a scalar boundary (`Document::clampToCodePoint`). Invalid UTF-8 bytes count as one scalar each and are kept as they are. |
| Caret stops | Extended grapheme clusters (UAX #29, Unicode 17.0, including GB9c Indic conjuncts and emoji ZWJ sequences). This is pluggable via `ITextBoundaries`. |
| Lines | Split on LF, CRLF and lone CR. `lineText()` excludes the break. The newline style is detected on load and used for inserted newlines. |
| Selection | `anchor` + `head` + `affinity` + `preferredX` (NaN = none, set by the host for vertical moves). Selections are kept sorted and non-overlapping; touching or overlapping ones merge, and the primary one is tracked. |
| Undo | One command = one undo step. `beginTransaction`/`endTransaction` group commands. Plain typing coalesces until whitespace→word, a caret move, a different command or the save point. Undo restores text and selections. |
| IME | `setComposition` / `commitComposition` / `cancelComposition`. The preedit never enters the document or the history; the host displays it (see `Composition`). Starting a composition first deletes selected text (as its own undo step). |
| Change notification | `TextChange{offset, removedLength, insertedLength, firstLine, removedLines, insertedLines, origin, version}`. Old lines `[firstLine, firstLine+removedLines]` became new lines `[firstLine, firstLine+insertedLines]`. A per-line layout cache applies this mapping and re-lays out only those lines (tested in `change_notifications_keep_line_cache_in_sync`). |

## API sketch

```cpp
#include "ec/editor.h"

ec::Editor ed;                       // default boundaries: UnicodeBoundaries
ed.setText(fileContents);
ed.addChangeListener([&](const std::vector<ec::TextChange>& chs) { /* invalidate lines */ });

ed.insertText("abc");                // typing / paste of plain text, at every caret
ed.moveLogical(ec::MoveUnit::Word, ec::Direction::Backward, /*extend*/ true);
ed.deleteBackward();                 // grapheme; DeleteUnit::Word / LineStart / LineEnd
ed.addCursorsOnLines(+1);            // column-style multi-cursor
ed.selectNextOccurrence();           // Ctrl+D
ed.undo();

// layout-dependent moves are computed by the host and applied here
ed.moveHeads([&](const ec::Selection& s) { return ec::TextPosition{layout.below(s.head, s.preferredX)}; },
             /*extend*/ false, /*keepPreferredX*/ true);

// IME
ed.setComposition("にほんご", /*caret bytes*/ 12);
ed.commitComposition("日本語");
```

Line commands: `indentLines` (spaces, or one tab per level), `unindentLines`, `deleteLines`, `duplicateLines`, `moveLines`. Search: `findAll`, `find`, `findNext`, `replaceAll`. Matches use plain text or `std::regex` (ECMAScript), with case and whole-word options; a match that would split a grapheme cluster is rejected. Clipboard: `copy`/`cut`/`paste`. Copying with an empty selection copies the whole line ("line mode"). Pasting N lines into N carets puts one line at each caret.

## Files

| Path | Contents |
|---|---|
| `include/ec/types.h` | positions, selections, `TextChange` |
| `include/ec/utf8.h`, `src/utf8.cpp` | decode/encode, UTF-16 length/conversion |
| `include/ec/document.h`, `src/document.cpp` | piece table + incremental line index (lazy suffix shift) |
| `include/ec/boundaries.h`, `src/boundaries.cpp` | UAX #29 grapheme segmenter, simple word classes |
| `include/ec/editor.h`, `src/editor.cpp` | selections, commands, history, search, IME state |
| `src/piece_table.h` | miu's `PieceTable` (MIT), copied into `ec::detail` (see `NOTICE.md`) |
| `tests/` | 37 cases: Unicode conformance (766 official cases), behaviour, random editing against a reference model, exact undo/redo after every operation, performance smoke |

## Performance (Release, 6.3 MB / 200,001 lines)

| Operation | Time |
|---|---|
| load | 10 ms |
| 20,000 sequential typing inserts | 0.19 s (≈9 µs each) |
| 20,000 inserts at random positions | 0.77 s (piece table alone: 0.20 s) |
| replace all, 600,000 matches | 0.49 s; undo 12 ms |
| 10 keystrokes with 10,000 carets | 0.23 s |

Bulk edits (more than 32 ranges) are folded into a single replacement of the covering span. This keeps them linear in size, but the undo record then holds the whole span.

## Known limits

- The buffer is a flat piece vector (miu's design). Random-position edits are O(pieces), which shows up after tens of thousands of scattered edits. Replacing it with a balanced piece tree would be invisible to the public API.
- Word boundaries use a simple character-class model, not UAX #29 word rules or dictionary segmentation for CJK and Thai.
- Visual (BiDi) caret movement, wrapping-aware Home/End and up/down belong to the host's layout. The core gives `moveHeads` and `preferredX` for these.
- Regex search uses `std::regex`: it is slow on large documents, works on UTF-8 bytes (`.` matches a byte), and backtracks, so patterns like `(a+)+$` can run for a very long time. `^` and `$` match at the start and end of the document, not of each line. Case-insensitive search folds ASCII only.
- Not thread-safe: a `Document` updates internal caches even in `const` reads, so one document (and its `Editor`) must be used from one thread at a time.
- The whole document is kept in memory, and the line index costs 8 bytes per line; undo history is not bounded.
- Grapheme boundaries in a line longer than 1 KB are found from the nearest earlier pair of ASCII characters (at most 64 KB back); past that a long run of regional indicators can pair differently.

## License

MIT (see [`LICENSE`](LICENSE)). The piece table is miu's (MIT, [`third_party/miu/LICENSE.txt`](third_party/miu/LICENSE.txt)); the Unicode data is under the Unicode License v3 ([`tools/ucd/LICENSE-unicode.txt`](tools/ucd/LICENSE-unicode.txt)). See [`NOTICE.md`](NOTICE.md).
