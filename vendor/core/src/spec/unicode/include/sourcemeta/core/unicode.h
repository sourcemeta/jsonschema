#ifndef SOURCEMETA_CORE_UNICODE_H_
#define SOURCEMETA_CORE_UNICODE_H_

#ifndef SOURCEMETA_CORE_UNICODE_EXPORT
#include <sourcemeta/core/unicode_export.h>
#endif

#include <sourcemeta/core/unicode_ucd.h>

#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint8_t, std::uint64_t
#include <cstring>     // std::memcpy
#include <istream>     // std::istream
#include <optional>    // std::optional, std::nullopt
#include <ostream>     // std::ostream
#include <string>      // std::string, std::u32string, std::wstring
#include <string_view> // std::string_view, std::u32string_view,
                       // std::wstring_view
#include <utility>     // std::pair, std::make_pair

/// @defgroup unicode Unicode
/// @brief Unicode encoding utilities.
///
/// This functionality is included as follows:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// ```

namespace sourcemeta::core {

/// @ingroup unicode
/// Encode a single Unicode codepoint as a UTF-8 string. The codepoint must be
/// a valid Unicode scalar value, otherwise the output is unspecified.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::codepoint_to_utf8(0x41) == "A");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto codepoint_to_utf8(const char32_t codepoint) -> std::string;

/// @ingroup unicode
/// Encode a single Unicode codepoint as UTF-8 into an output stream. The
/// codepoint must be a valid Unicode scalar value, otherwise the output is
/// unspecified. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <sstream>
/// #include <cassert>
///
/// std::ostringstream output;
/// sourcemeta::core::codepoint_to_utf8(0x41, output);
/// assert(output.str() == "A");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto codepoint_to_utf8(const char32_t codepoint, std::ostream &output) -> void;

/// @ingroup unicode
/// Encode a single Unicode codepoint as UTF-8, appending to an existing string.
/// The codepoint must be a valid Unicode scalar value, otherwise the output is
/// unspecified. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// std::string output;
/// sourcemeta::core::codepoint_to_utf8(0x41, output);
/// assert(output == "A");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto codepoint_to_utf8(const char32_t codepoint, std::string &output) -> void;

/// @ingroup unicode
/// Decode a UTF-8 byte stream into a sequence of Unicode codepoints (UTF-32).
/// Returns std::nullopt if the input contains invalid UTF-8. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <sstream>
/// #include <cassert>
///
/// std::istringstream input{"A"};
/// const auto result{sourcemeta::core::utf8_to_utf32(input)};
/// assert(result.has_value());
/// assert(result.value() == std::u32string{0x41});
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto utf8_to_utf32(std::istream &input) -> std::optional<std::u32string>;

/// @ingroup unicode
/// Decode a UTF-8 string into a sequence of Unicode codepoints (UTF-32).
/// Returns std::nullopt if the input contains invalid UTF-8. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// const auto result{sourcemeta::core::utf8_to_utf32("A")};
/// assert(result.has_value());
/// assert(result.value() == std::u32string{0x41});
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto utf8_to_utf32(const std::string_view input)
    -> std::optional<std::u32string>;

/// @ingroup unicode
/// Encode a sequence of Unicode codepoints (UTF-32) as a UTF-8 string, the
/// inverse of `utf8_to_utf32`. Every codepoint must be a valid Unicode scalar
/// value (in particular, not a surrogate), otherwise the output is unspecified.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf32_to_utf8(U"A\u00E9") == "A\xC3\xA9");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto utf32_to_utf8(const std::u32string_view input) -> std::string;

/// @ingroup unicode
/// Encode a sequence of codepoints as UTF-8, the lenient counterpart of
/// `utf32_to_utf8`. Unlike that function, surrogate codepoints are permitted
/// and encoded as their three-byte WTF-8 sequence rather than being rejected.
/// Each codepoint must still be within the Unicode codespace (U+0000 to
/// U+10FFFF), otherwise the output is unspecified. Because a surrogate is not a
/// valid scalar value, its encoding is ill-formed UTF-8: it does not round-trip
/// through `utf8_to_utf32` (which rejects surrogates) and is meant for
/// byte-preserving workflows, such as feeding a strict decoder or validator
/// with input that carries lone surrogates. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// // A lone surrogate U+D800 becomes its ill-formed three-byte encoding
/// assert(sourcemeta::core::utf32_to_utf8_lenient(std::u32string{0xD800}) ==
///        "\xED\xA0\x80");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto utf32_to_utf8_lenient(const std::u32string_view input) -> std::string;

/// @ingroup unicode
/// Read a byte sequence as UTF-8, standing in the replacement character U+FFFD
/// for every sequence that is not well-formed. One replacement stands in for a
/// whole maximal subpart, so a sequence cut short yields a single one rather
/// than one per stray byte. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// // The escapes are broken across literals, as a hexadecimal one otherwise
/// // swallows the letter that follows it
/// assert(sourcemeta::core::to_valid_utf8("a\xFF" "b") ==
///        "a\xEF\xBF\xBD" "b");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto to_valid_utf8(const std::string_view input) -> std::string;

/// @ingroup unicode
/// Convert a UTF-8 string into its wide character form without validation.
/// The input must be valid UTF-8, otherwise the result is undefined.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_to_wide("hello") == L"hello");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto utf8_to_wide(const std::string_view input) -> std::wstring;

/// @ingroup unicode
/// Convert a wide string into its UTF-8 form without validation. The input
/// must be valid, otherwise the result is undefined. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::wide_to_utf8(L"hello") == "hello");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto wide_to_utf8(const std::wstring_view input) -> std::string;

/// @ingroup unicode
/// Determine the byte length encoded by a UTF-8 lead byte. Returns 1 for an
/// ASCII byte (%x00-7F), 2 for a 2-byte lead (%xC2-DF), 3 for a 3-byte lead
/// (%xE0-EF), 4 for a 4-byte lead (%xF0-F4), or 0 for any other byte
/// (continuation byte, overlong %xC0/%xC1, or out-of-range %xF5-FF).
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_lead_byte_size(0x41) == 1);
/// assert(sourcemeta::core::utf8_lead_byte_size(0xCE) == 2);
/// assert(sourcemeta::core::utf8_lead_byte_size(0xE4) == 3);
/// assert(sourcemeta::core::utf8_lead_byte_size(0xF0) == 4);
/// assert(sourcemeta::core::utf8_lead_byte_size(0x80) == 0);
/// ```
constexpr auto utf8_lead_byte_size(const unsigned char byte) -> std::uint8_t {
  if (byte < 0x80) {
    return 1;
  }
  if (byte >= 0xC2 && byte <= 0xDF) {
    return 2;
  }
  if (byte >= 0xE0 && byte <= 0xEF) {
    return 3;
  }
  if (byte >= 0xF0 && byte <= 0xF4) {
    return 4;
  }
  return 0;
}

/// @ingroup unicode
/// Check whether the given byte may follow the given lead byte at the given
/// position of a UTF-8 sequence, where position 1 is the byte right after the
/// lead. RFC 3629 Section 4 narrows that first position below the general
/// %x80-BF for four of the leads, so as to exclude the overlong encodings and
/// the surrogate range that the shorter grammar would otherwise admit:
///
///   UTF8-3 = %xE0 %xA0-BF UTF8-tail / %xE1-EC 2( UTF8-tail ) /
///            %xED %x80-9F UTF8-tail / %xEE-EF 2( UTF8-tail )
///   UTF8-4 = %xF0 %x90-BF 2( UTF8-tail ) / %xF1-F3 3( UTF8-tail ) /
///            %xF4 %x80-8F 2( UTF8-tail )
///
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_utf8_tail(0xE2, 1, 0x82));
/// // A surrogate lead admits no byte above %x9F
/// assert(!sourcemeta::core::is_utf8_tail(0xED, 1, 0xA0));
/// ```
constexpr auto is_utf8_tail(const unsigned char lead,
                            const std::size_t position,
                            const unsigned char byte) -> bool {
  const unsigned char lower{static_cast<unsigned char>(
      position > 1 ? 0x80
                   : (lead == 0xE0 ? 0xA0 : (lead == 0xF0 ? 0x90 : 0x80)))};
  const unsigned char upper{static_cast<unsigned char>(
      position > 1 ? 0xBF
                   : (lead == 0xED ? 0x9F : (lead == 0xF4 ? 0x8F : 0xBF)))};
  return byte >= lower && byte <= upper;
}

/// @ingroup unicode
/// Determine the byte length of the well-formed UTF-8 sequence that the given
/// input begins with, or 0 when it does not begin with one. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_sequence_size("A") == 1);
/// assert(sourcemeta::core::utf8_sequence_size("\xC3\xA9") == 2);
/// // A surrogate is not a scalar value, so it is not well-formed
/// assert(sourcemeta::core::utf8_sequence_size("\xED\xA0\x80") == 0);
/// ```
constexpr auto utf8_sequence_size(const std::string_view input) -> std::size_t {
  if (input.empty()) {
    return 0;
  }

  const auto lead{static_cast<unsigned char>(input.front())};
  const std::size_t size{utf8_lead_byte_size(lead)};
  if (size == 0 || input.size() < size) {
    return 0;
  }

  for (std::size_t index{1}; index < size; index += 1) {
    if (!is_utf8_tail(lead, index, static_cast<unsigned char>(input[index]))) {
      return 0;
    }
  }

  return size;
}

/// @ingroup unicode
/// Check whether the given input consists entirely of well-formed UTF-8
/// sequences per RFC 3629 Section 4, without allocating. ASCII runs are
/// skipped eight bytes at a time. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_valid_utf8("caf\xC3\xA9"));
/// assert(!sourcemeta::core::is_valid_utf8("a\xFF"));
/// ```
inline auto is_valid_utf8(const std::string_view input) noexcept -> bool {
  constexpr std::uint64_t HIGH_BITS{0x8080808080808080ULL};
  const auto size{input.size()};
  std::size_t position{0};
  while (position < size) {
    // Comparing what is left rather than the position past the word keeps the
    // sum of a position and a word from wrapping around
    if (size - position >= 8) {
      std::uint64_t word{0};
      std::memcpy(&word, input.data() + position, 8);
      if ((word & HIGH_BITS) == 0) {
        position += 8;
        continue;
      }
    }

    if (static_cast<unsigned char>(input[position]) < 0x80) {
      position += 1;
      continue;
    }

    const auto length{utf8_sequence_size(input.substr(position))};
    if (length == 0) {
      return false;
    }

    position += length;
  }

  return true;
}

/// @ingroup unicode
/// Check whether the given byte is a UTF-8 continuation byte (%x80-BF per
/// RFC 3629 Section 4). For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_utf8_continuation(0x80));
/// assert(sourcemeta::core::is_utf8_continuation(0xBF));
/// assert(!sourcemeta::core::is_utf8_continuation(0x7F));
/// assert(!sourcemeta::core::is_utf8_continuation(0xC0));
/// ```
constexpr auto is_utf8_continuation(const unsigned char byte) -> bool {
  return byte >= 0x80 && byte <= 0xBF;
}

/// @ingroup unicode
/// Count the number of Unicode code points in a UTF-8 string, assuming the
/// input is well-formed. Each code point begins at a byte that is not a
/// continuation byte (%x80-BF per RFC 3629 Section 4). For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_codepoint_count("abc") == 3);
/// assert(sourcemeta::core::utf8_codepoint_count("caf\xc3\xa9") == 4);
/// ```
constexpr auto utf8_codepoint_count(const std::string_view input)
    -> std::size_t {
  std::size_t count{0};
  for (const auto byte : input) {
    if (!is_utf8_continuation(static_cast<unsigned char>(byte))) {
      count += 1;
    }
  }

  return count;
}

/// @ingroup unicode
/// Check whether the number of Unicode code points in a well-formed UTF-8
/// string is within an inclusive range, without necessarily scanning the whole
/// string. Because a code point occupies between one and four bytes, the byte
/// length bounds the code point count, so the extreme cases are decided in
/// constant time and the fallback scan stops as soon as the range is exceeded.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_codepoint_within("abc", 1, 5));
/// assert(!sourcemeta::core::utf8_codepoint_within("abc", 4, 5));
/// ```
constexpr auto utf8_codepoint_within(const std::string_view input,
                                     const std::size_t minimum,
                                     const std::size_t maximum) -> bool {
  const auto bytes{input.size()};

  // A code point is at least one byte, so the count never exceeds the byte
  // length: fewer bytes than the minimum cannot reach it
  if (bytes < minimum) {
    return false;
  }

  // A code point is at most four bytes, so the count is at least the byte
  // length divided by four (rounded up): too many bytes cannot fit the maximum
  const auto lower_bound{(bytes + 3) / 4};
  if (lower_bound > maximum) {
    return false;
  }

  // If the byte length already satisfies the maximum and the rounded-up lower
  // bound already satisfies the minimum, the count must be in range
  if (bytes <= maximum && lower_bound >= minimum) {
    return true;
  }

  // Otherwise count, stopping as soon as the maximum is exceeded. Reaching here
  // implies the byte length is at most four times the maximum, so this is
  // bounded regardless of how long the input is
  std::size_t count{0};
  for (const auto byte : input) {
    if (!is_utf8_continuation(static_cast<unsigned char>(byte))) {
      count += 1;
      if (count > maximum) {
        return false;
      }
    }
  }

  return count >= minimum;
}

/// @ingroup unicode
/// Check whether the given codepoint is in the UTF-16 surrogate range
/// (U+D800 to U+DFFF), which is forbidden in scalar Unicode text.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_surrogate(0xD800));
/// assert(sourcemeta::core::is_surrogate(0xDFFF));
/// assert(!sourcemeta::core::is_surrogate(0xD7FF));
/// assert(!sourcemeta::core::is_surrogate(0xE000));
/// ```
constexpr auto is_surrogate(const char32_t codepoint) -> bool {
  return codepoint >= 0xD800 && codepoint <= 0xDFFF;
}

/// @ingroup unicode
/// Check whether the given value is a valid Unicode codepoint: in the range
/// U+0000 to U+10FFFF, excluding the UTF-16 surrogate range (U+D800 to
/// U+DFFF). For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_valid_codepoint(0x0000));
/// assert(sourcemeta::core::is_valid_codepoint(0x10FFFF));
/// assert(!sourcemeta::core::is_valid_codepoint(0xD800));
/// assert(!sourcemeta::core::is_valid_codepoint(0x110000));
/// ```
constexpr auto is_valid_codepoint(const char32_t codepoint) -> bool {
  return codepoint <= 0x10FFFF && !is_surrogate(codepoint);
}

/// @ingroup unicode
/// Check whether the given codepoint matches the `ucschar` production of
/// RFC 3987 Section 2.2, the set of non-ASCII characters that an IRI may
/// carry in components other than the scheme, host, and percent-encoded
/// octets. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_ucschar(0x00A0));
/// assert(sourcemeta::core::is_ucschar(0x4E2D));
/// assert(!sourcemeta::core::is_ucschar(0x0041));
/// assert(!sourcemeta::core::is_ucschar(0xE000));
/// ```
constexpr auto is_ucschar(const char32_t codepoint) -> bool {
  if (codepoint >= 0xA0 && codepoint <= 0xD7FF) {
    return true;
  }
  if (codepoint >= 0xF900 && codepoint <= 0xFDCF) {
    return true;
  }
  if (codepoint >= 0xFDF0 && codepoint <= 0xFFEF) {
    return true;
  }
  // Supplementary planes 1 through 14. Each plane allows 0..FFFD;
  // FFFE and FFFF are noncharacters. Plane 14 starts at offset 0x1000
  // rather than 0x0000.
  if (codepoint < 0x10000 || codepoint > 0xEFFFD) {
    return false;
  }
  if (codepoint >= 0xE0000 && codepoint < 0xE1000) {
    return false;
  }
  return (codepoint & 0xFFFFU) <= 0xFFFDU;
}

/// @ingroup unicode
/// Check whether the given codepoint matches the `iprivate` production of
/// RFC 3987 Section 2.2, the set of private-use characters that an IRI
/// may carry in the query component. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_iprivate(0xE000));
/// assert(sourcemeta::core::is_iprivate(0xF0000));
/// assert(!sourcemeta::core::is_iprivate(0x0041));
/// assert(!sourcemeta::core::is_iprivate(0xF8FF + 1));
/// ```
constexpr auto is_iprivate(const char32_t codepoint) -> bool {
  if (codepoint >= 0xE000 && codepoint <= 0xF8FF) {
    return true;
  }
  if (codepoint >= 0xF0000 && codepoint <= 0xFFFFD) {
    return true;
  }
  if (codepoint >= 0x100000 && codepoint <= 0x10FFFD) {
    return true;
  }
  return false;
}

/// @ingroup unicode
/// Determine the number of UTF-8 bytes that a codepoint encodes to per
/// RFC 3629: 1 byte for U+0000-U+007F, 2 bytes for U+0080-U+07FF, 3 bytes
/// for U+0800-U+FFFF, and 4 bytes for U+10000 and above. The caller is
/// responsible for ensuring the codepoint is in range. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_codepoint_byte_count(0x0041) == 1);
/// assert(sourcemeta::core::utf8_codepoint_byte_count(0x00E9) == 2);
/// assert(sourcemeta::core::utf8_codepoint_byte_count(0x4E2D) == 3);
/// assert(sourcemeta::core::utf8_codepoint_byte_count(0x1F600) == 4);
/// ```
constexpr auto utf8_codepoint_byte_count(const char32_t codepoint)
    -> std::uint8_t {
  if (codepoint < 0x80) {
    return 1;
  }
  if (codepoint < 0x800) {
    return 2;
  }
  if (codepoint < 0x10000) {
    return 3;
  }
  return 4;
}

/// @ingroup unicode
/// Return the canonical combining class of a Unicode codepoint. See
/// https://www.unicode.org/reports/tr44/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::combining_class(U'\u094D') == 9);
/// assert(sourcemeta::core::combining_class(U'\u0301') == 230);
/// assert(sourcemeta::core::combining_class(U'A') == 0);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto combining_class(const char32_t codepoint) noexcept -> std::uint8_t;

/// @ingroup unicode
/// Return the joining type of a Unicode codepoint. See
/// https://www.unicode.org/reports/tr44/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::joining_type(U'\u0628') ==
///        sourcemeta::core::JoiningType::DualJoining);
/// assert(sourcemeta::core::joining_type(U'\u200D') ==
///        sourcemeta::core::JoiningType::JoinCausing);
/// assert(sourcemeta::core::joining_type(U'A') ==
///        sourcemeta::core::JoiningType::NonJoining);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto joining_type(const char32_t codepoint) noexcept -> JoiningType;

/// @ingroup unicode
/// Return the bidirectional class of a Unicode codepoint. See
/// https://www.unicode.org/reports/tr44/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::bidi_class(U'A') ==
///        sourcemeta::core::BidiClass::LeftToRight);
/// assert(sourcemeta::core::bidi_class(U'\u05D0') ==
///        sourcemeta::core::BidiClass::RightToLeft);
/// assert(sourcemeta::core::bidi_class(U'\u0627') ==
///        sourcemeta::core::BidiClass::ArabicLetter);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto bidi_class(const char32_t codepoint) noexcept -> BidiClass;

/// @ingroup unicode
/// Return the script of a Unicode codepoint. See
/// https://www.unicode.org/reports/tr24/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::script(U'A') ==
///        sourcemeta::core::UnicodeScript::Latin);
/// assert(sourcemeta::core::script(U'\u0391') ==
///        sourcemeta::core::UnicodeScript::Greek);
/// assert(sourcemeta::core::script(U'\u05D0') ==
///        sourcemeta::core::UnicodeScript::Hebrew);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto script(const char32_t codepoint) noexcept -> UnicodeScript;

/// @ingroup unicode
/// Return the general category of a Unicode codepoint. Codepoints beyond
/// U+10FFFF are reported as unassigned. See
/// https://www.unicode.org/reports/tr44/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::general_category(U'A') ==
///        sourcemeta::core::GeneralCategory::UppercaseLetter);
/// assert(sourcemeta::core::general_category(U'\u0301') ==
///        sourcemeta::core::GeneralCategory::NonspacingMark);
/// assert(sourcemeta::core::general_category(U' ') ==
///        sourcemeta::core::GeneralCategory::SpaceSeparator);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto general_category(const char32_t codepoint) noexcept -> GeneralCategory;

/// @ingroup unicode
/// Return whether a Unicode codepoint is a combining mark, in the sense
/// of UAX #44 general category Mn (Nonspacing_Mark), Mc (Spacing_Mark),
/// or Me (Enclosing_Mark). See https://www.unicode.org/reports/tr44/ for
/// the property's definition. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_combining_mark(U'\u0301'));
/// assert(sourcemeta::core::is_combining_mark(U'\u094D'));
/// assert(!sourcemeta::core::is_combining_mark(U'A'));
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto is_combining_mark(const char32_t codepoint) noexcept -> bool;

/// @ingroup unicode
/// Determine whether a Unicode codepoint may open an identifier per UAX #31.
/// See https://www.unicode.org/reports/tr31/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_id_start(U'A'));
/// assert(sourcemeta::core::is_id_start(U'\u00E9'));
/// assert(!sourcemeta::core::is_id_start(U'1'));
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto is_id_start(const char32_t codepoint) noexcept -> bool;

/// @ingroup unicode
/// Determine whether a Unicode codepoint may continue an identifier per
/// UAX #31. See https://www.unicode.org/reports/tr31/ for the property's
/// definition. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_id_continue(U'A'));
/// assert(sourcemeta::core::is_id_continue(U'1'));
/// assert(!sourcemeta::core::is_id_continue(U'-'));
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto is_id_continue(const char32_t codepoint) noexcept -> bool;

/// @ingroup unicode
/// Return the NFC quick-check property of a Unicode codepoint per UAX #15.
/// See https://www.unicode.org/reports/tr15/ for the property's definition.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::nfc_quick_check(U'A') ==
///        sourcemeta::core::NFCQuickCheck::Yes);
/// assert(sourcemeta::core::nfc_quick_check(U'\u2126') ==
///        sourcemeta::core::NFCQuickCheck::No);
/// assert(sourcemeta::core::nfc_quick_check(U'\u0300') ==
///        sourcemeta::core::NFCQuickCheck::Maybe);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto nfc_quick_check(const char32_t codepoint) noexcept -> NFCQuickCheck;

/// @ingroup unicode
/// Return the non-recursive canonical decomposition of a Unicode codepoint
/// per UAX #15. The view points into static data and remains valid for the
/// program's lifetime. An empty view means the codepoint has no canonical
/// decomposition. Hangul precomposed syllables decompose algorithmically
/// per UAX #15 and are reported as empty here. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::canonical_decomposition(U'A').empty());
/// assert(sourcemeta::core::canonical_decomposition(U'\u00FC') ==
///        std::u32string_view{U"u\u0308"});
/// assert(sourcemeta::core::canonical_decomposition(U'\u2126') ==
///        std::u32string_view{U"\u03A9"});
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto canonical_decomposition(const char32_t codepoint) noexcept
    -> std::u32string_view;

/// @ingroup unicode
/// Return the primary composite of a starter codepoint and a following
/// codepoint per UAX #15, or std::nullopt if the pair does not form a
/// primary composite. Hangul jamo composition is algorithmic per UAX #15
/// §3.12 and is not included in this table. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::canonical_composition(U'A', U'\u0300') ==
///        U'\u00C0');
/// assert(sourcemeta::core::canonical_composition(U'u', U'\u0308') ==
///        U'\u00FC');
/// assert(sourcemeta::core::canonical_composition(U'A', U'B') ==
///        std::nullopt);
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto canonical_composition(const char32_t starter,
                           const char32_t combining) noexcept
    -> std::optional<char32_t>;

/// @ingroup unicode
/// Return the Unicode Normalisation Form C of `input` per UAX #15.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::nfc(U"A\u0300") == U"\u00C0");
/// assert(sourcemeta::core::nfc(U"\u00C0") == U"\u00C0");
/// assert(sourcemeta::core::nfc(U"\u1100\u1161") == U"\uAC00");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto nfc(const std::u32string_view input) -> std::u32string;

/// @ingroup unicode
/// Return whether `input` is already in Unicode Normalisation Form C
/// per UAX #15. Uses a quick-check fast path and falls back to a full
/// normalise-and-compare when the quick check is inconclusive.
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::is_nfc(U"À"));
/// assert(!sourcemeta::core::is_nfc(U"À"));
/// assert(sourcemeta::core::is_nfc(U"가"));
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto is_nfc(const std::u32string_view input) -> bool;

/// @ingroup unicode
/// Return the full case folding of a Unicode codepoint per Section 3.13 of the
/// Unicode Standard, which takes the common and full mappings of the Unicode
/// Character Database and never the simple or Turkic ones. The view points
/// into static data and remains valid for the program's lifetime. An empty
/// view means the codepoint folds to itself, which is also the case for every
/// codepoint beyond U+10FFFF. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::case_fold(U'a').empty());
/// assert(sourcemeta::core::case_fold(U'A') == std::u32string_view{U"a"});
/// assert(sourcemeta::core::case_fold(U'\u00DF') ==
///        std::u32string_view{U"ss"});
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto case_fold(const char32_t codepoint) noexcept -> std::u32string_view;

/// @ingroup unicode
/// Return the full case folding of `input` per Section 3.13 of the Unicode
/// Standard, folding every codepoint in turn. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::case_fold(U"Stra\u00DFe") == U"strasse");
/// assert(sourcemeta::core::case_fold(U"\u0130") == U"i\u0307");
/// ```
SOURCEMETA_CORE_UNICODE_EXPORT
auto case_fold(const std::u32string_view input) -> std::u32string;

/// @ingroup unicode
/// Determine the byte length of the valid UTF-8 codepoint starting at the
/// given position within the input. Returns 1 for an ASCII byte, 2/3/4 for a
/// valid multi-byte UTF-8 sequence (RFC 3629 Section 4, excluding overlong
/// encodings, surrogates, and code points above U+10FFFF), or 0 if the bytes
/// at that position do not start a valid UTF-8 codepoint. For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// assert(sourcemeta::core::utf8_codepoint_length("A", 0) == 1);
/// assert(sourcemeta::core::utf8_codepoint_length("\xce\xb1", 0) == 2);
/// assert(sourcemeta::core::utf8_codepoint_length("\xe4\xb8\xad", 0) == 3);
/// assert(sourcemeta::core::utf8_codepoint_length("\xf0\x9f\x98\x80", 0) == 4);
/// assert(sourcemeta::core::utf8_codepoint_length("\xed\xa0\x80", 0) == 0);
/// ```
constexpr auto utf8_codepoint_length(const std::string_view input,
                                     const std::string_view::size_type position)
    -> std::size_t {
  if (position >= input.size()) {
    return 0;
  }
  const auto byte_0{static_cast<unsigned char>(input[position])};
  const auto size{utf8_lead_byte_size(byte_0)};
  if (size == 0 || position + size > input.size()) {
    return 0;
  }
  if (size == 1) {
    return 1;
  }

  // The second byte after the lead has tighter sub-ranges for specific leads
  // (RFC 3629 §4) that exclude overlong encodings, surrogates, and code
  // points above U+10FFFF
  const auto byte_1{static_cast<unsigned char>(input[position + 1])};
  bool byte_1_ok{false};
  if (size == 2) {
    byte_1_ok = is_utf8_continuation(byte_1);
  } else if (size == 3) {
    if (byte_0 == 0xE0) {
      byte_1_ok = byte_1 >= 0xA0 && byte_1 <= 0xBF;
    } else if (byte_0 == 0xED) {
      byte_1_ok = byte_1 >= 0x80 && byte_1 <= 0x9F;
    } else {
      byte_1_ok = is_utf8_continuation(byte_1);
    }
  } else {
    if (byte_0 == 0xF0) {
      byte_1_ok = byte_1 >= 0x90 && byte_1 <= 0xBF;
    } else if (byte_0 == 0xF4) {
      byte_1_ok = byte_1 >= 0x80 && byte_1 <= 0x8F;
    } else {
      byte_1_ok = is_utf8_continuation(byte_1);
    }
  }

  if (!byte_1_ok) {
    return 0;
  }

  // Remaining continuation bytes (if any) are unconstrained beyond the
  // continuation byte range
  for (std::size_t index{2}; index < size; ++index) {
    if (!is_utf8_continuation(
            static_cast<unsigned char>(input[position + index]))) {
      return 0;
    }
  }

  return size;
}

/// @ingroup unicode
/// Decode the single UTF-8 codepoint that begins at the given position within
/// the input, returning the codepoint together with the number of bytes it
/// occupies, or an empty result when the bytes at that position do not start a
/// valid UTF-8 codepoint (RFC 3629 Section 4, excluding overlong encodings,
/// surrogates, and code points above U+10FFFF). For example:
///
/// ```cpp
/// #include <sourcemeta/core/unicode.h>
/// #include <cassert>
///
/// const auto result{sourcemeta::core::utf8_decode("\xCE\xB1", 0)};
/// assert(result.has_value());
/// assert(result.value().first == 0x03B1);
/// assert(result.value().second == 2);
/// assert(!sourcemeta::core::utf8_decode("\xED\xA0\x80", 0).has_value());
/// ```
constexpr auto utf8_decode(const std::string_view input,
                           const std::string_view::size_type position)
    -> std::optional<std::pair<char32_t, std::size_t>> {
  const auto size{utf8_codepoint_length(input, position)};
  if (size == 0) {
    return std::nullopt;
  }

  const auto lead{static_cast<unsigned char>(input[position])};
  char32_t codepoint{0};
  if (size == 1) {
    codepoint = static_cast<char32_t>(lead);
  } else if (size == 2) {
    codepoint = static_cast<char32_t>(lead & 0x1FU);
  } else if (size == 3) {
    codepoint = static_cast<char32_t>(lead & 0x0FU);
  } else {
    codepoint = static_cast<char32_t>(lead & 0x07U);
  }

  for (std::size_t index{1}; index < size; ++index) {
    const auto continuation{
        static_cast<unsigned char>(input[position + index])};
    codepoint = (codepoint << 6) | static_cast<char32_t>(continuation & 0x3FU);
  }

  return std::make_pair(codepoint, size);
}

} // namespace sourcemeta::core

#endif
