#include <sourcemeta/core/io.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/json_error.h>
#include <sourcemeta/core/json_value.h>

#include "construct.h"
#include "parser.h"
#include "stringify.h"

#include <cstdint>     // std::uint64_t, std::uint32_t
#include <filesystem>  // std::filesystem
#include <istream>     // std::basic_istream
#include <optional>    // std::optional, std::nullopt
#include <ostream>     // std::basic_ostream
#include <type_traits> // std::conditional_t
#include <utility>     // std::cmp_greater, std::move, std::unreachable
#include <vector>      // std::vector

namespace sourcemeta::core {

// Clang reads an exhaustive switch as carrying an arm for the value that never
// arrives, which this fold closes by labelling as the default the one arm that
// leaves the switch for the answer below it, so every compiler answers a value
// no enumerator names the same way. The directives sit at file scope, since one
// inside a function takes a region nothing reaches
#if defined(__clang__)
#define SOURCEMETA_CORE_JSON_LEAVING_CASE(value) default:
#else
#define SOURCEMETA_CORE_JSON_LEAVING_CASE(value) case value:
#endif

template <bool ShouldThrow>
static auto internal_parse_json(
    const char *&cursor, const char *end, std::uint64_t &line,
    std::uint64_t &column, const JSON::ParseCallback &callback,
    [[maybe_unused]] const bool track_positions, JSON &output,
    const std::uint32_t maximum_input_bytes = JSON_MAXIMUM_INPUT_BYTES)
    -> std::conditional_t<ShouldThrow, void, bool> {
  const char *buffer_start{cursor};
  // Tape entries address the input with 32-bit offsets and lengths, so a
  // larger input cannot be represented without truncation, and a caller may
  // hold the input to a tighter bound of its own
  if (std::cmp_greater(end - cursor, maximum_input_bytes)) {
    if constexpr (ShouldThrow) {
      throw JSONParseError(line, column);
    } else {
      return false;
    }
  }

  std::vector<TapeEntry> tape;
  tape.reserve(static_cast<std::size_t>(end - cursor) / 8);

  if constexpr (ShouldThrow) {
    if (callback || track_positions) {
      scan_json<true>(cursor, end, buffer_start, line, column, tape);
      construct_json(buffer_start, tape, callback, output);
    } else {
      // Re-scan with position tracking on failure for a precise error message.
      // Turning what was read into a value fails over a literal that naming it
      // alone cannot settle, such as one past the range that can be held, so
      // the retry has to cover that second phase as well. Leaving it out of
      // the retry reports every such failure at the start of the document.
      //
      // Counting positions all along would spare the retry, but it would
      // charge every document that parses for what only a document that fails
      // needs, and this is the path everything else goes through. So a failure
      // reads the input a second time and builds a second time, which is twice
      // the work on a document that is about to be thrown away. What is
      // counted never decides what is accepted, so the second attempt fails in
      // the same place as the first and differs only in being able to say
      // where that place is
      try {
        scan_json<false>(cursor, end, buffer_start, line, column, tape);
        construct_json(buffer_start, tape, callback, output);
      } catch (const JSONParseError &) {
        cursor = buffer_start;
        tape.clear();
        line = 1;
        column = 0;
        scan_json<true>(cursor, end, buffer_start, line, column, tape);
        construct_json(buffer_start, tape, callback, output);
      }
    }
  } else {
    // Both the scanning and the construction phases signal failure by throwing,
    // so a single boundary around them reports either as no value. Nothing
    // asks the overload that answers this way to count positions or to
    // announce what it reads, so the cheaper scan is the only one it needs
    assert(!callback && !track_positions);
    try {
      scan_json<false>(cursor, end, buffer_start, line, column, tape);
      construct_json(buffer_start, tape, callback, output);
    } catch (const JSONParseError &) {
      return false;
    }
    return true;
  }
}

static auto internal_parse_json(
    const char *&cursor, const char *end, std::uint64_t &line,
    std::uint64_t &column, const bool track_positions,
    const std::uint32_t maximum_input_bytes = JSON_MAXIMUM_INPUT_BYTES)
    -> JSON {
  JSON output{nullptr};
  internal_parse_json<true>(cursor, end, line, column, nullptr, track_positions,
                            output, maximum_input_bytes);
  return output;
}

// RFC 8259 §2: JSON-text = ws value ws. A string_view input has no continuation
// consumer, so anything other than whitespace after the top-level value is a
// parse error. This advances past the trailing whitespace and returns the first
// non-whitespace character, or the end if the remainder is all whitespace
static auto skip_trailing_whitespace(const char *cursor, const char *end)
    -> const char * {
  using namespace internal;
  while (cursor != end &&
         (*cursor == TOKEN_WHITESPACE_TABULATION<JSON::Char> ||
          *cursor == TOKEN_WHITESPACE_LINE_FEED<JSON::Char> ||
          *cursor == TOKEN_WHITESPACE_CARRIAGE_RETURN<JSON::Char> ||
          *cursor == TOKEN_WHITESPACE_SPACE<JSON::Char>)) {
    ++cursor;
  }

  return cursor;
}

// Compute the line and column of a position within the input, matching the
// convention the scanner uses, so that a trailing-content error points at the
// offending character rather than where the value happened to end
static auto position_of(const char *begin, const char *target,
                        std::uint64_t &line, std::uint64_t &column) -> void {
  using namespace internal;
  line = 1;
  column = 1;
  for (const char *iterator{begin}; iterator != target; ++iterator) {
    if (*iterator == TOKEN_WHITESPACE_LINE_FEED<JSON::Char>) {
      line += 1;
      column = 1;
    } else {
      column += 1;
    }
  }
}

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
auto parse_json(std::basic_istream<JSON::Char, JSON::CharTraits> &stream,
                std::uint64_t &line, std::uint64_t &column) -> JSON {
  const auto start_position{stream.tellg()};
  const auto input{read_to_string(stream)};
  const char *cursor{input.data()};
  const char *end{input.data() + input.size()};
  auto result{internal_parse_json(cursor, end, line, column, true)};
  resume_stream(stream, start_position,
                static_cast<std::streamsize>(cursor - input.data()));

  return result;
}

auto parse_json(
    const std::basic_string_view<JSON::Char, JSON::CharTraits> input,
    std::uint64_t &line, std::uint64_t &column) -> JSON {
  // The overloads that expose the line and column are continuation-style: they
  // parse a single value and leave the cursor for the caller to resume from,
  // so they do not reject trailing content (see the position-less overloads)
  const char *cursor{input.empty() ? "" : input.data()};
  return internal_parse_json(cursor, cursor + input.size(), line, column, true);
}

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
auto parse_json(std::basic_istream<JSON::Char, JSON::CharTraits> &stream,
                const std::uint32_t maximum_input_bytes) -> JSON {
  const auto start_position{stream.tellg()};
  const auto input{read_to_string(stream)};
  const char *cursor{input.data()};
  const char *end{input.data() + input.size()};
  std::uint64_t line{1};
  std::uint64_t column{0};
  auto result{internal_parse_json(cursor, end, line, column, false,
                                  maximum_input_bytes)};
  resume_stream(stream, start_position,
                static_cast<std::streamsize>(cursor - input.data()));
  return result;
}

auto parse_json(
    const std::basic_string_view<JSON::Char, JSON::CharTraits> input,
    const std::uint32_t maximum_input_bytes) -> JSON {
  std::uint64_t line{1};
  std::uint64_t column{0};
  const char *begin{input.empty() ? "" : input.data()};
  const char *cursor{begin};
  const char *end{cursor + input.size()};
  auto result{internal_parse_json(cursor, end, line, column, false,
                                  maximum_input_bytes)};
  const char *trailing{skip_trailing_whitespace(cursor, end)};
  if (trailing != end) {
    position_of(begin, trailing, line, column);
    throw JSONParseError(line, column);
  }

  return result;
}

auto try_parse_json(
    const std::basic_string_view<JSON::Char, JSON::CharTraits> input,
    const std::uint32_t maximum_input_bytes) -> std::optional<JSON> {
  std::uint64_t line{1};
  std::uint64_t column{0};
  const char *cursor{input.empty() ? "" : input.data()};
  const char *end{cursor + input.size()};
  JSON output{nullptr};
  if (internal_parse_json<false>(cursor, end, line, column, nullptr, false,
                                 output, maximum_input_bytes) &&
      skip_trailing_whitespace(cursor, end) == end) {
    return output;
  }

  return std::nullopt;
}

auto read_json(const std::filesystem::path &path) -> JSON {
  try {
    return parse_json(read_file_to_string(path));
  } catch (const JSONParseError &error) {
    // For producing better error messages
    throw JSONFileParseError(path, error);
  }
}

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
auto parse_json(std::basic_istream<JSON::Char, JSON::CharTraits> &stream,
                std::uint64_t &line, std::uint64_t &column, JSON &output,
                const JSON::ParseCallback &callback) -> void {
  const auto start_position{stream.tellg()};
  const auto input{read_to_string(stream)};
  const char *cursor{input.data()};
  const char *end{input.data() + input.size()};
  internal_parse_json<true>(cursor, end, line, column, callback, true, output);
  resume_stream(stream, start_position,
                static_cast<std::streamsize>(cursor - input.data()));
}

auto parse_json(
    const std::basic_string_view<JSON::Char, JSON::CharTraits> input,
    std::uint64_t &line, std::uint64_t &column, JSON &output,
    const JSON::ParseCallback &callback) -> void {
  // Continuation-style overload: see the note on the non-callback variant
  const char *cursor{input.empty() ? "" : input.data()};
  internal_parse_json<true>(cursor, cursor + input.size(), line, column,
                            callback, true, output);
}

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
auto parse_json(std::basic_istream<JSON::Char, JSON::CharTraits> &stream,
                JSON &output, const JSON::ParseCallback &callback) -> void {
  const auto start_position{stream.tellg()};
  const auto input{read_to_string(stream)};
  const char *cursor{input.data()};
  const char *end{input.data() + input.size()};
  std::uint64_t line{1};
  std::uint64_t column{0};
  internal_parse_json<true>(cursor, end, line, column, callback, false, output);
  resume_stream(stream, start_position,
                static_cast<std::streamsize>(cursor - input.data()));
}

auto parse_json(
    const std::basic_string_view<JSON::Char, JSON::CharTraits> input,
    JSON &output, const JSON::ParseCallback &callback) -> void {
  std::uint64_t line{1};
  std::uint64_t column{0};
  const char *begin{input.empty() ? "" : input.data()};
  const char *cursor{begin};
  const char *end{cursor + input.size()};
  // Parse into a temporary so that a trailing-content failure leaves the output
  // untouched, matching how a malformed value fails before ever populating it
  JSON result{nullptr};
  internal_parse_json<true>(cursor, end, line, column, callback, false, result);
  const char *trailing{skip_trailing_whitespace(cursor, end)};
  if (trailing != end) {
    position_of(begin, trailing, line, column);
    throw JSONParseError(line, column);
  }

  output = std::move(result);
}

auto read_json(const std::filesystem::path &path, JSON &output,
               const JSON::ParseCallback &callback) -> void {
  try {
    parse_json(read_file_to_string(path), output, callback);
  } catch (const JSONParseError &error) {
    // For producing better error messages
    throw JSONFileParseError(path, error);
  }
}

auto stringify(const JSON &document,
               std::basic_ostream<JSON::Char, JSON::CharTraits> &stream)
    -> void {
  stringify<std::allocator>(document, stream);
}

auto prettify(const JSON &document,
              std::basic_ostream<JSON::Char, JSON::CharTraits> &stream,
              const std::size_t spaces) -> void {
  prettify<std::allocator>(document, stream, 0, spaces);
}

auto operator<<(std::basic_ostream<JSON::Char, JSON::CharTraits> &stream,
                const JSON &document)
    -> std::basic_ostream<JSON::Char, JSON::CharTraits> & {
#ifdef NDEBUG
  stringify(document, stream);
#else
  prettify(document, stream);
#endif
  return stream;
}

auto operator<<(std::basic_ostream<JSON::Char, JSON::CharTraits> &stream,
                const JSON::Type type)
    -> std::basic_ostream<JSON::Char, JSON::CharTraits> & {
  switch (type) {
    case sourcemeta::core::JSON::Type::Null:
      return stream << "null";
    case sourcemeta::core::JSON::Type::Boolean:
      return stream << "boolean";
    case sourcemeta::core::JSON::Type::Integer:
      return stream << "integer";
    case sourcemeta::core::JSON::Type::Real:
      return stream << "real";
    case sourcemeta::core::JSON::Type::Decimal:
      return stream << "decimal";
    case sourcemeta::core::JSON::Type::String:
      return stream << "string";
    case sourcemeta::core::JSON::Type::Array:
      return stream << "array";
      SOURCEMETA_CORE_JSON_LEAVING_CASE(sourcemeta::core::JSON::Type::Object)
      return stream << "object";
#if !defined(__clang__)
    default:
      std::unreachable();
#endif
  }
}

#undef SOURCEMETA_CORE_JSON_LEAVING_CASE

} // namespace sourcemeta::core
