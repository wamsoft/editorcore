// Text boundaries: grapheme clusters and words.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ec {

class Document;

/// Supplies boundaries to the editor. Replaceable so that the layout engine's
/// own cluster rules can be used when they must agree with rendering.
class ITextBoundaries {
public:
    virtual ~ITextBoundaries() = default;
    /// Next grapheme boundary strictly after `offset` (or length()).
    virtual size_t nextGrapheme(const Document& doc, size_t offset) const = 0;
    /// Previous grapheme boundary strictly before `offset` (or 0).
    virtual size_t prevGrapheme(const Document& doc, size_t offset) const = 0;
    /// End of the next word (skips leading separators).
    virtual size_t nextWord(const Document& doc, size_t offset) const = 0;
    /// Start of the previous word (skips trailing separators).
    virtual size_t prevWord(const Document& doc, size_t offset) const = 0;
    virtual bool isGraphemeBoundary(const Document& doc, size_t offset) const = 0;
};

/// Default: UAX #29 extended grapheme clusters (Unicode 17.0, incl. GB9c),
/// simple script-aware word classes.
class UnicodeBoundaries : public ITextBoundaries {
public:
    size_t nextGrapheme(const Document& doc, size_t offset) const override;
    size_t prevGrapheme(const Document& doc, size_t offset) const override;
    size_t nextWord(const Document& doc, size_t offset) const override;
    size_t prevWord(const Document& doc, size_t offset) const override;
    bool isGraphemeBoundary(const Document& doc, size_t offset) const override;
};

namespace unicode {

enum GraphemeBreak : uint8_t {
    GB_Other, GB_CR, GB_LF, GB_Control, GB_Extend, GB_ZWJ, GB_RI, GB_Prepend,
    GB_SpacingMark, GB_L, GB_V, GB_T, GB_LV, GB_LVT
};
enum : uint8_t { F_ExtPict = 1, F_InCBConsonant = 2, F_InCBExtend = 4, F_InCBLinker = 8 };

struct GraphemeProps {
    GraphemeBreak gbp = GB_Other;
    uint8_t flags = 0;
};
GraphemeProps graphemeProps(uint32_t cp);

/// Incremental UAX #29 segmenter over a sequence of code points.
class GraphemeBreaker {
public:
    /// Feed the next code point; returns true if there is a boundary before it.
    /// The first code point always returns true (GB1).
    bool feed(uint32_t cp);
    void reset() { *this = GraphemeBreaker(); }

private:
    bool started_ = false;
    GraphemeProps prev_{};
    int riCount_ = 0;          // consecutive RI before current position
    bool emojiSeq_ = false;    // ExtPict Extend* seen (for GB11)
    bool emojiZwj_ = false;    // ... followed by ZWJ
    int incb_ = 0;             // GB9c state: 0 none, 1 consonant [extend]*, 2 consonant ... linker ...
};

/// Coarse word class used for word movement and whole-word search.
enum class WordClass : uint8_t { Space, Newline, Punct, Alnum, Hiragana, Katakana, Han, Hangul, OtherLetter };
WordClass wordClass(uint32_t cp);
/// Letters/digits of any script (not space, newline or punctuation).
bool isWordishClass(WordClass c);

}  // namespace unicode
}  // namespace ec
