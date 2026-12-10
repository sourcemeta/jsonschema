#ifndef SOURCEMETA_CORE_REGEX_PERMISSIVE_H_
#define SOURCEMETA_CORE_REGEX_PERMISSIVE_H_

#include <sourcemeta/core/text.h>

#include <array>       // std::array
#include <bitset>      // std::bitset
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <optional>    // std::optional, std::nullopt
#include <string>      // std::string
#include <string_view> // std::string_view
#include <utility>     // std::move, std::pair

namespace sourcemeta::core {

namespace {

constexpr std::array<std::pair<std::string_view, std::string_view>, 47>
    UNICODE_PROPERTY_MAP{{{"digit", "Nd"},
                          {"Decimal_Number", "Nd"},
                          {"space", "White_Space"},
                          {"White_Space", "White_Space"},
                          {"ASCII", "ASCII"},
                          {"Hex_Digit", "Hex_Digit"},
                          {"Alphabetic", "Alphabetic"},
                          {"Letter", "L"},
                          {"Cased_Letter", "LC"},
                          {"Uppercase_Letter", "Lu"},
                          {"Lowercase_Letter", "Ll"},
                          {"Titlecase_Letter", "Lt"},
                          {"Modifier_Letter", "Lm"},
                          {"Other_Letter", "Lo"},
                          {"Mark", "M"},
                          {"Combining_Mark", "M"},
                          {"Nonspacing_Mark", "Mn"},
                          {"Spacing_Mark", "Mc"},
                          {"Enclosing_Mark", "Me"},
                          {"Number", "N"},
                          {"Letter_Number", "Nl"},
                          {"Other_Number", "No"},
                          {"punct", "P"},
                          {"Punctuation", "P"},
                          {"Connector_Punctuation", "Pc"},
                          {"Dash_Punctuation", "Pd"},
                          {"Open_Punctuation", "Ps"},
                          {"Close_Punctuation", "Pe"},
                          {"Initial_Punctuation", "Pi"},
                          {"Final_Punctuation", "Pf"},
                          {"Other_Punctuation", "Po"},
                          {"Symbol", "S"},
                          {"Math_Symbol", "Sm"},
                          {"Currency_Symbol", "Sc"},
                          {"Modifier_Symbol", "Sk"},
                          {"Other_Symbol", "So"},
                          {"Separator", "Z"},
                          {"Space_Separator", "Zs"},
                          {"Line_Separator", "Zl"},
                          {"Paragraph_Separator", "Zp"},
                          {"Other", "C"},
                          {"cntrl", "Cc"},
                          {"Control", "Cc"},
                          {"Format", "Cf"},
                          {"Unassigned", "Cn"},
                          {"Private_Use", "Co"},
                          {"Surrogate", "Cs"}}};

constexpr std::array<std::string_view, 2> GENERAL_CATEGORY_PREFIXES{
    {"General_Category=", "gc="}};

constexpr std::string_view SHORTHAND_CHARS{"dDwWsS"};
constexpr std::string_view SIMPLE_ESCAPES{"btnrfv0"};
constexpr std::string_view SIMPLE_ESCAPE_VALUES{"\b\t\n\r\f\v"};
constexpr std::string_view V_FLAG_SYNTAX{"-][(){}/'|!#%&*+,.:;<=>?@`~^$"};

inline auto all_hex(const std::string &content, std::size_t start,
                    std::size_t count) -> bool {
  for (std::size_t offset = 0; offset < count; ++offset) {
    if (hex_digit_value(content[start + offset]) < 0) {
      return false;
    }
  }

  return true;
}

inline auto parse_hex_digits(const std::string &content, std::size_t start,
                             std::size_t count) -> int {
  int value = 0;
  for (std::size_t offset = 0; offset < count; ++offset) {
    value = (value << 4) | hex_digit_value(content[start + offset]);
    // Stop once the value is unambiguously past the Unicode range, so a long
    // "\u{...}" digit run cannot overflow the accumulator. The callers only
    // care whether the result is a small ASCII value
    if (value > 0x10FFFF) {
      return value;
    }
  }

  return value;
}

// The ASCII members of each shorthand class as a set of code points, spelled
// as the high and low halves of the set. The negated classes leave out the NUL
// code point along with the members
constexpr auto DIGIT_CLASS{std::bitset<128>{0x03FF000000000000ULL}};
constexpr auto WORD_CLASS{(std::bitset<128>{0x07FFFFFE87FFFFFEULL} << 64U) |
                          std::bitset<128>{0x03FF000000000000ULL}};
constexpr auto SPACE_CLASS{std::bitset<128>{0x0000000100003E00ULL}};
constexpr auto NON_DIGIT_CLASS{(~DIGIT_CLASS).reset(0)};
constexpr auto NON_WORD_CLASS{(~WORD_CLASS).reset(0)};
constexpr auto NON_SPACE_CLASS{(~SPACE_CLASS).reset(0)};

// Each shorthand names a class in its lower case and the complement of that
// class in its upper case, so which class is meant and whether it is negated
// are read apart rather than spelled out once per pairing. The caller matches
// the shorthand against the set of them before asking, which is what leaves
// the last pairing to answer for whatever is not one of the other two
inline auto set_shorthand_class(std::bitset<128> &characters,
                                const char shorthand) -> void {
  const auto lowered{static_cast<char>(shorthand | 0x20)};
  const auto negated{shorthand != lowered};
  if (lowered == 'd') {
    characters |= negated ? NON_DIGIT_CLASS : DIGIT_CLASS;
  } else if (lowered == 'w') {
    characters |= negated ? NON_WORD_CLASS : WORD_CLASS;
  } else {
    characters |= negated ? NON_SPACE_CLASS : SPACE_CLASS;
  }
}

inline auto find_bracket_end(const std::string &content, std::size_t start,
                             bool track_nested = true) -> std::size_t {
  for (std::size_t depth = 1, position = start; position < content.size();
       ++position) {
    if (content[position] == '\\' && position + 1 < content.size()) {
      ++position;
    } else if (track_nested && content[position] == '[') {
      ++depth;
    } else if (content[position] == ']' && --depth == 0) {
      return position + 1;
    }
  }

  return content.size();
}

// A code point past the last ASCII one cannot be held in the set that a class
// is expanded into. It is reported apart from an escape that stands for a
// whole class of its own, so that naming one declines the rewrite rather than
// being read as the letters it is written with
constexpr int ESCAPE_BEYOND_RANGE{-2};

inline auto parse_escape(const std::string &content, std::size_t position,
                         std::size_t &end, int &code_point) -> void {
  assert(position < content.size());
  if (content[position] != '\\' || position + 1 >= content.size()) {
    end = position + 1;
    code_point = static_cast<unsigned char>(content[position]);
    return;
  }

  const char next = content[position + 1];
  if (next == 'x' && position + 3 < content.size() &&
      all_hex(content, position + 2, 2)) {
    end = position + 4;
    code_point = parse_hex_digits(content, position + 2, 2);
    return;
  }

  if (next == 'u' && position + 2 < content.size()) {
    if (content[position + 2] == '{') {
      std::size_t brace_end = position + 3;
      while (brace_end < content.size() && content[brace_end] != '}' &&
             hex_digit_value(content[brace_end]) >= 0) {
        ++brace_end;
      }

      if (brace_end < content.size() && content[brace_end] == '}') {
        const int value =
            parse_hex_digits(content, position + 3, brace_end - position - 3);
        // A value past the last code point there is names no character at
        // all, so it is left to be read the way anything malformed is rather
        // than reported as something that could not be carried
        if (value <= 0x10FFFF) {
          end = brace_end + 1;
          code_point = value < 128 ? value : ESCAPE_BEYOND_RANGE;
          return;
        }
      }
    } else if (position + 5 < content.size() &&
               all_hex(content, position + 2, 4)) {
      const int value = parse_hex_digits(content, position + 2, 4);
      end = position + 6;
      code_point = value < 128 ? value : ESCAPE_BEYOND_RANGE;
      return;
    }
  }

  if (next == 'c' && position + 2 < content.size()) {
    const char control = content[position + 2];
    if ((control >= 'A' && control <= 'Z') ||
        (control >= 'a' && control <= 'z')) {
      end = position + 3;
      code_point = control % 32;
      return;
    }
  }

  end = position + 2;
  const auto escape_index = SIMPLE_ESCAPES.find(next);
  if (escape_index < 6) {
    code_point = static_cast<unsigned char>(SIMPLE_ESCAPE_VALUES[escape_index]);
  } else if (next == '0') {
    code_point = 0;
  } else if (SHORTHAND_CHARS.contains(next)) {
    code_point = -1;
  } else {
    code_point = static_cast<unsigned char>(next);
  }
}

inline auto first_operator(const std::string &content, std::size_t start)
    -> std::pair<std::size_t, char> {
  for (std::size_t depth = 0, position = start; position + 1 < content.size();
       ++position) {
    const char current = content[position];
    if (current == '\\') {
      ++position;
    } else if (current == '[') {
      ++depth;
    } else if (current == ']' && depth > 0) {
      --depth;
    } else if (depth == 0 && (current == '-' || current == '&') &&
               content[position + 1] == current) {
      return {position, current};
    }
  }

  return {std::string::npos, '\0'};
}

inline auto has_nested_brackets(const std::string &content) -> bool {
  for (std::size_t position = 0; position < content.size(); ++position) {
    if (content[position] == '\\') {
      ++position;
    } else if (content[position] == '[') {
      // Found a potential nested bracket - check if it has a closing ]
      // Skip past this [ and look for its matching ]
      std::size_t inner_pos = position + 1;
      while (inner_pos < content.size()) {
        if (content[inner_pos] == '\\' && inner_pos + 1 < content.size()) {
          inner_pos += 2;
        } else if (content[inner_pos] == ']') {
          // Found a matching ] - this is a proper nested bracket
          return true;
        } else {
          ++inner_pos;
        }
      }
      // No matching ] found for this [, so it's just a literal [
      // Continue searching
    }
  }

  return false;
}

// Forward declaration
inline auto expand_set_ops(const std::string &content, std::bitset<128> &result)
    -> bool;

// A class is expanded into a set of code points that only reaches as far as
// the last ASCII one, so a member named beyond it cannot be carried. Reporting
// that back lets the caller decline the rewrite, where dropping the member
// silently would hand back a class that turns such input away and, where it
// was the only member, one that turns everything away
inline auto parse_class_to_bitset(const std::string &content, std::size_t start,
                                  std::bitset<128> &characters,
                                  bool &representable) -> std::size_t {
  std::size_t position = start;
  bool negated = position < content.size() && content[position] == '^';
  if (negated) {
    ++position;
  }

  while (position < content.size() && content[position] != ']') {
    if (content[position] == '\\' && position + 1 < content.size() &&
        SHORTHAND_CHARS.contains(content[position + 1])) {
      set_shorthand_class(characters, content[position + 1]);
      position += 2;
      continue;
    }

    if (content[position] == '[') {
      const auto nested_end = find_bracket_end(content, position + 1);
      const auto nested =
          content.substr(position + 1, nested_end - position - 2);
      std::bitset<128> nested_chars;
      if (first_operator(nested, 0).first != std::string::npos) {
        if (!expand_set_ops(nested, nested_chars)) {
          representable = false;
        }
      } else {
        parse_class_to_bitset(nested, 0, nested_chars, representable);
      }

      characters |= nested_chars;
      position = nested_end;
      continue;
    }

    std::size_t end{0};
    int first{0};
    parse_escape(content, position, end, first);
    if (first == ESCAPE_BEYOND_RANGE) {
      representable = false;
      position = end;
      continue;
    }

    assert(first >= 0);

    // A member past what the set reaches cannot be carried whether it stands
    // alone or opens a range, and the range below is consumed without coming
    // back here, so it is weighed first
    if (first >= 128) {
      representable = false;
    }

    if (end < content.size() && content[end] == '-' &&
        end + 1 < content.size() && content[end + 1] != ']') {
      std::size_t range_end{0};
      int second{0};
      parse_escape(content, end + 1, range_end, second);
      if (second == ESCAPE_BEYOND_RANGE) {
        representable = false;
      }

      if (second >= 0) {
        if (second >= 128) {
          representable = false;
        }

        for (int code = first; code <= second && code < 128; ++code) {
          characters.set(static_cast<std::size_t>(code));
        }

        position = range_end;
        continue;
      }
    }

    if (first < 128) {
      characters.set(static_cast<std::size_t>(first));
    }

    position = end;
  }

  if (negated) {
    for (std::size_t code = 32; code < 128; ++code) {
      characters.flip(code);
    }
  }

  return position;
}

inline auto append_char(std::string &result, std::size_t value) -> void {
  constexpr std::string_view HEX{"0123456789abcdef"};
  if (value < 32 || value == 127) {
    result += "\\x";
    result += HEX[(value >> 4) & 0xF];
    result += HEX[value & 0xF];
  } else {
    if (std::string_view{"-]\\^"}.contains(static_cast<char>(value))) {
      result += '\\';
    }

    result += static_cast<char>(value);
  }
}

inline auto bitset_to_class(const std::bitset<128> &characters) -> std::string {
  std::string result{"["};
  for (std::size_t code = 0; code < 128; ++code) {
    if (!characters.test(code)) {
      continue;
    }

    const std::size_t range_start = code;
    while (code + 1 < 128 && characters.test(code + 1)) {
      ++code;
    }

    if (code - range_start >= 2) {
      append_char(result, range_start);
      result += '-';
      append_char(result, code);
    } else {
      for (std::size_t character = range_start; character <= code;
           ++character) {
        append_char(result, character);
      }
    }
  }

  result += ']';
  return result;
}

inline auto is_valid_escape(const std::string &content, std::size_t position)
    -> bool {
  assert(position + 1 < content.size());
  const char next = content[position + 1];
  if (std::string_view{"dDwWsSnrtfvb0\\"}.contains(next)) {
    return true;
  }

  if (next == 'x') {
    return position + 3 < content.size() && all_hex(content, position + 2, 2);
  }

  if (next == 'u' && position + 2 < content.size()) {
    if (content[position + 2] == '{') {
      for (auto end = position + 3; end < content.size(); ++end) {
        if (content[end] == '}') {
          return true;
        }
        if (hex_digit_value(content[end]) < 0) {
          return false;
        }
      }

      return false;
    }

    return position + 5 < content.size() && all_hex(content, position + 2, 4);
  }

  if (next == 'c' && position + 2 < content.size()) {
    const char ctrl = content[position + 2];
    return (ctrl >= 'A' && ctrl <= 'Z') || (ctrl >= 'a' && ctrl <= 'z');
  }

  return V_FLAG_SYNTAX.contains(next);
}

inline auto is_valid_operand(const std::string &operand) -> bool {
  if (operand.empty()) {
    return false;
  }

  if (operand.front() == '[') {
    if (operand.size() >= 2 && operand.back() == ']') {
      const auto inner = operand.substr(1, operand.size() - 2);
      for (std::size_t position = 0; position < inner.size(); ++position) {
        if (inner[position] == '\\' && position + 1 < inner.size()) {
          if (!is_valid_escape(inner, position)) {
            return false;
          }

          ++position;
        } else if (inner[position] == '|' ||
                   (inner[position] == '-' && (position == inner.size() - 1 ||
                                               inner[position + 1] == ']'))) {
          return false;
        }
      }
    }

    return true;
  }

  if (operand.size() == 2 && operand[0] == '\\' &&
      SHORTHAND_CHARS.contains(operand[1])) {
    return true;
  }

  for (std::size_t position = 0; position < operand.size(); ++position) {
    if (operand[position] == '\\' && position + 1 < operand.size()) {
      ++position;
    } else if (operand[position] == '-' && position > 0 &&
               position + 1 < operand.size()) {
      return false;
    }
  }

  return true;
}

inline auto parse_operand(const std::string &operand,
                          std::bitset<128> &characters) -> bool {
  if (!is_valid_operand(operand)) {
    return false;
  }

  if (operand.size() >= 2 && operand.front() == '[' && operand.back() == ']') {
    const auto inner = operand.substr(1, operand.size() - 2);
    if (first_operator(inner, 0).first != std::string::npos) {
      return expand_set_ops(inner, characters);
    }
  }

  bool representable{true};
  parse_class_to_bitset(operand, 0, characters, representable);
  return representable;
}

inline auto expand_set_ops(const std::string &content, std::bitset<128> &result)
    -> bool {
  auto [op_pos, op_char] = first_operator(content, 0);
  if (op_pos == std::string::npos) {
    bool representable{true};
    parse_class_to_bitset(content, 0, result, representable);
    return representable;
  }

  if (!parse_operand(content.substr(0, op_pos), result)) {
    return false;
  }

  std::size_t position{op_pos};
  while (true) {
    // The scan that reaches every operator here reports it whole
    assert(position + 1 < content.size());
    assert(content[position + 1] == content[position]);
    // ECMA-262 writes a class set expression as a union, an intersection or a
    // subtraction, and chains an intersection only with further intersections
    // and a subtraction only with further subtractions, so a class naming two
    // kinds of operator names no set this can work out
    if (content[position] != op_char) {
      return false;
    }

    auto [next, unused] = first_operator(content, position += 2);
    std::bitset<128> operand_chars;
    if (!parse_operand(next != std::string::npos
                           ? content.substr(position, next - position)
                           : content.substr(position),
                       operand_chars)) {
      return false;
    }

    result =
        op_char == '-' ? (result & ~operand_chars) : (result & operand_chars);
    if (next == std::string::npos) {
      break;
    }

    position = next;
  }

  return true;
}

inline auto expand_char_class(const std::string &content)
    -> std::optional<std::string> {
  if (first_operator(content, 0).first == std::string::npos &&
      !has_nested_brackets(content)) {
    return "[" + content + "]";
  }

  std::bitset<128> result;
  if (!expand_set_ops(content, result)) {
    return std::nullopt;
  }

  return result.none() ? "(?!)" : bitset_to_class(result);
}

inline auto property_class(const std::string_view name, const bool negated)
    -> std::string {
  return std::string("\\") + (negated ? 'P' : 'p') + '{' + std::string{name} +
         '}';
}

inline auto translate_property(const std::string_view name, const bool negated)
    -> std::optional<std::string> {
  // ECMA-262 resolves a lone property value against the general category
  // before anything else, so naming that property outright means the same as
  // giving the value on its own
  auto value{name};
  bool general_category{false};
  for (const auto prefix : GENERAL_CATEGORY_PREFIXES) {
    if (value.starts_with(prefix)) {
      value.remove_prefix(prefix.size());
      general_category = true;
      break;
    }
  }

  for (const auto &[prop_name, pcre_name] : UNICODE_PROPERTY_MAP) {
    if (value == prop_name) {
      return property_class(pcre_name, negated);
    }
  }

  if (general_category) {
    return property_class(value, negated);
  }

  return std::nullopt;
}

inline auto is_escaped(const std::string &pattern, std::size_t index) -> bool {
  std::size_t count = 0;
  for (auto position = index; position > 0 && pattern[position - 1] == '\\';
       --position) {
    ++count;
  }

  return (count % 2) == 1;
}

// Whether the closing brace at the given position terminates a bounded
// quantifier, as opposed to standing for a literal brace character
inline auto closes_brace_quantifier(const std::string &pattern,
                                    std::size_t brace_position) -> bool {
  auto cursor{brace_position};
  bool has_digits{false};
  while (cursor > 0 && is_digit(pattern[cursor - 1])) {
    has_digits = true;
    --cursor;
  }

  if (cursor > 0 && pattern[cursor - 1] == ',') {
    --cursor;
    has_digits = false;
    while (cursor > 0 && is_digit(pattern[cursor - 1])) {
      has_digits = true;
      --cursor;
    }
  }

  return has_digits && cursor > 0 && pattern[cursor - 1] == '{' &&
         !is_escaped(pattern, cursor - 1);
}

struct ShorthandExpansion {
  char escape;
  std::string_view inside_class;
  std::string_view outside_class;
};

// clang-format off
constexpr std::array<ShorthandExpansion, 8> SHORTHAND_EXPANSIONS{{
    {.escape = 'd', .inside_class = "0-9", .outside_class = "[0-9]"},
    {.escape = 'D', .inside_class = "", .outside_class = "[^0-9]"},
    {.escape = 'w', .inside_class = "a-zA-Z0-9_", .outside_class = "[a-zA-Z0-9_]"},
    {.escape = 'W', .inside_class = "", .outside_class = "[^a-zA-Z0-9_]"},
    {.escape = 's', .inside_class = R"(\t\v\f \x{00A0}\x{FEFF}\p{Zs}\n\r\x{2028}\x{2029})",
     .outside_class = R"([\t\v\f \x{00A0}\x{FEFF}\p{Zs}\n\r\x{2028}\x{2029}])"},
    {.escape = 'S', .inside_class = "", .outside_class = R"([^\t\v\f \x{00A0}\x{FEFF}\p{Zs}\n\r\x{2028}\x{2029}])"},
    {.escape = 'b', .inside_class = "", .outside_class = R"((?:(?<![a-zA-Z0-9_])(?=[a-zA-Z0-9_])|(?<=[a-zA-Z0-9_])(?![a-zA-Z0-9_])))"},
    {.escape = 'B', .inside_class = "", .outside_class = R"((?:(?<=[a-zA-Z0-9_])(?=[a-zA-Z0-9_])|(?<![a-zA-Z0-9_])(?![a-zA-Z0-9_])))"},
}};
// clang-format on

inline auto find_shorthand(char escape) -> const ShorthandExpansion * {
  for (const auto &expansion : SHORTHAND_EXPANSIONS) {
    if (expansion.escape == escape) {
      return &expansion;
    }
  }

  return nullptr;
}

} // namespace

// The result of translating a permissive dialect pattern into
// PCRE2-compatible form
struct PermissiveResult {
  // True if the input pattern is strict ECMA-262.
  bool ecma_valid;
  // The PCRE2-compatible transformed pattern, if any.
  std::optional<std::string> transformed;
};

// Character classes nest through set operations and the expansion below is
// recursive, so a pattern that nests past this many levels is rejected up front
// to keep the recursion from overflowing the stack on attacker-controlled input
constexpr std::size_t MAXIMUM_CLASS_DEPTH{64};

inline auto exceeds_class_depth(const std::string &pattern) -> bool {
  std::size_t depth{0};
  for (std::size_t position = 0; position < pattern.size(); ++position) {
    if (pattern[position] == '\\') {
      // Skip the escaped character so an escaped bracket does not open a class
      position += 1;
      continue;
    }

    if (pattern[position] == '[') {
      depth += 1;
      if (depth > MAXIMUM_CLASS_DEPTH) {
        return true;
      }
    } else if (pattern[position] == ']' && depth > 0) {
      depth -= 1;
    }
  }

  return false;
}

// A group opener, which this dialect allows only in the forms the
// specification names (RFC 9485 Section 3)
inline auto check_group_opener(const std::string &pattern,
                               const std::size_t position, bool &ecma_valid)
    -> void {
  // (*...) backtracking control verbs
  if (pattern[position + 1] == '*') {
    ecma_valid = false;
  }
  // (?X...): ECMA only allows (?:  (?=  (?!  (?<=  (?<!  (?<name>
  if (pattern[position + 1] == '?' && position + 2 < pattern.size()) {
    const char third = pattern[position + 2];
    bool valid_extension{third == ':' || third == '=' || third == '!'};
    if (!valid_extension && third == '<' && position + 3 < pattern.size()) {
      const char fourth = pattern[position + 3];
      valid_extension =
          fourth == '=' || fourth == '!' || (fourth >= 'a' && fourth <= 'z') ||
          (fourth >= 'A' && fourth <= 'Z') || fourth == '_' || fourth == '$';
    }
    if (!valid_extension) {
      ecma_valid = false;
    }
  }
}

// A `\uXXXX` escape, which this dialect spells as `\x{XXXX}`. Answers
// whether it consumed the escape (RFC 9485 Section 3)
inline auto translate_unicode_escape(const std::string &pattern,
                                     std::size_t &position, std::string &result)
    -> bool {
  if (pattern[position + 2] == '{') {
    result += "\\x{";
    for (position += 3; position < pattern.size() && pattern[position] != '}';
         ++position) {
      result += pattern[position];
    }

    if (position < pattern.size()) {
      result += '}';
    }

    return true;
  }

  if (position + 5 < pattern.size() && all_hex(pattern, position + 2, 4)) {
    result += "\\x{" + pattern.substr(position + 2, 4) + '}';
    position += 5;
    return true;
  }

  return false;
}

// A `\p{...}` or `\P{...}` property escape (RFC 9485 Section 3)
inline auto translate_property_escape(const std::string &pattern,
                                      std::size_t &position, const char current,
                                      const char next, std::string &result)
    -> void {
  const auto start = position;
  std::string name;
  for (position += 3; position < pattern.size() && pattern[position] != '}';
       ++position) {
    name += pattern[position];
  }

  if (position < pattern.size()) {
    if (auto translated = translate_property(name, next == 'P')) {
      result += *translated;
    } else {
      result += pattern.substr(start, position - start + 1);
    }
  } else {
    position = start;
    result += current;
  }
}

inline auto translate_permissive(const std::string &pattern)
    -> PermissiveResult {
  if (exceeds_class_depth(pattern)) {
    return {.ecma_valid = false, .transformed = std::nullopt};
  }

  std::string result;
  result.reserve(pattern.size() * 2);
  bool in_class = false;
  bool ecma_valid = true;

  for (std::size_t position = 0; position < pattern.size(); ++position) {
    const char current = pattern[position];

    // PCRE-only group constructs that are not part of ECMA-262
    if (current == '(' && !is_escaped(pattern, position) && !in_class &&
        position + 1 < pattern.size()) {
      check_group_opener(pattern, position, ecma_valid);
    }

    // PCRE-only possessive quantifiers: *+ ++ ?+ {n,m}+
    if (current == '+' && position > 0 && !in_class) {
      const char prev = pattern[position - 1];
      if (!is_escaped(pattern, position - 1) &&
          (prev == '*' || prev == '+' || prev == '?' ||
           (prev == '}' && closes_brace_quantifier(pattern, position - 1)))) {
        ecma_valid = false;
      }
    }

    if (current == '[' && !is_escaped(pattern, position) && !in_class) {
      // Find end both ways and check which applies
      const auto simple_end = find_bracket_end(pattern, position + 1, false);
      const auto nested_end = find_bracket_end(pattern, position + 1, true);

      const auto nested_content =
          pattern.substr(position + 1, nested_end - position - 2);

      // POSIX-style character classes like [[:alpha:]] are PCRE-only.
      // We mark the pattern non-ECMA but still emit the brackets verbatim
      // through the standard-class path so PCRE2 interprets them at match
      // time.
      const bool is_posix_class =
          nested_content.size() >= 4 && nested_content[0] == '[' &&
          nested_content[1] == ':' && nested_content.ends_with(":]");
      if (is_posix_class) {
        ecma_valid = false;
      }

      // Check for v-flag operators in nested content
      const bool nested_has_ops =
          nested_content.contains("--") || nested_content.contains("&&");

      // Check if nested content starts with a nested bracket
      // This indicates true v-flag nested class syntax like [[a-z]...]
      const bool starts_with_nested =
          !nested_content.empty() && nested_content[0] == '[';

      // Check if the character after the simple bracket end continues
      // the class with more v-flag syntax (another nested class or outer
      // closing bracket). This distinguishes true v-flag nesting like
      // [[a-z][A-Z]] from a literal [ inside a standard class like [[(]
      const bool after_simple_continues_class =
          simple_end < pattern.size() &&
          (pattern[simple_end] == '[' || pattern[simple_end] == ']');

      // Use v-flag mode if:
      // 1. Nested content has v-flag operators (-- or &&), OR
      // 2. Content starts with [ (indicating v-flag nested class syntax)
      //    AND the ends differ AND the class continues after simple end
      const bool use_v_flag =
          !is_posix_class &&
          (nested_has_ops || (starts_with_nested && simple_end != nested_end &&
                              after_simple_continues_class));

      if (use_v_flag) {
        const auto expanded = expand_char_class(nested_content);
        if (!expanded) {
          return {.ecma_valid = false, .transformed = std::nullopt};
        }

        result += *expanded;
        position = nested_end - 1;
        continue;
      }

      // No v-flag syntax - use standard mode
      // This handles standard patterns like [^!*,;{}[\]~\n] where [ is literal
      in_class = true;
    } else if (current == ']' && !is_escaped(pattern, position)) {
      in_class = false;
    }

    if (current != '\\' || position + 1 >= pattern.size()) {
      result += current;
      continue;
    }

    const char next = pattern[position + 1];
    if (std::string_view{"\\[]^$"}.contains(next)) {
      result += current;
      result += next;
      ++position;
      continue;
    }

    if ((next == 'u' && position + 2 < pattern.size()) &&
        translate_unicode_escape(pattern, position, result)) {
      continue;
    }

    // Named backreference \k<name> (ECMA-262 since 2018)
    if (next == 'k' && position + 2 < pattern.size() &&
        pattern[position + 2] == '<') {
      result += "\\k<";
      const auto name_start = position + 3;
      position = name_start;
      while (position < pattern.size() && pattern[position] != '>') {
        result += pattern[position];
        ++position;
      }
      // Reject unterminated \k<name or empty name \k<>
      if (position >= pattern.size() || position == name_start) {
        return {.ecma_valid = false, .transformed = std::nullopt};
      }
      result += '>';
      continue;
    }

    if ((next == 'p' || next == 'P') && position + 2 < pattern.size() &&
        pattern[position + 2] == '{') {
      translate_property_escape(pattern, position, current, next, result);
      continue;
    }

    if (const auto *expansion = find_shorthand(next)) {
      if (in_class && expansion->inside_class.empty()) {
        result += std::string{current} + next;
      } else {
        result += in_class ? expansion->inside_class : expansion->outside_class;
      }

      ++position;
    } else {
      // Escape sequences that are not valid in ECMA-262 strict mode
      constexpr std::string_view ECMA_REMAINING_ESCAPES{"tnrfvcx0"};
      const bool is_ecma_escape{ECMA_REMAINING_ESCAPES.contains(next) ||
                                V_FLAG_SYNTAX.contains(next) ||
                                (next >= '1' && next <= '9')};
      if (!is_ecma_escape) {
        ecma_valid = false;
      }
      result += current;
    }
  }

  return {.ecma_valid = ecma_valid, .transformed = std::move(result)};
}

} // namespace sourcemeta::core

#endif
