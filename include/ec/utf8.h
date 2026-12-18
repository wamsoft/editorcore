// UTF-8 helpers. Invalid bytes decode as one scalar each (U+FFFD semantics,
// but the original byte is kept in the document).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ec::utf8 {

inline constexpr uint32_t kReplacement = 0xFFFD;

inline bool isContinuation(unsigned char c) { return (c & 0xC0) == 0x80; }

/// Decode the scalar starting at s[pos]. `len` receives its byte length (>= 1).
uint32_t decode(std::string_view s, size_t pos, size_t& len);

/// Append the UTF-8 encoding of cp.
void append(std::string& out, uint32_t cp);

/// Start of the scalar that ends right before `pos` (pos must be > 0).
size_t prevStart(std::string_view s, size_t pos);

/// Number of UTF-16 code units needed for s[begin,end).
size_t utf16Length(std::string_view s);

std::u16string toUtf16(std::string_view s);
std::string fromUtf16(std::u16string_view s);

}  // namespace ec::utf8
