// Document: UTF-8 text in a piece table plus a line index.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ec/types.h"

namespace ec {

namespace detail { struct PieceTable; }

enum class NewlineStyle : uint8_t { LF, CRLF, CR };

/// Text storage. Line breaks are LF, CRLF or lone CR (all three are honoured
/// when indexing lines, whatever newlineStyle() says).
class Document {
public:
    Document();
    explicit Document(std::string text);
    ~Document();
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) noexcept;
    Document& operator=(Document&&) noexcept;

    /// Replace the whole content. Resets version to 0. Detects newline style.
    void reset(std::string text);

    size_t length() const;
    bool empty() const { return length() == 0; }
    std::string text() const;
    std::string text(size_t offset, size_t count) const;
    std::string text(Range r) const { return text(r.start, r.length()); }
    /// Byte at offset (0 if out of range).
    char byteAt(size_t offset) const;
    /// Decode the scalar at offset.
    uint32_t codePointAt(size_t offset, size_t* len = nullptr) const;
    /// Start of the scalar before offset (offset > 0).
    size_t prevCodePointStart(size_t offset) const;
    /// Snap an arbitrary byte offset back to a scalar boundary.
    size_t clampToCodePoint(size_t offset) const;

    // ---- lines -------------------------------------------------------------
    size_t lineCount() const { return lineStarts_.size(); }
    size_t lineStart(size_t line) const {
        return line >= pendFrom_ ? (size_t)((ptrdiff_t)lineStarts_[line] + pendDelta_) : lineStarts_[line];
    }
    /// End of line content (before its line break).
    size_t lineEnd(size_t line) const;
    /// Start of next line, or length() for the last line.
    size_t lineEndWithBreak(size_t line) const;
    size_t lineOf(size_t offset) const;
    std::string lineText(size_t line) const;

    NewlineStyle newlineStyle() const { return newline_; }
    void setNewlineStyle(NewlineStyle s) { newline_ = s; }
    std::string_view newlineString() const;

    uint64_t version() const { return version_; }

    /// Replace [offset, offset+removeLength) with `insert`. Offsets are clamped.
    /// Returns the change record (version and origin are filled by the caller
    /// if needed; version is already bumped here).
    TextChange replace(size_t offset, size_t removeLength, std::string_view insert,
                       ChangeOrigin origin = ChangeOrigin::Programmatic);

    /// Full rebuild of the line index (for tests / validation).
    std::vector<size_t> computeLineStartsSlow() const;
    /// Materialized copy of the line index (for tests / validation).
    std::vector<size_t> lineStarts() const;

private:
    std::unique_ptr<std::string> original_;  // owns the bytes the piece table points into
    std::unique_ptr<detail::PieceTable> pt_;
    // Line start offsets. Entries at index >= pendFrom_ are stored without the
    // pending shift pendDelta_ (applied on read). An edit moves the pending
    // boundary to the edit point, touching only the entries in between, so
    // sequential typing does not shift the whole array.
    std::vector<size_t> lineStarts_{0};
    size_t pendFrom_ = SIZE_MAX;
    ptrdiff_t pendDelta_ = 0;
    NewlineStyle newline_ = NewlineStyle::LF;
    uint64_t version_ = 0;
};

size_t countLineBreaks(std::string_view s);

}  // namespace ec
