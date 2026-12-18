# Provenance and third-party notices

## miu

editorcore started from a study of [kenjinote/miu](https://github.com/kenjinote/miu), a text editor by kenjinote.
miu is MIT licensed: Copyright (c) 2025 kenjinote (hack.jp). The full licence is in
[`third_party/miu/LICENSE.txt`](third_party/miu/LICENSE.txt).

What comes from miu, and how:

| editorcore | From miu | Changes |
|---|---|---|
| `src/piece_table.h` (`ec::detail::PieceTable`, the text buffer) | `include/MiuCore.h`, lines 431–698, at commit [`e94b1e3`](https://github.com/kenjinote/miu/blob/e94b1e3d9256cf0d851e5795db8830df0531ba6b/include/MiuCore.h) | moved into the `ec::detail` namespace; no functional changes |

Everything else (the document and its line index, selections, editing commands, undo/redo, search, clipboard
rules, IME composition state, grapheme segmentation and the tests) was written for editorcore. miu's editor was
read as a reference for what an editor needs (for example multiple carets, undo batches with a save point, the
line commands, select next occurrence and replace all), but no other code was copied from it.

editorcore is not part of miu and is not endorsed by its author.

## Unicode Character Database

`tools/ucd/` holds data files from the Unicode Character Database 17.0.0, and `src/grapheme_data.inc` is generated
from them by `tools/gen_grapheme.py`. Copyright (c) Unicode, Inc. Unicode License v3:
[`tools/ucd/LICENSE-unicode.txt`](tools/ucd/LICENSE-unicode.txt).
