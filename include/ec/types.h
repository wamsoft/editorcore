// editorcore: headless text editing core. Basic value types.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace ec {

/// Which side of an ambiguous position a caret belongs to.
/// The same byte offset can appear twice on screen (soft-wrap boundary, BiDi
/// level boundary). The layout decides; the core only stores and restores it.
enum class Affinity : uint8_t { Downstream, Upstream };

struct TextPosition {
    size_t offset = 0;  ///< UTF-8 byte offset, always on a scalar-value boundary
    Affinity affinity = Affinity::Downstream;
    friend bool operator==(const TextPosition& a, const TextPosition& b) {
        return a.offset == b.offset && a.affinity == b.affinity;
    }
};

struct Range {
    size_t start = 0;
    size_t end = 0;
    size_t length() const { return end - start; }
    bool empty() const { return start == end; }
    friend bool operator==(const Range& a, const Range& b) { return a.start == b.start && a.end == b.end; }
};

inline constexpr float kNoPreferredX = std::numeric_limits<float>::quiet_NaN();

/// One caret plus its selection. anchor == head means a bare caret.
struct Selection {
    size_t anchor = 0;
    size_t head = 0;
    Affinity affinity = Affinity::Downstream;
    /// Opaque layout value kept across vertical moves (the core never computes it).
    float preferredX = kNoPreferredX;

    Selection() = default;
    Selection(size_t caret) : anchor(caret), head(caret) {}
    Selection(size_t a, size_t h) : anchor(a), head(h) {}

    size_t start() const { return (std::min)(anchor, head); }   // (std::min): safe after <windows.h> without NOMINMAX
    size_t end() const { return (std::max)(anchor, head); }
    bool empty() const { return anchor == head; }
    Range range() const { return {start(), end()}; }
    bool hasPreferredX() const { return !std::isnan(preferredX); }
    friend bool operator==(const Selection& a, const Selection& b) {
        return a.anchor == b.anchor && a.head == b.head && a.affinity == b.affinity;
    }
};

enum class ChangeOrigin : uint8_t { User, Undo, Redo, Programmatic };

/// One primitive replacement, reported after it was applied.
/// Offsets refer to the document *before* this change.
/// Line mapping: old lines [firstLine, firstLine + removedLines] were replaced
/// by new lines [firstLine, firstLine + insertedLines]; every other line is
/// unchanged in content (later ones are renumbered by insertedLines - removedLines).
/// firstLine may be one line before the edited line (CR/LF joining).
struct TextChange {
    uint64_t version = 0;  ///< document version after the change
    size_t offset = 0;
    size_t removedLength = 0;
    size_t insertedLength = 0;
    size_t firstLine = 0;
    size_t removedLines = 0;
    size_t insertedLines = 0;
    ChangeOrigin origin = ChangeOrigin::User;
};

enum class Direction : int8_t { Backward = -1, Forward = 1 };

enum class MoveUnit : uint8_t {
    Grapheme,   ///< one user-perceived character (UAX #29 extended grapheme cluster)
    Word,       ///< to the next/previous word boundary
    LineEdge,   ///< logical line start/end (not visual line)
    Document,   ///< start/end of document
};

}  // namespace ec
