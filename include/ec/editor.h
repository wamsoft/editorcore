// Editor: selections, editing commands, history, IME composition, search.
// Knows nothing about pixels, fonts, keys or windows.
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ec/boundaries.h"
#include "ec/document.h"
#include "ec/types.h"

namespace ec {

/// Uncommitted IME text. It never enters the Document or the history.
struct Composition {
    bool active = false;
    std::string text;        ///< UTF-8 preedit string
    size_t caret = 0;        ///< caret inside `text`, in bytes
    size_t selectionLength = 0;  ///< highlighted segment after caret (bytes), if the IME reports one
};

struct SearchQuery {
    std::string pattern;
    bool caseSensitive = true;
    bool wholeWord = false;
    bool regex = false;
};

enum class DeleteUnit : uint8_t { Grapheme, Word, LineStart, LineEnd };

class Editor {
public:
    using ChangeListener = std::function<void(const std::vector<TextChange>&)>;
    using Listener = std::function<void()>;

    explicit Editor(std::shared_ptr<const ITextBoundaries> boundaries = nullptr);

    // ---- document ---------------------------------------------------------
    const Document& document() const { return doc_; }
    std::string text() const { return doc_.text(); }
    /// Load new content; clears history and composition, caret to 0.
    void setText(std::string text);
    const ITextBoundaries& boundaries() const { return *boundaries_; }

    // ---- selections -------------------------------------------------------
    /// Always non-empty, sorted by start, non-overlapping. Last added is primary.
    const std::vector<Selection>& selections() const { return sels_; }
    const Selection& primary() const { return sels_[primary_]; }
    size_t primaryIndex() const { return primary_; }
    void setSelections(std::vector<Selection> sels, size_t primary = SIZE_MAX);
    void setCursor(size_t offset);
    void setSelection(size_t anchor, size_t head);
    void addSelection(Selection s);  ///< becomes primary
    void collapseToPrimary();
    void selectAll();
    void selectWordAt(size_t offset);
    void selectLineAt(size_t offset);
    /// Ctrl+D style: select word under primary caret, or add next occurrence of
    /// the primary selection's text. Returns false if nothing was found.
    bool selectNextOccurrence();
    /// Add a caret on each logical line between primary's line and line+delta
    /// (column taken in grapheme count). Layout-aware vertical cursor adding
    /// should be done by the caller with moveHeads().
    void addCursorsOnLines(int delta);

    // ---- movement ---------------------------------------------------------
    void moveLogical(MoveUnit unit, Direction dir, bool extend);
    /// Apply a layout-computed move: f returns the new head for each selection.
    /// Used for visual left/right, up/down, Home/End on visual lines.
    void moveHeads(const std::function<TextPosition(const Selection&)>& f, bool extend,
                   bool keepPreferredX = false);
    void setPreferredX(size_t index, float x);

    // ---- editing ----------------------------------------------------------
    void insertText(std::string_view utf8);   ///< typing / paste of plain text
    void insertNewline(bool autoIndent = true);
    void insertTab(bool useSpaces = true, int width = 4);
    void deleteBackward(DeleteUnit unit = DeleteUnit::Grapheme);
    void deleteForward(DeleteUnit unit = DeleteUnit::Grapheme);
    /// Replace an arbitrary range (programmatic edit, keeps selections mapped).
    void replaceRange(Range r, std::string_view utf8);
    /// Indent each selected line by one level: `width` spaces, or one tab when useTabs.
    void indentLines(int width = 4, bool useTabs = false);
    void unindentLines(int width = 4);
    void deleteLines();
    void duplicateLines(Direction dir = Direction::Forward);
    void moveLines(Direction dir);

    void beginTransaction();
    void endTransaction();
    /// Stop merging the next typing into the previous undo step.
    void breakUndoCoalescing() { coalesceOpen_ = false; }

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    bool undo();
    bool redo();
    size_t undoDepth() const { return undo_.size(); }
    bool isModified() const { return (long long)undo_.size() != savePoint_; }
    void markSaved() { savePoint_ = (long long)undo_.size(); }

    // ---- clipboard helpers (text only; the host talks to the OS) ----------
    /// Text to put on the clipboard. If every selection is empty, copies the
    /// whole lines and sets *lineMode.
    std::string copy(bool* lineMode = nullptr) const;
    std::string cut(bool* lineMode = nullptr);
    /// lineMode: the text was copied as whole lines (pasted above the caret line).
    /// If the text has as many lines as there are selections, one line goes to each.
    void paste(std::string_view text, bool lineMode = false);

    // ---- IME --------------------------------------------------------------
    /// Start/update preedit. Deletes non-empty selections first (as one edit).
    void setComposition(std::string_view text, size_t caretBytes, size_t selLen = 0);
    /// Commit: inserts `text` at all carets (one undoable typing step).
    void commitComposition(std::string_view text);
    void cancelComposition();
    const Composition& composition() const { return comp_; }

    // ---- search -----------------------------------------------------------
    // With q.regex, every search function below (and replaceAll / expandReplacement) throws
    // std::regex_error for an invalid pattern. std::regex backtracks: patterns such as (a+)+$
    // can take very long on large documents, so a host may want to bound what it searches.
    std::vector<Range> findAll(const SearchQuery& q) const;
    std::optional<Range> find(const SearchQuery& q, size_t from, Direction dir, bool wrap = true) const;
    /// Select the next match after the primary selection. Returns false if none.
    bool findNext(const SearchQuery& q, Direction dir = Direction::Forward);
    /// Replace all matches in one undo step. `replacement` may use $1.. when regex.
    size_t replaceAll(const SearchQuery& q, std::string_view replacement);
    /// The text replaceAll would put at `match` (a range findAll returned): $1.. expanded when regex.
    std::string expandReplacement(const SearchQuery& q, Range match, std::string_view replacement) const;

    // ---- notifications ----------------------------------------------------
    void addChangeListener(ChangeListener l) { changeListeners_.push_back(std::move(l)); }
    void addSelectionListener(Listener l) { selectionListeners_.push_back(std::move(l)); }
    void addCompositionListener(Listener l) { compositionListeners_.push_back(std::move(l)); }

    // ---- options ------------------------------------------------------------
    struct Options {
        bool coalesceTyping = true;
        bool autoIndent = true;
    };
    Options& options() { return opts_; }

private:
    struct Op {
        size_t offset;
        std::string removed;
        std::string inserted;
    };
    enum class Kind : uint8_t { Other, Typing, DeleteBack, DeleteFwd };
    struct Batch {
        std::vector<Op> ops;
        std::vector<Selection> before, after;
        size_t primaryBefore = 0, primaryAfter = 0;
        Kind kind = Kind::Other;
    };

    // primitive edit inside a transaction; maps selections, records op, emits change
    void rawReplace(size_t offset, size_t removeLen, std::string_view insert);
    void openBatch(Kind kind);
    void closeBatch();
    void emitChanges();
    void notifySelection();
    void normalizeSelections();
    void endCompositionSilently();
    /// Replace each selection's range with text produced by f(index).
    void replaceSelections(const std::function<std::string(size_t)>& f, Kind kind);
    void deleteRanges(std::vector<Selection> ranges, Kind kind);
    void applyEdits(const std::vector<std::pair<Range, std::string>>& sortedEdits);
    std::vector<size_t> selectedLines() const;  // unique sorted line indices touched by selections
    size_t mapOffset(size_t pos, size_t offset, size_t removeLen, size_t insertLen, bool stickRight) const;
    std::vector<Range> rawFind(const SearchQuery& q) const;

    Document doc_;
    std::shared_ptr<const ITextBoundaries> boundaries_;
    std::vector<Selection> sels_{Selection{}};
    size_t primary_ = 0;
    Composition comp_;
    Options opts_;

    std::vector<Batch> undo_, redo_;
    long long savePoint_ = 0;
    int txDepth_ = 0;
    std::optional<Batch> current_;
    bool coalesceOpen_ = false;
    std::vector<TextChange> pending_;
    ChangeOrigin origin_ = ChangeOrigin::User;

    std::vector<ChangeListener> changeListeners_;
    std::vector<Listener> selectionListeners_;
    std::vector<Listener> compositionListeners_;
};

}  // namespace ec
