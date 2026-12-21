#include <sourcemeta/core/semver.h>
#include <sourcemeta/core/text.h>

#include <algorithm> // std::min
#include <limits>    // std::numeric_limits
#include <optional>  // std::optional, std::nullopt
#include <string>    // std::string

namespace {

auto is_identifier_character(const char character) -> bool {
  return sourcemeta::core::is_alphanum(character) || character == '-';
}

constexpr auto UINT64_MAX_VALUE = std::numeric_limits<std::uint64_t>::max();
constexpr auto UINT64_MAX_DIV_10 = UINT64_MAX_VALUE / 10;
constexpr auto UINT64_MAX_MOD_10 = UINT64_MAX_VALUE % 10;

enum class NumericParseResult : std::uint8_t { Success, Invalid, Overflow };

auto parse_numeric_identifier(const std::string_view input,
                              std::size_t &position, std::uint64_t &result)
    -> NumericParseResult {
  if (position >= input.size() ||
      !sourcemeta::core::is_digit(input[position])) {
    return NumericParseResult::Invalid;
  }

  if (input[position] == '0' && position + 1 < input.size() &&
      sourcemeta::core::is_digit(input[position + 1])) {
    return NumericParseResult::Invalid;
  }

  std::uint64_t value = 0;
  while (position < input.size() &&
         sourcemeta::core::is_digit(input[position])) {
    const auto digit = static_cast<std::uint64_t>(input[position] - '0');
    if (value > UINT64_MAX_DIV_10 ||
        (value == UINT64_MAX_DIV_10 && digit > UINT64_MAX_MOD_10)) {
      return NumericParseResult::Overflow;
    }

    value = (value * 10) + digit;
    ++position;
  }

  result = value;
  return NumericParseResult::Success;
}

auto validate_pre_release_identifier(const std::string_view identifier)
    -> bool {
  if (identifier.empty()) {
    return false;
  }

  bool has_non_digit = false;
  for (const auto character : identifier) {
    if (!is_identifier_character(character)) {
      return false;
    }

    if (!sourcemeta::core::is_digit(character)) {
      has_non_digit = true;
    }
  }

  if (!has_non_digit && identifier.size() > 1 && identifier[0] == '0') {
    return false;
  }

  return true;
}

auto validate_build_identifier(const std::string_view identifier) -> bool {
  if (identifier.empty()) {
    return false;
  }

  for (const auto character : identifier) {
    if (!is_identifier_character(character)) {
      return false;
    }
  }

  return true;
}

template <auto Validator>
auto validate_dot_separated(const std::string_view input) -> bool {
  if (input.empty()) {
    return false;
  }

  std::size_t start = 0;
  // The end of the input stands in for the dot the last identifier lacks, so
  // the cursor passes it once every identifier has been read
  while (start <= input.size()) {
    const auto dot_position = input.find('.', start);
    if (!Validator(input.substr(start, dot_position - start))) {
      return false;
    }

    start = std::min(dot_position, input.size()) + 1;
  }

  return true;
}

struct IdentifierInfo {
  bool is_numeric;
  bool overflowed;
  std::uint64_t numeric_value;
};

auto classify_identifier(const std::string_view identifier) noexcept
    -> IdentifierInfo {
  std::uint64_t value = 0;
  for (const auto character : identifier) {
    if (!sourcemeta::core::is_digit(character)) {
      return {.is_numeric = false, .overflowed = false, .numeric_value = 0};
    }

    const auto digit = static_cast<std::uint64_t>(character - '0');
    if (value > UINT64_MAX_DIV_10 ||
        (value == UINT64_MAX_DIV_10 && digit > UINT64_MAX_MOD_10)) {
      return {.is_numeric = true, .overflowed = true, .numeric_value = 0};
    }

    value = (value * 10) + digit;
  }

  return {.is_numeric = true, .overflowed = false, .numeric_value = value};
}

auto compare_pre_release(const std::string_view left,
                         const std::string_view right) noexcept -> int {
  if (left.empty() && right.empty()) {
    return 0;
  }

  if (left.empty()) {
    return 1;
  }

  if (right.empty()) {
    return -1;
  }

  std::size_t left_position = 0;
  std::size_t right_position = 0;

  // The end of each input stands in for the dot its last identifier lacks, so a
  // cursor passes it once that side has been read out
  while (left_position <= left.size() && right_position <= right.size()) {
    const auto left_dot = left.find('.', left_position);
    const auto right_dot = right.find('.', right_position);

    const auto left_identifier =
        left.substr(left_position, left_dot - left_position);
    const auto right_identifier =
        right.substr(right_position, right_dot - right_position);

    const auto left_info = classify_identifier(left_identifier);
    const auto right_info = classify_identifier(right_identifier);

    if (left_info.is_numeric && right_info.is_numeric) {
      if (left_info.overflowed || right_info.overflowed) {
        if (left_identifier.size() != right_identifier.size()) {
          return left_identifier.size() < right_identifier.size() ? -1 : 1;
        }

        if (left_identifier < right_identifier) {
          return -1;
        }

        if (left_identifier > right_identifier) {
          return 1;
        }
      } else {
        if (left_info.numeric_value < right_info.numeric_value) {
          return -1;
        }

        if (left_info.numeric_value > right_info.numeric_value) {
          return 1;
        }
      }
    } else if (left_info.is_numeric) {
      return -1;
    } else if (right_info.is_numeric) {
      return 1;
    } else {
      if (left_identifier < right_identifier) {
        return -1;
      }

      if (left_identifier > right_identifier) {
        return 1;
      }
    }

    left_position = std::min(left_dot, left.size()) + 1;
    right_position = std::min(right_dot, right.size()) + 1;
  }

  // SemVer §11.4.4: "A larger set of pre-release fields has a higher precedence
  // than a smaller set, if all of the preceding identifiers are equal", so the
  // side that runs out of identifiers first is the lower of the two
  if (left_position > left.size() && right_position > right.size()) {
    return 0;
  }

  return left_position > left.size() ? -1 : 1;
}

// A core number runs up to the dot that separates it from the next. The loose
// reading also lets it run up to the pre-release, the build, or the end of the
// version itself, which is what stands in for the parts that never arrived
auto can_end_core_without_dot(const std::string_view input,
                              const std::size_t position) -> bool {
  return position >= input.size() || input[position] == '-' ||
         input[position] == '+';
}

template <bool ShouldThrow, bool Loose>
auto parse_semver(const std::string_view input, std::uint64_t &major,
                  std::uint64_t &minor, std::uint64_t &patch,
                  std::string_view &pre_release, std::string_view &build)
    -> bool {
  std::size_t position = 0;

  if constexpr (Loose) {
    if (position < input.size() &&
        (input[position] == 'v' || input[position] == 'V')) {
      ++position;
    }
  }

  const auto major_result = parse_numeric_identifier(input, position, major);
  if (major_result == NumericParseResult::Overflow) {
    if constexpr (ShouldThrow) {
      throw sourcemeta::core::SemVerOverflowError(position + 1);
    } else {
      return false;
    }
  }

  if (major_result == NumericParseResult::Invalid) {
    if constexpr (ShouldThrow) {
      throw sourcemeta::core::SemVerParseError(position + 1);
    } else {
      return false;
    }
  }

  if (position < input.size() && input[position] == '.') {
    ++position;

    const auto minor_result = parse_numeric_identifier(input, position, minor);
    if (minor_result == NumericParseResult::Overflow) {
      if constexpr (ShouldThrow) {
        throw sourcemeta::core::SemVerOverflowError(position + 1);
      } else {
        return false;
      }
    }

    if (minor_result == NumericParseResult::Invalid) {
      if constexpr (ShouldThrow) {
        throw sourcemeta::core::SemVerParseError(position + 1);
      } else {
        return false;
      }
    }

    if (position < input.size() && input[position] == '.') {
      ++position;

      const auto patch_result =
          parse_numeric_identifier(input, position, patch);
      if (patch_result == NumericParseResult::Overflow) {
        if constexpr (ShouldThrow) {
          throw sourcemeta::core::SemVerOverflowError(position + 1);
        } else {
          return false;
        }
      }

      if (patch_result == NumericParseResult::Invalid) {
        if constexpr (ShouldThrow) {
          throw sourcemeta::core::SemVerParseError(position + 1);
        } else {
          return false;
        }
      }
    } else {
      if constexpr (Loose) {
        if (!can_end_core_without_dot(input, position)) {
          if constexpr (ShouldThrow) {
            throw sourcemeta::core::SemVerParseError(position + 1);
          } else {
            return false;
          }
        }
      } else if constexpr (ShouldThrow) {
        throw sourcemeta::core::SemVerParseError(position + 1);
      } else {
        return false;
      }
    }
  } else {
    if constexpr (Loose) {
      if (!can_end_core_without_dot(input, position)) {
        if constexpr (ShouldThrow) {
          throw sourcemeta::core::SemVerParseError(position + 1);
        } else {
          return false;
        }
      }
    } else if constexpr (ShouldThrow) {
      throw sourcemeta::core::SemVerParseError(position + 1);
    } else {
      return false;
    }
  }

  if (position < input.size() && input[position] == '-') {
    ++position;
    const auto start = position;
    while (position < input.size() && input[position] != '+') {
      ++position;
    }

    // The scan above keeps the bounds within the input, so build the view
    // directly to keep this path non-throwing
    pre_release = std::string_view{input.data() + start, position - start};
    if (!validate_dot_separated<validate_pre_release_identifier>(pre_release)) {
      if constexpr (ShouldThrow) {
        throw sourcemeta::core::SemVerParseError(start + 1);
      } else {
        return false;
      }
    }
  }

  if (position < input.size() && input[position] == '+') {
    ++position;
    const auto start = position;
    position = input.size();

    build = std::string_view{input.data() + start, position - start};
    if (!validate_dot_separated<validate_build_identifier>(build)) {
      if constexpr (ShouldThrow) {
        throw sourcemeta::core::SemVerParseError(start + 1);
      } else {
        return false;
      }
    }
  }

  if (position == input.size()) {
    return true;
  }

  if constexpr (ShouldThrow) {
    throw sourcemeta::core::SemVerParseError(position + 1);
  } else {
    return false;
  }
}

} // namespace

namespace sourcemeta::core {

SemVer::SemVer(const std::string_view input, const Mode mode) {
  if (mode == Mode::Loose) {
    parse_semver<true, true>(input, this->major_, this->minor_, this->patch_,
                             this->pre_release_, this->build_);
  } else {
    parse_semver<true, false>(input, this->major_, this->minor_, this->patch_,
                              this->pre_release_, this->build_);
  }
}

auto SemVer::from(const std::string_view input, const Mode mode) noexcept
    -> std::optional<SemVer> {
  SemVer result;
  bool success = false;

  if (mode == Mode::Loose) {
    success = parse_semver<false, true>(input, result.major_, result.minor_,
                                        result.patch_, result.pre_release_,
                                        result.build_);
  } else {
    success = parse_semver<false, false>(input, result.major_, result.minor_,
                                         result.patch_, result.pre_release_,
                                         result.build_);
  }

  if (success) {
    return result;
  }

  return std::nullopt;
}

auto SemVer::operator<(const SemVer &other) const noexcept -> bool {
  if (this->major_ != other.major_) {
    return this->major_ < other.major_;
  }

  if (this->minor_ != other.minor_) {
    return this->minor_ < other.minor_;
  }

  if (this->patch_ != other.patch_) {
    return this->patch_ < other.patch_;
  }

  return compare_pre_release(this->pre_release_, other.pre_release_) < 0;
}

auto SemVer::to_string() const -> std::string {
  std::string result;
  digits_append(result, this->major_);
  result += '.';
  digits_append(result, this->minor_);
  result += '.';
  digits_append(result, this->patch_);

  if (!this->pre_release_.empty()) {
    result += '-';
    result.append(this->pre_release_.data(), this->pre_release_.size());
  }

  if (!this->build_.empty()) {
    result += '+';
    result.append(this->build_.data(), this->build_.size());
  }

  return result;
}

} // namespace sourcemeta::core
