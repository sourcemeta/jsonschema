#ifndef SOURCEMETA_CORE_URITEMPLATE_HELPERS_H_
#define SOURCEMETA_CORE_URITEMPLATE_HELPERS_H_

#include <sourcemeta/core/text.h>
#include <sourcemeta/core/unicode.h>
#include <sourcemeta/core/uritemplate.h>

#include <algorithm>   // std::min
#include <array>       // std::array
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint16_t
#include <string>      // std::string
#include <string_view> // std::string_view
#include <type_traits> // std::void_t, std::conditional_t, std::true_type,
                       // std::false_type

namespace sourcemeta::core {

// Type traits to detect optional static members
template <typename T, typename = void> struct HasOp : std::false_type {};

template <typename T>
struct HasOp<T, std::void_t<decltype(T::OPERATOR)>> : std::true_type {};

template <typename T, typename = void> struct HasPrefix : std::false_type {};

template <typename T>
struct HasPrefix<T, std::void_t<decltype(T::PREFIX)>> : std::true_type {};

template <typename T, typename = void>
struct HasEmptySuffix : std::false_type {};

template <typename T>
struct HasEmptySuffix<T, std::void_t<decltype(T::EMPTY_SUFFIX)>>
    : std::true_type {};

inline auto is_unreserved(const char character) -> bool {
  return (character >= 'A' && character <= 'Z') ||
         (character >= 'a' && character <= 'z') ||
         (character >= '0' && character <= '9') || character == '-' ||
         character == '.' || character == '_' || character == '~';
}

inline auto is_reserved(const char character) -> bool {
  return character == ':' || character == '/' || character == '?' ||
         character == '#' || character == '[' || character == ']' ||
         character == '@' || character == '!' || character == '$' ||
         character == '&' || character == '\'' || character == '(' ||
         character == ')' || character == '*' || character == '+' ||
         character == ',' || character == ';' || character == '=';
}

static constexpr std::array<char, 16> HEX_DIGITS = {
    {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E',
     'F'}};

// The prefix modifier counts characters rather than bytes, where a percent
// encoded triplet and a multi-byte UTF-8 sequence each count as one character
// See https://www.rfc-editor.org/rfc/rfc6570#section-2.4.1
inline auto prefix_by_characters(const std::string_view input,
                                 const std::uint16_t characters)
    -> std::string_view {
  std::string_view::size_type position = 0;
  std::uint16_t taken = 0;
  while (position < input.size() && taken < characters) {
    if (input[position] == '%' && position + 2 < input.size() &&
        is_hex_digit(input[position + 1]) &&
        is_hex_digit(input[position + 2])) {
      position += 3;
    } else {
      const auto lead = static_cast<unsigned char>(input[position]);
      const std::string_view::size_type size = lead < 0x80   ? 1
                                               : lead < 0xE0 ? 2
                                               : lead < 0xF0 ? 3
                                               : lead < 0xF8 ? 4
                                                             : 1;
      position += size;
    }

    taken++;
  }

  position = std::min(position, input.size());

  return input.substr(0, position);
}

inline auto append_percent_encoded(std::string &output, const char character)
    -> void {
  const auto byte = static_cast<unsigned char>(character);
  output += '%';
  output += HEX_DIGITS[byte >> 4];
  output += HEX_DIGITS[byte & 0x0F];
}

// In the IRI mode, the bytes of internationalized characters pass through
// rather than becoming percent encoded triplets. This is an extension beyond
// RFC 6570, whose result always takes the URI syntax (Section 1.1: "Although
// the URI syntax is used for the result, the template string is allowed to
// contain the broader set of characters that can be found in
// Internationalized Resource Identifier (IRI) references"). Nothing is ever
// decoded, and whether the passed through codepoints are valid in an IRI is
// left to the caller
inline auto passes_through_unencoded(const char character,
                                     const URITemplateExpansionMode mode)
    -> bool {
  return mode == URITemplateExpansionMode::IRI &&
         static_cast<unsigned char>(character) >= 0x80;
}

inline auto percent_encode(std::string &output, const std::string_view input,
                           const URITemplateExpansionMode mode) -> void {
  output.reserve(output.size() + (input.size() * 3));
  for (const char character : input) {
    if (is_unreserved(character) || passes_through_unencoded(character, mode)) {
      output += character;
    } else {
      append_percent_encoded(output, character);
    }
  }
}

inline auto percent_encode_reserved(std::string &output,
                                    const std::string_view input,
                                    const URITemplateExpansionMode mode)
    -> void {
  output.reserve(output.size() + (input.size() * 3));
  for (std::size_t index = 0; index < input.size(); ++index) {
    const char character = input[index];
    if (is_unreserved(character) || is_reserved(character) ||
        passes_through_unencoded(character, mode) ||
        (character == '%' && index + 2 < input.size() &&
         is_hex_digit(input[index + 1]) && is_hex_digit(input[index + 2]))) {
      output += character;
    } else {
      append_percent_encoded(output, character);
    }
  }
}

template <typename T>
inline auto encode(std::string &output, const std::string_view input,
                   const URITemplateExpansionMode mode) -> void {
  if constexpr (T::ALLOW_RESERVED) {
    percent_encode_reserved(output, input, mode);
  } else {
    percent_encode(output, input, mode);
  }
}

template <typename T>
inline auto append_name(std::string &result, const std::string_view name,
                        const bool value_empty, const bool has_more) -> void {
  if constexpr (T::NAMED) {
    result += name;
    if (value_empty && !has_more) {
      if constexpr (HasEmptySuffix<T>::value) {
        result += T::EMPTY_SUFFIX;
      }
    } else {
      result += '=';
    }
  }
}

// RFC 6570 Section 2.1, incorporating the corrections of Errata 6937:
//
//     literals = 1*( %x21 / %x23-24 / %x26-3B / %x3D / %x3F-5B / %x5D / %x5F
//                / %x61-7A / %x7E / ucschar / iprivate / pct-encoded)
//
// The apostrophe falls in the second of those ranges, which is why the
// specification's own normative examples may rely on it. The two productions
// beyond the ASCII range are the ones RFC 3987 Section 2.2 defines, so a code
// point outside them is no literal however it was encoded
inline auto is_literal_codepoint(const char32_t point) noexcept -> bool {
  if (point >= 0x80) {
    return is_ucschar(point) || is_iprivate(point);
  }

  const auto byte = static_cast<unsigned char>(point);

  switch (byte) {
    case 0x21:
    case 0x23:
    case 0x24:
    case 0x26:
    case 0x27:
    case 0x3D:
    case 0x5D:
    case 0x5F:
    case 0x7E:
      return true;
    default:
      return (byte >= 0x28 && byte <= 0x3B) || (byte >= 0x3F && byte <= 0x5B) ||
             (byte >= 0x61 && byte <= 0x7A);
  }
}

// RFC 6570 Section 2.3: varchar = ALPHA / DIGIT / "_"
inline auto is_varchar(const char character) noexcept -> bool {
  return (character >= 'A' && character <= 'Z') ||
         (character >= 'a' && character <= 'z') ||
         (character >= '0' && character <= '9') || character == '_';
}

// Variable name character including dot for dotted names like "foo.bar"
inline auto is_varname_char(const char character) noexcept -> bool {
  return is_varchar(character) || character == '.';
}

// RFC 6570 Section 2.2: operator = op-level2 / op-level3 / op-reserve
inline auto is_operator(const char character) noexcept -> bool {
  return character == '+' || character == '#' || character == '.' ||
         character == '/' || character == ';' || character == '?' ||
         character == '&';
}

// RFC 6570 Section 2.2: op-reserve = "=" / "," / "!" / "@" / "|"
inline auto is_reserved_operator(const char character) noexcept -> bool {
  return character == '=' || character == ',' || character == '!' ||
         character == '@' || character == '|';
}

// RFC 6570 Section 2.4: modifier = prefix / explode
inline auto is_modifier(const char character) noexcept -> bool {
  return character == ':' || character == '*';
}

inline auto parse_varname(const std::string_view input, std::size_t position)
    -> std::size_t {
  if (position >= input.size() ||
      (!is_varchar(input[position]) && input[position] != '%')) {
    throw URITemplateParseError(position + 1);
  }

  while (position < input.size() && input[position] != '}' &&
         input[position] != ',' && input[position] != ':' &&
         input[position] != '*') {
    const char character = input[position];

    if (is_varchar(character)) {
      position++;
    } else if (character == '.') {
      position++;
      if (position >= input.size() ||
          (!is_varchar(input[position]) && input[position] != '%')) {
        throw URITemplateParseError(position + 1);
      }
    } else if (character == '%') {
      if (position + 2 >= input.size()) {
        throw URITemplateParseError(position + 1);
      }
      if (!is_hex_digit(input[position + 1]) ||
          !is_hex_digit(input[position + 2])) {
        throw URITemplateParseError(position + 1);
      }
      position += 3;
    } else {
      throw URITemplateParseError(position + 1);
    }
  }

  return position;
}

// RFC 6570 Section 2.3 writes a varspec as a varname carrying an optional
// modifier, and reading one ends on the character that follows it
template <bool CheckOnly>
inline auto
parse_varspec(const std::string_view input, std::size_t position,
              std::vector<URITemplateVariableSpecification> *variables)
    -> std::size_t {
  const auto start = position;
  position = parse_varname(input, position);
  // A name is read whole or refused, so what comes back always stands past
  // where the reading began
  assert(position > start);
  [[maybe_unused]] const auto name = input.substr(start, position - start);
  [[maybe_unused]] std::uint16_t length = 0;
  [[maybe_unused]] bool explode = false;

  if (position >= input.size()) {
    throw URITemplateParseError(1);
  }

  if (input[position] == ':') {
    position++;
    if (position >= input.size() || input[position] < '1' ||
        input[position] > '9') {
      throw URITemplateParseError(position + 1);
    }

    const auto prefix_start = position;
    while (position < input.size() && input[position] >= '0' &&
           input[position] <= '9') {
      position++;
      if (position - prefix_start > 4) {
        throw URITemplateParseError(position);
      }
    }

    const auto prefix_str = input.substr(prefix_start, position - prefix_start);
    [[maybe_unused]] std::uint16_t value = 0;
    for (const char character : prefix_str) {
      value = static_cast<std::uint16_t>(
          (value * 10) + static_cast<std::uint16_t>(character - '0'));
    }

    // RFC 6570 Section 2.4.1 writes the modifier as `%x31-39 0*3DIGIT`, so
    // the checks above, which refuse a leading zero and stop at a fifth
    // digit, already hold what is read to the range the grammar names
    assert(value >= 1 && value <= 9999);

    if constexpr (!CheckOnly) {
      length = value;
    }
  } else if (input[position] == '*') {
    if constexpr (!CheckOnly) {
      explode = true;
    }
    position++;
  }

  if constexpr (!CheckOnly) {
    variables->push_back(URITemplateVariableSpecification{
        .name = name, .length = length, .explode = explode});
  }

  if (position >= input.size()) {
    throw URITemplateParseError(1);
  }

  return position;
}

// RFC 6570 Section 2.2 writes a variable list as `varspec *( "," varspec )`,
// so a comma is what carries the reading on to another one
template <bool CheckOnly>
inline auto
parse_variable_list(const std::string_view input, std::size_t position,
                    std::vector<URITemplateVariableSpecification> *variables)
    -> std::size_t {
  position = parse_varspec<CheckOnly>(input, position, variables);
  while (input[position] == ',') {
    position = parse_varspec<CheckOnly>(input, position + 1, variables);
  }

  // A varspec is followed by another varspec or by the expression close
  // See https://www.rfc-editor.org/rfc/rfc6570#section-2.3
  if (input[position] != '}') {
    throw URITemplateParseError(position + 1);
  }

  return position;
}

// RFC 6570 Section 2.1: a literal runs up to whatever opens the next
// expression. This is read rather than tried, as it answers for everything
// that does not open an expression and so always has something to take, which
// is what makes it the last word on whatever is left
template <bool CheckOnly>
auto parse_literal(const std::string_view input)
    -> std::conditional_t<CheckOnly, std::size_t,
                          std::pair<URITemplateToken, std::size_t>> {
  // Everything that opens an expression has either taken what stands here or
  // refused the template outright before this is reached, and the walk that
  // asks only ever hands over what it has left to read
  assert(!input.empty() && input[0] != '{');

  std::size_t position = 0;
  while (position < input.size()) {
    const char character = input[position];
    if (character == '{') {
      break;
    }

    // See https://www.rfc-editor.org/rfc/rfc6570#section-2.1
    if (character == '%') {
      if (!is_percent_triplet(input, position)) {
        throw URITemplateParseError(position + 1);
      }

      position += 3;
      continue;
    }

    // The production is defined over characters rather than over bytes, so
    // what stands here is read as one before it is held to it
    const auto codepoint{sourcemeta::core::utf8_decode(input, position)};
    if (!codepoint.has_value() ||
        !is_literal_codepoint(codepoint.value().first)) {
      throw URITemplateParseError(position + 1);
    }

    position += codepoint.value().second;
  }

  if constexpr (CheckOnly) {
    return position;
  } else {
    return std::make_pair(
        URITemplateToken{URITemplateTokenLiteral{input.substr(0, position)}},
        position);
  }
}

template <typename T, bool CheckOnly>
auto parse_expression(const std::string_view input)
    -> std::conditional_t<CheckOnly, std::optional<std::size_t>,
                          URITemplateParseResult> {
  // The walk only asks about what it has left to read, which it stops doing
  // once nothing is left
  assert(!input.empty());
  if (input[0] != '{') {
    return std::nullopt;
  }

  std::size_t var_start;
  if constexpr (HasOp<T>::value) {
    // The operator settles which expansion stands here, so once it is read,
    // running out of input is the template failing to name a variable rather
    // than this reading of it not applying
    if (input.size() < 2 || input[1] != T::OPERATOR) {
      return std::nullopt;
    }
    var_start = 2;
  } else {
    if (input.size() < 2) {
      throw URITemplateParseError(1);
    }

    // RFC 6570 Section 2.2 has an operator name which expansion stands here,
    // and every one of those is read before this is, so what reaches here
    // never carries one
    assert(!is_operator(input[1]));
    var_start = 1;
  }

  if constexpr (CheckOnly) {
    const auto end_position =
        parse_variable_list<true>(input, var_start, nullptr);
    return end_position + 1;
  } else {
    std::vector<URITemplateVariableSpecification> variables;
    const auto end_position =
        parse_variable_list<false>(input, var_start, &variables);
    return std::make_pair(URITemplateToken{T{std::move(variables)}},
                          end_position + 1);
  }
}

template <typename T>
auto expand_expression(
    std::string &result,
    const std::vector<URITemplateVariableSpecification> &variables,
    const std::function<URITemplateValue(std::string_view)> &callback,
    const URITemplateExpansionMode mode) -> void {
  bool first_var = true;

  for (const auto &variable : variables) {
    auto response = callback(variable.name);
    if (!response.has_value()) {
      continue;
    }

    bool first_value = true;

    while (response.has_value()) {
      const auto &[value, object_key, has_more] = response.value();

      // A value that is one of several is only ever reached by the value
      // before it saying that more follow, which is refused right here, so a
      // composite is named by either of the two questions below alone
      if (variable.length > 0 && (has_more || object_key.has_value())) {
        throw URITemplateExpansionError{
            "Prefix modifier cannot be applied to composite values"};
      }

      auto actual_value = value;
      if (variable.length > 0) {
        actual_value = prefix_by_characters(actual_value, variable.length);
      }

      if (variable.explode) {
        if (first_var) {
          if constexpr (HasPrefix<T>::value) {
            result += T::PREFIX;
          }
          first_var = false;
        } else {
          result += T::SEPARATOR;
        }

        if (object_key.has_value()) {
          encode<T>(result, object_key.value(), mode);
          if (actual_value.empty()) {
            if constexpr (HasEmptySuffix<T>::value) {
              result += T::EMPTY_SUFFIX;
            }
          } else {
            result += '=';
            encode<T>(result, actual_value, mode);
          }
        } else if constexpr (T::NAMED) {
          result += variable.name;
          if (actual_value.empty()) {
            if constexpr (HasEmptySuffix<T>::value) {
              result += T::EMPTY_SUFFIX;
            }
          } else {
            result += '=';
            encode<T>(result, actual_value, mode);
          }
        } else {
          encode<T>(result, actual_value, mode);
        }
      } else {
        // An associative-array pair always contributes its key, so it is never
        // empty even when the pair value is the empty string
        const bool value_empty{!object_key.has_value() && actual_value.empty()};
        // Nothing has been written for any variable yet, so this is the first
        // value of this one as well
        if (first_var) {
          if constexpr (HasPrefix<T>::value) {
            result += T::PREFIX;
          }
          first_var = false;
          append_name<T>(result, variable.name, value_empty, has_more);
        } else if (first_value) {
          result += T::SEPARATOR;
          append_name<T>(result, variable.name, value_empty, has_more);
        } else {
          result += ',';
        }

        if (!first_value || !value_empty || has_more) {
          if (object_key.has_value()) {
            encode<T>(result, object_key.value(), mode);
            result += ',';
          }
          encode<T>(result, actual_value, mode);
        }
      }

      first_value = false;

      // A value is the last one unless it says that another follows, and
      // asking for one the caller no longer has ends a composite just the same
      response = has_more ? callback(variable.name) : std::nullopt;
    }
  }
}

} // namespace sourcemeta::core

#endif
