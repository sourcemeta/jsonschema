#include <sourcemeta/core/numeric_decimal.h>
#include <sourcemeta/core/numeric_error.h>
#include <sourcemeta/core/numeric_parse.h>
#include <sourcemeta/core/numeric_util.h>

#include "big_coefficient.h"

#if defined(__APPLE__)
#include <xlocale.h> // locale_t, newlocale, LC_ALL_MASK, strtof_l
#endif

#include <array>        // std::array
#include <bit>          // std::bit_width, std::countr_zero
#include <cassert>      // assert
#include <charconv>     // std::to_chars, std::from_chars
#include <cmath>        // std::isfinite, std::isnan, std::isinf, std::abs,
                        // std::frexp, std::ldexp, std::signbit, HUGE_VALF
#include <cstddef>      // std::size_t
#include <cstring>      // std::strlen
#include <iomanip>      // std::setprecision
#include <limits>       // std::numeric_limits
#include <locale>       // std::locale
#include <optional>     // std::optional, std::nullopt
#include <sstream>      // std::ostringstream
#include <string>       // std::string, std::to_string
#include <string_view>  // std::string_view
#include <system_error> // std::errc
#include <utility>      // std::cmp_greater, std::cmp_less_equal, std::move
#include <vector>       // std::vector

#if defined(__APPLE__)
#include <cerrno> // errno, ERANGE
#include <cfenv>  // std::fegetround, std::fesetround, FE_TONEAREST
#endif

namespace {

// Stripping no more than a given number of digits lets a caller climb to an
// exponent it must not pass
auto strip_trailing_zeros(
    std::int64_t &coefficient, std::int32_t &exponent,
    std::int32_t maximum = std::numeric_limits<std::int32_t>::max()) -> void {
  if (coefficient == 0) {
    return;
  }

  // The exponent is already clamped to the representable range at parse time,
  // so a strip is only performed when the exponent can absorb the matching
  // increment. Otherwise the increment would overflow, and dividing the
  // coefficient without it would change the represented value
  constexpr std::int32_t MAXIMUM{std::numeric_limits<std::int32_t>::max()};
  constexpr std::int64_t POWER_OF_10_16 = 10000000000000000LL;
  if (exponent <= MAXIMUM - 16 && maximum >= 16 &&
      coefficient % POWER_OF_10_16 == 0) {
    coefficient /= POWER_OF_10_16;
    exponent += 16;
    maximum -= 16;
  }

  if (exponent <= MAXIMUM - 8 && maximum >= 8 && coefficient % 100000000 == 0) {
    coefficient /= 100000000;
    exponent += 8;
    maximum -= 8;
  }

  if (exponent <= MAXIMUM - 4 && maximum >= 4 && coefficient % 10000 == 0) {
    coefficient /= 10000;
    exponent += 4;
    maximum -= 4;
  }

  if (exponent <= MAXIMUM - 2 && maximum >= 2 && coefficient % 100 == 0) {
    coefficient /= 100;
    exponent += 2;
    maximum -= 2;
  }

  if (exponent <= MAXIMUM - 1 && maximum >= 1 && coefficient % 10 == 0) {
    coefficient /= 10;
    exponent += 1;
    maximum -= 1;
  }
}

// Multiply a magnitude held as base-10 digits, least significant first, by a
// small factor in place
auto multiply_decimal_digits(std::vector<std::uint8_t> &digits,
                             const unsigned factor) -> void {
  unsigned carry{0};
  for (auto &digit : digits) {
    const unsigned product{(digit * factor) + carry};
    digit = static_cast<std::uint8_t>(product % 10);
    carry = product / 10;
  }

  while (carry > 0) {
    digits.push_back(static_cast<std::uint8_t>(carry % 10));
    carry /= 10;
  }
}

// Build the exact decimal string of a finite, non-zero magnitude. Every finite
// double is a dyadic rational, so its exact value has a finite decimal
// expansion recovered from the integer mantissa and the binary exponent
auto exact_magnitude_to_decimal_string(const double magnitude) -> std::string {
  int fraction_exponent{0};
  const double fraction{std::frexp(magnitude, &fraction_exponent)};
  // The fraction lies in [0.5, 1), so scaling it by 2^53 yields the exact
  // integer mantissa
  std::uint64_t mantissa{static_cast<std::uint64_t>(std::ldexp(fraction, 53))};
  std::int32_t binary_exponent{static_cast<std::int32_t>(fraction_exponent) -
                               53};

  // Dropping trailing zero bits keeps the following multiplications short and
  // avoids emitting spurious trailing decimal zeros. A zero is answered by the
  // one caller before it reaches here, so a bit is always left standing
  assert(mantissa != 0);
  while ((mantissa & 1U) == 0) {
    mantissa >>= 1U;
    binary_exponent += 1;
  }

  std::vector<std::uint8_t> digits;
  for (std::uint64_t remaining{mantissa}; remaining > 0; remaining /= 10) {
    digits.push_back(static_cast<std::uint8_t>(remaining % 10));
  }

  std::int32_t fractional_length{0};
  if (binary_exponent >= 0) {
    for (std::int32_t index = 0; index < binary_exponent; index += 1) {
      multiply_decimal_digits(digits, 2);
    }
  } else {
    fractional_length = -binary_exponent;
    for (std::int32_t index = 0; index < fractional_length; index += 1) {
      multiply_decimal_digits(digits, 5);
    }
  }

  std::string coefficient;
  coefficient.reserve(digits.size());
  for (std::size_t index = digits.size(); index > 0; index -= 1) {
    coefficient.push_back(static_cast<char>('0' + digits[index - 1]));
  }

  if (fractional_length == 0) {
    return coefficient;
  }

  const auto fractional{static_cast<std::size_t>(fractional_length)};
  if (coefficient.size() > fractional) {
    const std::size_t split{coefficient.size() - fractional};
    return coefficient.substr(0, split) + "." + coefficient.substr(split);
  }

  return "0." + std::string(fractional - coefficient.size(), '0') + coefficient;
}

template <typename FloatingPointType>
  requires std::is_floating_point_v<FloatingPointType>
auto floating_point_to_string(const FloatingPointType value) -> std::string {
  std::ostringstream stream;
  // The written form this module reads back carries a point, so the stream
  // states the separator rather than taking the one the running locale names
  stream.imbue(std::locale::classic());
  stream << std::setprecision(
                std::numeric_limits<FloatingPointType>::max_digits10)
         << value;
  return stream.str();
}

struct ParsedDecimal {
  std::int64_t coefficient;
  std::uint64_t coefficient_high;
  std::int32_t exponent;
  std::uint8_t flags;
};

auto parse_digit_payload(const char *cursor, std::size_t count)
    -> std::optional<std::int64_t> {
  // The diagnostic payload of a NaN is a sequence of digits, so a non-digit
  // byte makes the whole token invalid rather than being silently accepted. The
  // storage holds every digit the whole width of the coefficient reaches, and
  // one longer than that is refused rather than brought within it, since a
  // payload standing for a number the input never named is one no caller could
  // tell apart from one it did. The General Decimal Arithmetic Specification
  // asks for the same of a payload longer than the precision allows, which the
  // corpus spells out in row dqbas725 of dqBasic.decTest
  constexpr auto MAXIMUM{std::numeric_limits<std::uint64_t>::max()};
  std::uint64_t payload = 0;
  for (std::size_t index = 0; index < count; index++) {
    if (cursor[index] < '0' || cursor[index] > '9') {
      return std::nullopt;
    }

    const auto digit = static_cast<std::uint64_t>(cursor[index] - '0');
    if (payload > (MAXIMUM - digit) / 10) {
      return std::nullopt;
    }

    payload = (payload * 10) + digit;
  }

  return static_cast<std::int64_t>(payload);
}

auto parse_special(const char *input, std::size_t length)
    -> std::optional<ParsedDecimal> {
  ParsedDecimal result{
      .coefficient = 0, .coefficient_high = 0, .exponent = 0, .flags = 0};
  const char *cursor = input;
  std::uint8_t sign_flag = 0;

  if (length > 0 && (*cursor == '-' || *cursor == '+')) {
    if (*cursor == '-') {
      sign_flag = FLAG_SIGN;
    }

    cursor++;
  }

  auto remaining = length - static_cast<std::size_t>(cursor - input);

  if (remaining >= 3 && (cursor[0] == 'N' || cursor[0] == 'n') &&
      (cursor[1] == 'a' || cursor[1] == 'A') &&
      (cursor[2] == 'N' || cursor[2] == 'n')) {
    const auto payload{parse_digit_payload(cursor + 3, remaining - 3)};
    if (!payload.has_value()) {
      return std::nullopt;
    }

    result.flags = FLAG_NAN | sign_flag;
    result.exponent = 0;
    result.coefficient_high = 0;
    result.coefficient = payload.value();
    return result;
  }

  if (remaining >= 4 && (cursor[0] == 's' || cursor[0] == 'S') &&
      (cursor[1] == 'N' || cursor[1] == 'n') &&
      (cursor[2] == 'a' || cursor[2] == 'A') &&
      (cursor[3] == 'N' || cursor[3] == 'n')) {
    const auto payload{parse_digit_payload(cursor + 4, remaining - 4)};
    if (!payload.has_value()) {
      return std::nullopt;
    }

    result.flags = FLAG_NAN | FLAG_SNAN | sign_flag;
    result.exponent = 0;
    result.coefficient_high = 0;
    result.coefficient = payload.value();
    return result;
  }

  if (remaining >= 3 && (cursor[0] == 'I' || cursor[0] == 'i') &&
      (cursor[1] == 'n' || cursor[1] == 'N') &&
      (cursor[2] == 'f' || cursor[2] == 'F') &&
      (remaining == 3 ||
       (remaining == 8 && (cursor[3] == 'i' || cursor[3] == 'I') &&
        (cursor[4] == 'n' || cursor[4] == 'N') &&
        (cursor[5] == 'i' || cursor[5] == 'I') &&
        (cursor[6] == 't' || cursor[6] == 'T') &&
        (cursor[7] == 'y' || cursor[7] == 'Y')))) {
    result.flags = FLAG_INFINITE | sign_flag;
    result.coefficient = 0;
    result.exponent = 0;
    result.coefficient_high = 0;
    return result;
  }

  return std::nullopt;
}

auto parse_decimal_string(const char *input, std::size_t length)
    -> ParsedDecimal {
  const auto special = parse_special(input, length);
  if (special.has_value()) {
    return special.value();
  }

  ParsedDecimal result{
      .coefficient = 0, .coefficient_high = 0, .exponent = 0, .flags = 0};
  const char *cursor = input;
  const char *end = input + length;

  if (cursor < end && *cursor == '-') {
    result.flags = FLAG_SIGN;
    cursor++;
  } else if (cursor < end && *cursor == '+') {
    cursor++;
  }

  if (cursor >= end) {
    throw sourcemeta::core::DecimalParseError{};
  }

  // RFC 8259 section 6 permits numbers of arbitrary magnitude and precision, so
  // every significant digit must be retained to build the coefficient exactly.
  // The inline buffer keeps the common case allocation-free, and inputs longer
  // than it spill into a heap buffer sized to the remaining input so that the
  // digit reads below can never run past the storage
  std::array<char, 1024> inline_digit_buffer{};
  std::vector<char> heap_digit_buffer;
  char *digit_buffer = inline_digit_buffer.data();
  const auto maximum_digits = static_cast<std::size_t>(end - cursor);
  if (maximum_digits > inline_digit_buffer.size()) {
    heap_digit_buffer.resize(maximum_digits);
    digit_buffer = heap_digit_buffer.data();
  }

  std::uint32_t digit_count_total = 0;
  std::int32_t decimal_offset = -1;
  bool has_digit = false;

  while (cursor < end) {
    if (*cursor >= '0' && *cursor <= '9') {
      digit_buffer[digit_count_total] = *cursor;
      digit_count_total++;
      has_digit = true;
    } else if (*cursor == '.') {
      if (decimal_offset >= 0) {
        throw sourcemeta::core::DecimalParseError{};
      }

      decimal_offset = static_cast<std::int32_t>(digit_count_total);
    } else if (*cursor == 'e' || *cursor == 'E') {
      cursor++;
      break;
    } else {
      throw sourcemeta::core::DecimalParseError{};
    }

    cursor++;
  }

  if (!has_digit) {
    throw sourcemeta::core::DecimalParseError{};
  }

  std::int64_t exponent_suffix_64 = 0;
  // A digit was read above, so the cursor stands past whatever it read and
  // there is a character behind it to look at
  assert(cursor > input);
  bool has_exponent_marker = *(cursor - 1) == 'e' || *(cursor - 1) == 'E';
  if (decimal_offset < 0 && !has_exponent_marker) {
    result.flags |= FLAG_INTEGER_LITERAL;
  }
  if (cursor < end) {
    bool is_exponent_negative = false;
    if (*cursor == '-') {
      is_exponent_negative = true;
      cursor++;
    } else if (*cursor == '+') {
      cursor++;
    }

    bool has_exponent_digit = false;
    while (cursor < end && *cursor >= '0' && *cursor <= '9') {
      exponent_suffix_64 = (exponent_suffix_64 * 10) + (*cursor - '0');
      has_exponent_digit = true;
      cursor++;
      if (exponent_suffix_64 > 4000000000LL) {
        while (cursor < end && *cursor >= '0' && *cursor <= '9') {
          cursor++;
        }

        break;
      }
    }

    if (!has_exponent_digit) {
      throw sourcemeta::core::DecimalParseError{};
    }

    if (cursor < end) {
      throw sourcemeta::core::DecimalParseError{};
    }

    if (is_exponent_negative) {
      exponent_suffix_64 = -exponent_suffix_64;
    }

  } else if (has_exponent_marker) {
    throw sourcemeta::core::DecimalParseError{};
  }

  // Combine the explicit exponent with the fractional-digit adjustment in a
  // wider type, so an extreme exponent suffix cannot underflow or overflow a
  // narrow integer (undefined behaviour)
  std::int64_t exponent_64 = exponent_suffix_64;
  if (decimal_offset >= 0) {
    exponent_64 -= static_cast<std::int64_t>(digit_count_total) -
                   static_cast<std::int64_t>(decimal_offset);
  }

  // A trailing zero in the coefficient is worth one step of the exponent, so a
  // spelling that sits below the range the storage holds can still name a value
  // inside it. Those steps are taken before the range is judged, which is what
  // lets every spelling this module emits be read back
  while (exponent_64 < static_cast<std::int64_t>(
                           std::numeric_limits<std::int32_t>::min()) &&
         digit_count_total > 1 && digit_buffer[digit_count_total - 1] == '0') {
    digit_count_total--;
    exponent_64++;
  }

  // RFC 8259 section 6 permits an implementation to limit the range it accepts.
  // An exponent still past what the storage holds is refused rather than
  // brought within it, since that would stand for a value the input never named
  // and no caller could tell apart from one it did
  if (exponent_64 >
          static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) ||
      exponent_64 <
          static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min())) {
    throw sourcemeta::core::DecimalParseError{};
  }

  result.exponent = static_cast<std::int32_t>(exponent_64);

  std::uint32_t leading_zeros = 0;
  while (leading_zeros < digit_count_total - 1 &&
         digit_buffer[leading_zeros] == '0') {
    leading_zeros++;
  }

  auto significant_digits = digit_count_total - leading_zeros;

  if (significant_digits <= 18) {
    result.coefficient = static_cast<std::int64_t>(
        fold_digits(digit_buffer + leading_zeros, significant_digits));
  } else if (significant_digits <= 36) {
    auto low_start = leading_zeros + significant_digits -
                     static_cast<std::uint32_t>(BASE_DIGITS);
    const auto low_word{
        fold_digits(digit_buffer + low_start,
                    leading_zeros + significant_digits - low_start)};
    const auto high_word{
        fold_digits(digit_buffer + leading_zeros, low_start - leading_zeros)};

    result.coefficient = static_cast<std::int64_t>(low_word);
    result.coefficient_high = high_word;
    result.flags |= FLAG_BIG;
  } else {
    auto big = BigCoefficient::from_digits(digit_buffer + leading_zeros,
                                           significant_digits);
    store_big_pointer(result.coefficient, std::move(big));
    result.coefficient_high = 0;
    result.flags |= static_cast<std::uint8_t>(FLAG_BIG | FLAG_HEAP);
  }

  return result;
}

// How far a power of five climbs before it outgrows a given significand. This
// only ever answers for a bound that is itself known at compile time, so it is
// immediate, which also keeps it out of the runtime image
consteval auto highest_power_of_five(const std::uint64_t limit)
    -> std::int64_t {
  std::int64_t power{0};
  std::uint64_t value{1};
  while (value <= limit / 5) {
    value *= 5;
    power++;
  }

  return power;
}

// IEEE 754-2019 Section 3.3: every finite value of a binary interchange format
// is an integral significand scaled by a power of two, where the significand
// fits the precision of the format and the scale stays inside the exponent
// range it reaches, the subnormal reach included. Requiring the significand to
// be odd leaves exactly one such decomposition, so a decimal has an exact
// counterpart precisely when its own odd decomposition clears these bounds,
// which are named after the properties the standard gives them rather than
// after the biased encoding they are stored in
template <typename FloatingPointType>
constexpr std::int64_t IEEE754_PRECISION{
    std::numeric_limits<FloatingPointType>::digits};

// The exponent of the least significant bit of the smallest subnormal
template <typename FloatingPointType>
constexpr std::int64_t IEEE754_MINIMUM_EXPONENT{
    std::numeric_limits<FloatingPointType>::min_exponent -
    IEEE754_PRECISION<FloatingPointType>};

// The exponent of the leading bit of the largest finite value
template <typename FloatingPointType>
constexpr std::int64_t IEEE754_MAXIMUM_EXPONENT{
    std::numeric_limits<FloatingPointType>::max_exponent - 1};

// The widest significand the format can hold
template <typename FloatingPointType>
constexpr std::uint64_t IEEE754_MAXIMUM_SIGNIFICAND{
    (static_cast<std::uint64_t>(1) << IEEE754_PRECISION<FloatingPointType>)-1};

// A power of ten carries a power of five, and five being odd means no scaling
// takes it back out, so the width of the significand bounds how far a positive
// exponent reaches
template <typename FloatingPointType>
constexpr std::int64_t MAXIMUM_POSITIVE_POWER{
    highest_power_of_five(IEEE754_MAXIMUM_SIGNIFICAND<FloatingPointType>)};

// Whether an odd significand scaled by a power of two is one of the values the
// format holds
template <typename FloatingPointType>
constexpr auto fits_binary_format(const std::uint64_t significand,
                                  const std::int64_t scale) -> bool {
  const auto width{static_cast<std::int64_t>(std::bit_width(significand))};
  // The leading bit is compared against the highest the format reaches without
  // forming their sum, which a scale near the limit of its own type would
  // otherwise overflow
  return width <= IEEE754_PRECISION<FloatingPointType> &&
         scale >= IEEE754_MINIMUM_EXPONENT<FloatingPointType> &&
         scale <= IEEE754_MAXIMUM_EXPONENT<FloatingPointType> - (width - 1);
}

// The powers of five that a positive exponent can call for before the
// significand of the widest format here runs out of room
constexpr std::array<std::uint64_t, 23> POWERS_OF_FIVE{{1ULL,
                                                        5ULL,
                                                        25ULL,
                                                        125ULL,
                                                        625ULL,
                                                        3125ULL,
                                                        15625ULL,
                                                        78125ULL,
                                                        390625ULL,
                                                        1953125ULL,
                                                        9765625ULL,
                                                        48828125ULL,
                                                        244140625ULL,
                                                        1220703125ULL,
                                                        6103515625ULL,
                                                        30517578125ULL,
                                                        152587890625ULL,
                                                        762939453125ULL,
                                                        3814697265625ULL,
                                                        19073486328125ULL,
                                                        95367431640625ULL,
                                                        476837158203125ULL,
                                                        2384185791015625ULL}};

static_assert(MAXIMUM_POSITIVE_POWER<double> <
              static_cast<std::int64_t>(POWERS_OF_FIVE.size()));

// Hands a positive exponent to an odd significand, refusing the product the
// significand cannot hold rather than letting it wrap
template <typename FloatingPointType>
auto scale_by_positive_power(std::uint64_t &significand,
                             const std::int32_t exponent, std::int64_t &scale)
    -> bool {
  if (exponent > MAXIMUM_POSITIVE_POWER<FloatingPointType>) {
    return false;
  }

  const auto power{POWERS_OF_FIVE[static_cast<std::size_t>(exponent)]};
  if (significand > IEEE754_MAXIMUM_SIGNIFICAND<FloatingPointType> / power) {
    return false;
  }

  significand *= power;
  scale += exponent;
  return true;
}

// Taking the powers of two out of a coefficient that fits one word leaves the
// odd significand, which the exponent then scales
template <typename FloatingPointType>
auto is_representable_compact(std::uint64_t coefficient,
                              const std::int32_t exponent) -> bool {
  auto scale{static_cast<std::int64_t>(std::countr_zero(coefficient))};
  coefficient >>= scale;

  if (exponent >= 0) {
    if (!scale_by_positive_power<FloatingPointType>(coefficient, exponent,
                                                    scale)) {
      return false;
    }

    // A coefficient of a single limb parts with no more than fifty nine powers
    // of two, and the power of five it is handed is held down by the
    // significand it has to fit, so a significand the scaling accepts stands
    // well inside the exponent range the format reaches
    assert(fits_binary_format<FloatingPointType>(coefficient, scale));
    return true;
  }

  // A negative exponent puts a power of five underneath the value, so only a
  // coefficient that carries the same power back out leaves a scaled integer.
  // The search ends on its own, as an odd coefficient of one word parts with a
  // factor of five no more than a couple of dozen times
  for (auto remaining{-static_cast<std::int64_t>(exponent)}; remaining > 0;
       remaining--) {
    if (coefficient % 5 != 0) {
      return false;
    }

    coefficient /= 5;
  }

  scale += exponent;
  return fits_binary_format<FloatingPointType>(coefficient, scale);
}

// A coefficient of several words is wider than any significand, so the work is
// to bring it down to one, which only parting with its powers of two and the
// power of five a negative exponent asks of it can do
template <typename FloatingPointType>
auto is_representable_big(BigCoefficient &coefficient,
                          const std::int32_t exponent) -> bool {
  std::int64_t scale{0};

  if (exponent < 0) {
    const auto power{-static_cast<std::int64_t>(exponent)};

    // Parting with a power of five costs the coefficient about seven digits for
    // every ten of that power, so one too short to pay is refused before any
    // division runs
    if (std::cmp_greater(power, (coefficient.digit_count() * 3 / 2) + 1)) {
      return false;
    }

    for (auto remaining{power}; remaining > 0; remaining--) {
      if (coefficient.words[0] % 5 != 0) {
        return false;
      }

      coefficient.divide_by_base_factor(5);
    }

    scale = -power;
  }

  // The word base is even, so the lowest word alone says whether another power
  // of two comes out. A scale already past what the format reaches cannot come
  // back, which is what ends this for a coefficient of any width
  while (coefficient.words[0] % 2 == 0) {
    if (scale > IEEE754_MAXIMUM_EXPONENT<FloatingPointType>) {
      return false;
    }

    coefficient.divide_by_base_factor(2);
    scale++;
  }

  if (coefficient.length > 1) {
    return false;
  }

  auto significand{coefficient.words[0]};
  if (exponent > 0 && !scale_by_positive_power<FloatingPointType>(
                          significand, exponent, scale)) {
    return false;
  }

  return fits_binary_format<FloatingPointType>(significand, scale);
}

// Both NaN and the infinities are values of every binary interchange format, as
// is zero whichever sign it carries, so each of those has an exact counterpart
template <typename FloatingPointType>
auto is_representable_as_floating_point(const std::int64_t coefficient,
                                        const std::uint64_t coefficient_high,
                                        const std::int32_t exponent,
                                        const std::uint8_t flags) -> bool {
  if ((flags & (FLAG_NAN | FLAG_SNAN | FLAG_INFINITE)) != 0) {
    return true;
  }

  if ((flags & FLAG_BIG) != 0) {
    // A coefficient reaches the wide form by filling an upper limb, so the one
    // spelled out here holds something and is never a zero
    auto big{coefficient_as_big(coefficient, coefficient_high, flags)};
    return is_representable_big<FloatingPointType>(big, exponent);
  }

  if (coefficient == 0) {
    return true;
  }

  return is_representable_compact<FloatingPointType>(
      static_cast<std::uint64_t>(coefficient), exponent);
}

// Rounding to the working precision raises the exponent by the positions it
// drops, so what must fit is where the exponent ends up rather than the deeper
// place the working digits put it. A result the storage cannot hold is refused
// from the coefficient width alone, before anything is committed, which leaves
// the operand as it was.
//
// The width predicts the lower of the two places rounding can leave the
// exponent at, since an increment that carries past the precision drops one
// further digit and raises it once more. Raising it is what carries a result
// over the top of the range, so the prediction settles that end outright, while
// at the bottom it is the carry that can bring one back inside and only the
// rounding itself can tell
auto check_rounded_exponent(const std::int64_t exponent,
                            const std::uint64_t digits) -> void {
  const auto rounded{exponent + precision_excess(digits)};
  if (rounded > std::numeric_limits<std::int32_t>::max() ||
      rounded + 1 < std::numeric_limits<std::int32_t>::min()) {
    throw sourcemeta::core::NumericOverflowError{};
  }
}

// Holds a result that has not reached an operand yet, so that whatever was
// allocated for it is given back however the attempt ends. Rounding one takes
// room of its own to read the digits apart, and running out of it leaves this
// the only thing still holding what was staged
struct StagedResult {
  std::int64_t coefficient{0};
  std::uint64_t coefficient_high{0};
  std::uint8_t flags{0};

  StagedResult() = default;

  ~StagedResult() {
    free_big_coefficient(this->coefficient, this->flags);
  }

  StagedResult(const StagedResult &) = delete;
  auto operator=(const StagedResult &) -> StagedResult & = delete;
  StagedResult(StagedResult &&) = delete;
  auto operator=(StagedResult &&) -> StagedResult & = delete;

  // Called once the operand holds what was staged, so that it is not given
  // back twice over
  auto release() -> void {
    this->coefficient = 0;
    this->coefficient_high = 0;
    this->flags = 0;
  }
};

// What the digit count predicts above is one short wherever the increment that
// rounding applies carries into a further position, which drops one more digit
// and raises the exponent again. So the result is rounded where it stands and
// weighed there, and only reaches the operand once it is known to fit. The
// carry is what reveals the need to refuse, which is why the refusal cannot be
// made before rounding, and staging it here is what keeps the operand as it
// was when one is made
auto settle_rounded_result(std::int64_t &coefficient,
                           std::uint64_t &coefficient_high,
                           std::int32_t &exponent, std::uint8_t &flags,
                           StagedResult &staged, std::int64_t staged_exponent,
                           const bool residue = false) -> void {
  round_to_precision(staged.coefficient, staged.coefficient_high,
                     staged_exponent, staged.flags, residue);
  if (staged_exponent > std::numeric_limits<std::int32_t>::max() ||
      staged_exponent < std::numeric_limits<std::int32_t>::min()) {
    throw sourcemeta::core::NumericOverflowError{};
  }

  free_big_coefficient(coefficient, flags);
  coefficient = staged.coefficient;
  coefficient_high = staged.coefficient_high;
  exponent = static_cast<std::int32_t>(staged_exponent);
  flags = staged.flags;
  staged.release();
}

// The General Decimal Arithmetic Specification has the coefficient of a
// product be "computed by multiplying together the coefficients of the
// operands" and its exponent be "the sum of the exponents of the two
// operands", a pair a finite decimal always holds, since a product "may be as
// long as the sum of the lengths of the two operands". What the specification
// then rounds a result to is the precision of an arithmetic context, and this
// type carries none, which is the same reason a sum and a difference keep every
// digit they reach. A product is therefore settled as it stands, unlike a
// quotient, whose expansion need not terminate at all
auto settle_exact_result(std::int64_t &coefficient,
                         std::uint64_t &coefficient_high,
                         std::int32_t &exponent, std::uint8_t &flags,
                         StagedResult &staged, std::int64_t staged_exponent)
    -> void {
  // A product has its exponent weighed before any coefficient is multiplied
  // out, and an exact quotient is only written out where the positions it
  // takes have room beneath the ideal exponent, so neither of the two reaches
  // the bottom of the range here. The top stays open to a quotient, whose
  // exponent is the distance between two of them and so twice as wide as one
  assert(staged_exponent >= std::numeric_limits<std::int32_t>::min());
  if (staged_exponent > std::numeric_limits<std::int32_t>::max()) {
    throw sourcemeta::core::NumericOverflowError{};
  }

  free_big_coefficient(coefficient, flags);
  coefficient = staged.coefficient;
  coefficient_high = staged.coefficient_high;
  exponent = static_cast<std::int32_t>(staged_exponent);
  flags = staged.flags;
  staged.release();
}

auto format_special_value(std::string &result, std::uint8_t flags,
                          std::uint64_t payload) -> bool {
  if ((flags & FLAG_NAN) != 0) {
    if ((flags & FLAG_SIGN) != 0) {
      result += '-';
    }

    if ((flags & FLAG_SNAN) != 0) {
      result += "sNaN";
    } else {
      result += "NaN";
    }

    // The payload counts over the whole width of the coefficient it is held in,
    // so reading it as the signed number the storage spells would drop every
    // payload past the signed half of that width
    if (payload > 0) {
      result += std::to_string(payload);
    }

    return true;
  }

  if ((flags & FLAG_INFINITE) != 0) {
    if ((flags & FLAG_SIGN) != 0) {
      result += '-';
    }

    result += "Infinity";
    return true;
  }

  return false;
}

// The General Decimal Arithmetic Specification states that the result of an
// arithmetic operation with a NaN operand carries a sign and diagnostic
// information "copied from the first operand which is a signaling NaN, or if
// neither is signaling then from the first operand which is a NaN"
auto left_nan_has_precedence(const sourcemeta::core::Decimal &left,
                             const sourcemeta::core::Decimal &right) -> bool {
  if (left.is_snan()) {
    return true;
  }

  if (right.is_snan()) {
    return false;
  }

  return left.is_nan();
}

auto propagate_nan(const sourcemeta::core::Decimal &left,
                   const sourcemeta::core::Decimal &right)
    -> sourcemeta::core::Decimal {
  const auto &source{left_nan_has_precedence(left, right) ? left : right};
  const auto result{sourcemeta::core::Decimal::nan(source.nan_payload())};
  return source.is_signed() ? -result : result;
}

// The ordering IEEE 754 compare_total lays over the classes of a value, where
// a sign turns the class it belongs to into its negative
auto total_order_class(const sourcemeta::core::Decimal &value) -> int {
  if (value.is_qnan()) {
    return value.is_signed() ? -6 : 6;
  }

  if (value.is_snan()) {
    return value.is_signed() ? -5 : 5;
  }

  if (value.is_infinite()) {
    return value.is_signed() ? -4 : 4;
  }

  if (value.is_zero()) {
    return value.is_signed() ? -2 : 2;
  }

  return value.is_signed() ? -3 : 3;
}

} // namespace

namespace sourcemeta::core {

Decimal::Decimal() noexcept = default;

Decimal::~Decimal() {
  free_big_coefficient(this->coefficient_, this->flags_);
}

Decimal::Decimal(const Decimal &other)
    : coefficient_{other.coefficient_},
      coefficient_high_{other.coefficient_high_}, exponent_{other.exponent_},
      flags_{other.flags_} {
  if ((other.flags_ & FLAG_HEAP) != 0) {
    store_big_pointer(this->coefficient_,
                      load_big_pointer(other.coefficient_)->clone());
  }
}

Decimal::Decimal(Decimal &&other) noexcept
    : coefficient_{other.coefficient_},
      coefficient_high_{other.coefficient_high_}, exponent_{other.exponent_},
      flags_{other.flags_} {
  other.coefficient_ = 0;
  other.coefficient_high_ = 0;
  other.exponent_ = 0;
  other.flags_ = 0;
}

auto Decimal::operator=(const Decimal &other) -> Decimal & {
  if (this != &other) {
    if ((other.flags_ & FLAG_HEAP) != 0) {
      // Copy the heap coefficient, and take over somewhere to point at it
      // from, before releasing the current one, so that a failed allocation
      // along the way leaves this value intact rather than owning storage
      // shared with the source, which would then be released twice. Carrying
      // the flags over is what hands the copy what it points at, and what is
      // left to do once it holds it cannot fail
      StagedResult staged;
      store_big_pointer(staged.coefficient,
                        load_big_pointer(other.coefficient_)->clone());
      staged.flags = other.flags_;
      free_big_coefficient(this->coefficient_, this->flags_);
      this->coefficient_ = staged.coefficient;
      this->coefficient_high_ = other.coefficient_high_;
      this->exponent_ = other.exponent_;
      this->flags_ = staged.flags;
      staged.release();
    } else {
      free_big_coefficient(this->coefficient_, this->flags_);
      this->coefficient_ = other.coefficient_;
      this->coefficient_high_ = other.coefficient_high_;
      this->exponent_ = other.exponent_;
      this->flags_ = other.flags_;
    }
  }

  return *this;
}

auto Decimal::operator=(Decimal &&other) noexcept -> Decimal & {
  if (this != &other) {
    free_big_coefficient(this->coefficient_, this->flags_);
    this->coefficient_ = other.coefficient_;
    this->coefficient_high_ = other.coefficient_high_;
    this->exponent_ = other.exponent_;
    this->flags_ = other.flags_;
    other.coefficient_ = 0;
    other.coefficient_high_ = 0;
    other.exponent_ = 0;
    other.flags_ = 0;
  }

  return *this;
}

Decimal::Decimal(const std::int64_t value) {
  if (value == std::numeric_limits<std::int64_t>::min()) {
    auto absolute_value = static_cast<std::uint64_t>(-(value + 1)) + 1;
    this->coefficient_ = static_cast<std::int64_t>(absolute_value % BASE);
    this->coefficient_high_ = absolute_value / BASE;
    this->flags_ = FLAG_BIG | FLAG_SIGN | FLAG_INTEGER_LITERAL;
    return;
  }

  const bool negative{value < 0};
  const auto magnitude{static_cast<std::uint64_t>(negative ? -value : value)};
  // A magnitude beyond the compact range must use the big representation, since
  // the compact arithmetic paths assume operands fit within it
  if (magnitude > static_cast<std::uint64_t>(COMPACT_MAX)) {
    this->coefficient_ = static_cast<std::int64_t>(magnitude % BASE);
    this->coefficient_high_ = magnitude / BASE;
    this->flags_ = static_cast<std::uint8_t>(FLAG_BIG | FLAG_INTEGER_LITERAL |
                                             (negative ? FLAG_SIGN : 0));
  } else {
    this->coefficient_ = static_cast<std::int64_t>(magnitude);
    this->flags_ = static_cast<std::uint8_t>(FLAG_INTEGER_LITERAL |
                                             (negative ? FLAG_SIGN : 0));
  }
}

Decimal::Decimal(const std::uint64_t value) {
  if (value > static_cast<std::uint64_t>(COMPACT_MAX)) {
    this->coefficient_ = static_cast<std::int64_t>(value % BASE);
    this->coefficient_high_ = value / BASE;
    this->flags_ = FLAG_BIG | FLAG_INTEGER_LITERAL;
  } else {
    this->coefficient_ = static_cast<std::int64_t>(value);
    this->flags_ = FLAG_INTEGER_LITERAL;
  }
}

Decimal::Decimal(const float value) : Decimal{floating_point_to_string(value)} {
  this->flags_ =
      static_cast<std::uint8_t>(this->flags_ & ~FLAG_INTEGER_LITERAL);
}

Decimal::Decimal(const double value)
    : Decimal{floating_point_to_string(value)} {
  this->flags_ =
      static_cast<std::uint8_t>(this->flags_ & ~FLAG_INTEGER_LITERAL);
}

Decimal::Decimal(const char *const value) {
  auto parsed = parse_decimal_string(value, std::strlen(value));
  this->coefficient_ = parsed.coefficient;
  this->coefficient_high_ = parsed.coefficient_high;
  this->exponent_ = parsed.exponent;
  this->flags_ = parsed.flags;
}

Decimal::Decimal(const std::string &value) {
  auto parsed = parse_decimal_string(value.c_str(), value.size());
  this->coefficient_ = parsed.coefficient;
  this->coefficient_high_ = parsed.coefficient_high;
  this->exponent_ = parsed.exponent;
  this->flags_ = parsed.flags;
}

Decimal::Decimal(const std::string_view value) {
  auto parsed = parse_decimal_string(value.data(), value.size());
  this->coefficient_ = parsed.coefficient;
  this->coefficient_high_ = parsed.coefficient_high;
  this->exponent_ = parsed.exponent;
  this->flags_ = parsed.flags;
}

auto Decimal::nan(const std::uint64_t payload) -> Decimal {
  Decimal result;
  result.flags_ = FLAG_NAN;
  result.coefficient_ = static_cast<std::int64_t>(payload);
  return result;
}

auto Decimal::snan(const std::uint64_t payload) -> Decimal {
  Decimal result;
  result.flags_ = FLAG_NAN | FLAG_SNAN;
  result.coefficient_ = static_cast<std::int64_t>(payload);
  return result;
}

auto Decimal::infinity() -> Decimal {
  Decimal result;
  result.flags_ = FLAG_INFINITE;
  return result;
}

auto Decimal::negative_infinity() -> Decimal {
  Decimal result;
  result.flags_ = FLAG_INFINITE | FLAG_SIGN;
  return result;
}

auto Decimal::strict_from(const double value) -> Decimal {
  std::array<char, 64> buffer{};
  const auto result{
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value)};
  assert(result.ec == std::errc{});
  Decimal output{std::string_view{
      buffer.data(), static_cast<std::size_t>(result.ptr - buffer.data())}};
  output.flags_ =
      static_cast<std::uint8_t>(output.flags_ & ~FLAG_INTEGER_LITERAL);
  return output;
}

auto Decimal::exact_from(const double value) -> Decimal {
  if (std::isnan(value)) {
    return Decimal::nan();
  }

  if (std::isinf(value)) {
    return value < 0 ? Decimal::negative_infinity() : Decimal::infinity();
  }

  // The decimal representation carries a dedicated sign, so a negative zero
  // converts to a signed zero and the conversion is lossless
  if (value == 0.0) {
    Decimal output{static_cast<std::int64_t>(0)};
    if (std::signbit(value)) {
      output.flags_ = static_cast<std::uint8_t>(output.flags_ | FLAG_SIGN);
    }
    output.flags_ =
        static_cast<std::uint8_t>(output.flags_ & ~FLAG_INTEGER_LITERAL);
    return output;
  }

  const std::string magnitude{
      exact_magnitude_to_decimal_string(std::abs(value))};
  Decimal output{value < 0.0 ? "-" + magnitude : magnitude};
  output.flags_ =
      static_cast<std::uint8_t>(output.flags_ & ~FLAG_INTEGER_LITERAL);
  return output;
}

auto Decimal::to_scientific_string() const -> std::string {
  std::string result;

  if (format_special_value(result, this->flags_,
                           static_cast<std::uint64_t>(this->coefficient_))) {
    return result;
  }

  auto digit_string = coefficient_to_digit_string(
      this->coefficient_, this->coefficient_high_, this->flags_);
  // The adjusted exponent of a value whose own exponent sits at the top of its
  // range lands past that range, so it is worked out more widely
  auto number_of_digits = static_cast<std::int64_t>(digit_string.size());
  auto adjusted_exponent =
      static_cast<std::int64_t>(this->exponent_) + number_of_digits - 1;

  if ((this->flags_ & FLAG_SIGN) != 0) {
    result += '-';
  }

  if (number_of_digits == 1) {
    result += digit_string;
  } else {
    result += digit_string[0];
    result += '.';
    result += digit_string.substr(1);
  }

  result += 'e';
  if (adjusted_exponent >= 0) {
    result += '+';
  }

  result += std::to_string(adjusted_exponent);

  return result;
}

// General Decimal Arithmetic spec, to-engineering-string
auto Decimal::to_string() const -> std::string {
  std::string result;

  if (format_special_value(result, this->flags_,
                           static_cast<std::uint64_t>(this->coefficient_))) {
    return result;
  }

  auto digit_string = coefficient_to_digit_string(
      this->coefficient_, this->coefficient_high_, this->flags_);
  auto number_of_digits = static_cast<std::int32_t>(digit_string.size());
  // An exponent at either end of its range is a digit count away from leaving
  // it, so the positions are counted more widely than they are stored
  const auto integer_digit_count{static_cast<std::int64_t>(number_of_digits) +
                                 this->exponent_};

  std::int32_t decimal_place;
  if (this->exponent_ <= 0 && integer_digit_count > -6) {
    decimal_place = static_cast<std::int32_t>(integer_digit_count);
  } else if (this->coefficient_ == 0 && ((this->flags_ & FLAG_BIG) == 0)) {
    decimal_place =
        -1 +
        static_cast<std::int32_t>(
            (((static_cast<std::int64_t>(this->exponent_) + 2) % 3) + 3) % 3);
  } else {
    const auto adjusted{integer_digit_count - 1};
    const auto remainder{((adjusted % 3) + 3) % 3};
    decimal_place = 1 + static_cast<std::int32_t>(remainder);
  }

  if ((this->flags_ & FLAG_SIGN) != 0) {
    result += '-';
  }

  if (decimal_place <= 0) {
    result += "0.";
    for (std::int32_t index = 0; index < -decimal_place; index++) {
      result += '0';
    }

    result += digit_string;
  } else if (decimal_place >= number_of_digits) {
    result += digit_string;
    for (std::int32_t index = 0; index < decimal_place - number_of_digits;
         index++) {
      result += '0';
    }

  } else {
    result += digit_string.substr(0, static_cast<std::size_t>(decimal_place));
    result += '.';
    result += digit_string.substr(static_cast<std::size_t>(decimal_place));
  }

  if (integer_digit_count != decimal_place) {
    result += 'e';
    const auto engineering_exponent{integer_digit_count - decimal_place};
    if (engineering_exponent >= 0) {
      result += '+';
    }

    result += std::to_string(engineering_exponent);
  }

  return result;
}

auto Decimal::to_int64() const -> std::int64_t {
  assert(this->is_int64());

  if ((this->flags_ & FLAG_BIG) != 0) {
    auto big = coefficient_as_big(this->coefficient_, this->coefficient_high_,
                                  this->flags_);
    auto value = big.to_uint128(this->exponent_);
    if ((this->flags_ & FLAG_SIGN) != 0) {
      // Negate in unsigned arithmetic so that the most negative value does not
      // overflow, since applying unary minus to its positive magnitude in a
      // signed type would be undefined behaviour
      return static_cast<std::int64_t>(std::uint64_t{0} -
                                       static_cast<std::uint64_t>(value));
    }

    return static_cast<std::int64_t>(value);
  }

  auto coefficient = this->coefficient_;

  // Zero admits arbitrarily extreme exponents, which would otherwise make the
  // scaling loops below spin for billions of iterations
  if (coefficient == 0) {
    return 0;
  }

  auto exponent = this->exponent_;
  while (exponent > 0) {
    coefficient *= 10;
    exponent--;
  }

  while (exponent < 0) {
    coefficient /= 10;
    exponent++;
  }

  return ((this->flags_ & FLAG_SIGN) != 0) ? -coefficient : coefficient;
}

auto Decimal::to_int32() const -> std::int32_t {
  assert(this->is_int32());
  return static_cast<std::int32_t>(this->to_int64());
}

auto Decimal::to_uint64() const -> std::uint64_t {
  assert(this->is_uint64());

  if ((this->flags_ & FLAG_BIG) != 0) {
    auto big = coefficient_as_big(this->coefficient_, this->coefficient_high_,
                                  this->flags_);
    auto value = static_cast<std::uint64_t>(big.to_uint128(this->exponent_));
    return value;
  }

  auto coefficient = this->coefficient_;

  // Zero admits arbitrarily extreme exponents, which would otherwise make the
  // scaling loops below spin for billions of iterations
  if (coefficient == 0) {
    return 0;
  }

  auto exponent = this->exponent_;

  auto result = static_cast<std::uint64_t>(coefficient);
  while (exponent > 0) {
    result *= 10;
    exponent--;
  }

  while (exponent < 0) {
    result /= 10;
    exponent++;
  }

  return result;
}

auto Decimal::to_uint32() const -> std::uint32_t {
  assert(this->is_uint32());
  return static_cast<std::uint32_t>(this->to_uint64());
}

auto Decimal::to_float() const -> float {
  // IEEE 754-2019 section 6.2 requires an operation that signals an invalid
  // operation exception and delivers a floating point result to deliver a
  // quiet NaN, which is the case when converting a signaling NaN
  if (this->is_nan()) {
    return std::numeric_limits<float>::quiet_NaN();
  }

  if (this->is_infinite()) {
    return this->is_signed() ? -std::numeric_limits<float>::infinity()
                             : std::numeric_limits<float>::infinity();
  }

  // Read back without the conversion the running locale drives, which reads
  // the separator that locale names rather than the one a written decimal
  // carries, and which reports a result too small to be written in full as out
  // of range although the format holds it
  const auto rendered{this->to_scientific_string()};
#if defined(__APPLE__)
  // Apple's standard library cannot parse floating point values out of
  // character ranges until macOS 26, so older deployment targets rely on the
  // C library with an explicit locale to stay locale-independent. Darwin
  // documents that a null locale argument selects the C locale, so a failed
  // locale construction still yields the intended behavior
  // The handle is what is const here, which is all the platform type allows
  // NOLINTNEXTLINE(misc-misplaced-const)
  static const locale_t C_LOCALE{newlocale(LC_ALL_MASK, "C", nullptr)};
  errno = 0;
  // The C library reads a number the way the environment asks it to round,
  // while every other platform reads to nearest whatever the environment asks
  // for, so the environment is held to nearest across the call for the two to
  // answer alike. It is written only when it is not already there
  const auto rounding{std::fegetround()};
  if (rounding != FE_TONEAREST) {
    std::fesetround(FE_TONEAREST);
  }

  const auto value{strtof_l(rendered.c_str(), nullptr, C_LOCALE)};
  if (rounding != FE_TONEAREST) {
    std::fesetround(rounding);
  }

  // The C library reports a range error for a subnormal result as well, which
  // this format holds, so a range error only stands for a value out of range
  // where the result overflows past the format or underflows all the way to
  // zero
  if (errno == ERANGE &&
      (value == HUGE_VALF || value == -HUGE_VALF || value == 0.0F)) {
    throw NumericOutOfRangeError{};
  }

  return value;
#else
  float value{};
  const auto result{std::from_chars(rendered.data(),
                                    rendered.data() + rendered.size(), value)};
  if (result.ec != std::errc{}) {
    throw NumericOutOfRangeError{};
  }

  return value;
#endif
}

auto Decimal::to_double() const -> double {
  // IEEE 754-2019 section 6.2 requires an operation that signals an invalid
  // operation exception and delivers a floating point result to deliver a
  // quiet NaN, which is the case when converting a signaling NaN
  if (this->is_nan()) {
    return std::numeric_limits<double>::quiet_NaN();
  }

  if (this->is_infinite()) {
    return this->is_signed() ? -std::numeric_limits<double>::infinity()
                             : std::numeric_limits<double>::infinity();
  }

  // Read back through this module's own conversion rather than the C library
  // one, which reads the separator the running locale names rather than the
  // one a written decimal carries, and which reports a result too small to be
  // written in full as out of range although the format holds it
  const auto result{sourcemeta::core::to_double(this->to_scientific_string())};
  if (!result.has_value()) {
    throw NumericOutOfRangeError{};
  }

  return result.value();
}

auto Decimal::is_zero() const -> bool {
  if ((this->flags_ & SPECIAL_MASK) != 0) {
    if ((this->flags_ & FLAG_HEAP) != 0) {
      return load_big_pointer(this->coefficient_)->is_zero();
    }

    // A wide coefficient off the heap fills its upper limb, and a value that
    // is not a number, or that stands without bound, is no zero either
    return false;
  }

  return this->coefficient_ == 0;
}

auto Decimal::is_integral() const -> bool {
  if ((this->flags_ & (FLAG_NAN | FLAG_SNAN | FLAG_INFINITE)) != 0) {
    return false;
  }

  if (this->exponent_ >= 0) {
    return true;
  }

  if (this->is_zero()) {
    return true;
  }

  if ((this->flags_ & FLAG_BIG) != 0) {
    auto big = coefficient_as_big(this->coefficient_, this->coefficient_high_,
                                  this->flags_);
    auto stripped = big.strip_trailing_zeros();
    // The bottom of the exponent range has no positive counterpart of the same
    // width, so the positions it stands for are counted more widely
    return static_cast<std::int64_t>(stripped) >=
           -static_cast<std::int64_t>(this->exponent_);
  }

  auto coefficient = this->coefficient_;
  auto exponent = this->exponent_;
  // A zero answered above, and giving up a trailing zero leaves at least one
  // digit standing, so the coefficient never runs out underneath the loop
  assert(coefficient != 0);
  while (exponent < 0 && coefficient % 10 == 0) {
    coefficient /= 10;
    exponent++;
  }

  return exponent >= 0;
}

auto Decimal::is_float() const -> bool {
  return is_representable_as_floating_point<float>(
      this->coefficient_, this->coefficient_high_, this->exponent_,
      this->flags_);
}

auto Decimal::is_double() const -> bool {
  return is_representable_as_floating_point<double>(
      this->coefficient_, this->coefficient_high_, this->exponent_,
      this->flags_);
}

auto Decimal::is_int32() const -> bool {
  return this->is_integral() &&
         *this >= Decimal{std::numeric_limits<std::int32_t>::min()} &&
         *this <= Decimal{std::numeric_limits<std::int32_t>::max()};
}

auto Decimal::is_int64() const -> bool {
  return this->is_integral() &&
         *this >= Decimal{std::numeric_limits<std::int64_t>::min()} &&
         *this <= Decimal{std::numeric_limits<std::int64_t>::max()};
}

auto Decimal::is_uint32() const -> bool {
  return this->is_integral() && *this >= Decimal{0} &&
         *this <= Decimal{std::numeric_limits<std::uint32_t>::max()};
}

auto Decimal::is_uint64() const -> bool {
  return this->is_integral() && *this >= Decimal{0} &&
         *this <= Decimal{std::numeric_limits<std::uint64_t>::max()};
}

auto Decimal::to_integral() const -> Decimal {
  // The General Decimal Arithmetic Specification signals invalid-operation
  // whenever "an operand to an operation is [s,sNaN] or [s,sNaN,d] (any
  // signaling NaN)", and the corpus spells out the outcome for this operation
  // in tointegral.decTest rows intx123 to intx157
  if (this->is_snan()) {
    throw NumericInvalidOperationError{};
  }

  if (!this->is_finite()) {
    return *this;
  }

  if (this->exponent_ >= 0) {
    Decimal result{*this};
    result.flags_ =
        static_cast<std::uint8_t>(result.flags_ & ~FLAG_INTEGER_LITERAL);
    return result;
  }

  if ((this->flags_ & FLAG_BIG) != 0) {
    auto digit_string = coefficient_to_digit_string(
        this->coefficient_, this->coefficient_high_, this->flags_);
    auto number_of_digits = static_cast<std::int64_t>(digit_string.size());
    // The bottom of the exponent range has no positive counterpart of the same
    // width, so the positions to remove are counted more widely
    const auto digits_to_remove{-static_cast<std::int64_t>(this->exponent_)};

    if (digits_to_remove > number_of_digits) {
      Decimal result;
      if ((this->flags_ & FLAG_SIGN) != 0) {
        result.flags_ = FLAG_SIGN;
      }

      return result;
    }

    const auto kept_digits =
        static_cast<std::size_t>(number_of_digits - digits_to_remove);
    const std::string_view kept{digit_string.data(), kept_digits};
    const std::string_view dropped{digit_string.data() + kept_digits,
                                   digit_string.size() - kept_digits};
    Decimal result{kept_digits == 0 ? std::string{"0"}
                                    : digit_string.substr(0, kept_digits)};
    if (rounds_up_half_even(kept, dropped)) {
      result += Decimal{1};
    }

    result.flags_ =
        static_cast<std::uint8_t>(result.flags_ & ~FLAG_INTEGER_LITERAL);
    if ((this->flags_ & FLAG_SIGN) != 0) {
      result.flags_ |= FLAG_SIGN;
    }

    return result;
  }

  auto coefficient = this->coefficient_;
  // The bottom of the exponent range has no positive counterpart of the same
  // width, so the positions to remove are counted more widely
  const auto digits_to_remove{-static_cast<std::int64_t>(this->exponent_)};

  if (std::cmp_greater(digits_to_remove,
                       digit_count(static_cast<std::uint64_t>(coefficient)))) {
    Decimal result;
    if ((this->flags_ & FLAG_SIGN) != 0) {
      result.flags_ = FLAG_SIGN;
    }

    return result;
  }

  // An addition stores a sum of two compact coefficients, which reaches one
  // digit further than either of them, and dropping that many positions calls
  // for a power of ten that only an unsigned integer holds
  const auto divisor{POWERS_OF_10[static_cast<std::size_t>(digits_to_remove)]};
  const auto magnitude{static_cast<std::uint64_t>(coefficient)};
  auto quotient = magnitude / divisor;
  const auto remainder = magnitude % divisor;
  const auto half = divisor / 2;

  if (remainder > half || (remainder == half && quotient % 2 != 0)) {
    quotient++;
  }

  Decimal result;
  result.coefficient_ = static_cast<std::int64_t>(quotient);
  result.exponent_ = 0;
  if ((this->flags_ & FLAG_SIGN) != 0) {
    result.flags_ = FLAG_SIGN;
  }

  return result;
}

auto Decimal::divisible_by(const Decimal &divisor) const -> bool {
  // A value that is not a number, and a value without bound, stand in no
  // multiple relation to anything, which the zero cases below would otherwise
  // report for a zero operand
  if (!this->is_finite() || !divisor.is_finite()) {
    return false;
  }

  if (divisor.is_zero()) {
    return false;
  }

  if (this->is_zero()) {
    return true;
  }

  if (((divisor.flags_ & FLAG_BIG) == 0) && ((this->flags_ & FLAG_HEAP) == 0)) {
    auto divisor_value = static_cast<std::uint64_t>(divisor.coefficient_);

    std::uint64_t dividend_mod;
    if ((this->flags_ & FLAG_BIG) != 0) {
      auto hi_mod = this->coefficient_high_ % divisor_value;
      auto base_mod = BASE % divisor_value;
      auto lo_mod =
          static_cast<std::uint64_t>(this->coefficient_) % divisor_value;
      dividend_mod = static_cast<std::uint64_t>(
          ((static_cast<sourcemeta::core::uint128_t>(hi_mod) * base_mod) +
           lo_mod) %
          divisor_value);
    } else {
      dividend_mod =
          static_cast<std::uint64_t>(this->coefficient_) % divisor_value;
    }

    // Two exponents at opposite ends of their range are further apart than
    // that range can hold, so the distance between them is measured more
    // widely
    if (this->exponent_ >= divisor.exponent_) {
      const auto difference{static_cast<std::uint64_t>(
          static_cast<std::int64_t>(this->exponent_) - divisor.exponent_)};
      auto pow_mod =
          modular_pow10(static_cast<std::uint32_t>(difference), divisor_value);
      return static_cast<std::uint64_t>(
                 static_cast<sourcemeta::core::uint128_t>(dividend_mod) *
                 pow_mod % divisor_value) == 0;
    }

    const auto difference{static_cast<std::uint64_t>(
        static_cast<std::int64_t>(divisor.exponent_) - this->exponent_)};
    if (difference > 36) {
      return false;
    }

    sourcemeta::core::uint128_t remaining;
    if ((this->flags_ & FLAG_BIG) != 0) {
      remaining =
          (static_cast<sourcemeta::core::uint128_t>(this->coefficient_high_) *
           BASE) +
          static_cast<std::uint64_t>(this->coefficient_);
    } else {
      remaining = static_cast<sourcemeta::core::uint128_t>(
          static_cast<std::uint64_t>(this->coefficient_));
    }

    auto diff_left = difference;
    while (diff_left > 0) {
      auto chunk = std::min(diff_left, static_cast<std::uint64_t>(19));
      auto power = POWERS_OF_10[chunk];
      if (static_cast<std::uint64_t>(remaining % power) != 0) {
        return false;
      }

      remaining = remaining / power;
      diff_left -= chunk;
    }

    return static_cast<std::uint64_t>(remaining % divisor_value) == 0;
  }

  Decimal dividend_magnitude{*this};
  dividend_magnitude.flags_ =
      static_cast<std::uint8_t>(dividend_magnitude.flags_ & ~FLAG_SIGN);
  Decimal divisor_magnitude{divisor};
  divisor_magnitude.flags_ =
      static_cast<std::uint8_t>(divisor_magnitude.flags_ & ~FLAG_SIGN);
  if (dividend_magnitude < divisor_magnitude) {
    return false;
  }

  auto dividend_big = coefficient_as_big(this->coefficient_,
                                         this->coefficient_high_, this->flags_);
  auto divisor_big = coefficient_as_big(
      divisor.coefficient_, divisor.coefficient_high_, divisor.flags_);

  auto exponent_difference =
      static_cast<std::int64_t>(this->exponent_) - divisor.exponent_;
  return dividend_big.modulo_scaled(divisor_big, exponent_difference).is_zero();
}

auto Decimal::same_quantum(const Decimal &other) const -> bool {
  if (this->is_nan() && other.is_nan()) {
    return true;
  }

  if (this->is_infinite() && other.is_infinite()) {
    return true;
  }

  if (this->is_nan() || other.is_nan() || this->is_infinite() ||
      other.is_infinite()) {
    return false;
  }

  return this->exponent_ == other.exponent_;
}

auto Decimal::remove_trailing_zeros(const std::int32_t allowance) const
    -> Decimal {
  if (!this->is_finite()) {
    return *this;
  }

  if (this->is_zero()) {
    Decimal result;
    if ((this->flags_ & FLAG_SIGN) != 0) {
      result.flags_ = FLAG_SIGN;
    }

    return result;
  }

  // Every zero given up lifts the exponent by one, and the exponent has only so
  // much room left to be lifted into. Whatever does not fit stays where it is,
  // as dividing the coefficient without the matching increment would change
  // the value it stands for
  constexpr std::int64_t CEILING{std::numeric_limits<std::int32_t>::max()};
  const auto limit{static_cast<std::int32_t>(std::min<std::int64_t>(
      allowance, CEILING - static_cast<std::int64_t>(this->exponent_)))};

  if ((this->flags_ & FLAG_BIG) != 0) {
    auto big = coefficient_as_big(this->coefficient_, this->coefficient_high_,
                                  this->flags_);
    const auto stripped_count = big.strip_trailing_zeros(limit);

    Decimal result;
    const bool result_negative = (this->flags_ & FLAG_SIGN) != 0;
    store_big_result(result.coefficient_, result.coefficient_high_,
                     result.flags_, std::move(big), result_negative);
    result.exponent_ = this->exponent_ + stripped_count;
    return result;
  }

  auto coefficient = this->coefficient_;
  auto exponent = this->exponent_;
  strip_trailing_zeros(coefficient, exponent, limit);

  Decimal result;
  result.coefficient_ = coefficient;
  result.exponent_ = exponent;
  if ((this->flags_ & FLAG_SIGN) != 0) {
    result.flags_ = FLAG_SIGN;
  }

  return result;
}

auto Decimal::reduce() const -> Decimal {
  // The General Decimal Arithmetic Specification signals invalid-operation
  // whenever "an operand to an operation is [s,sNaN] or [s,sNaN,d] (any
  // signaling NaN)", and the corpus spells out the outcome for this operation
  // in reduce.decTest rows redx823 to redx830
  // The check sits here rather than in the shared helper, because trim is not
  // a specification operation and its corpus keeps a signaling NaN whole in
  // trim.decTest rows trmx323 to trmx329
  if (this->is_snan()) {
    throw NumericInvalidOperationError{};
  }

  return this->remove_trailing_zeros(std::numeric_limits<std::int32_t>::max());
}

auto Decimal::trim() const -> Decimal {
  // Trailing zeros go only as far as the decimal point, which is what holding
  // the exponent to zero comes to. One already past zero has no point to stop
  // at, so every trailing zero there goes
  constexpr std::int64_t UNBOUNDED{std::numeric_limits<std::int32_t>::max()};
  const auto allowance{this->exponent_ > 0
                           ? UNBOUNDED
                           : -static_cast<std::int64_t>(this->exponent_)};
  return this->remove_trailing_zeros(
      static_cast<std::int32_t>(std::min(allowance, UNBOUNDED)));
}

auto Decimal::logb() const -> Decimal {
  // The General Decimal Arithmetic Specification signals invalid-operation
  // whenever "an operand to an operation is [s,sNaN] or [s,sNaN,d] (any
  // signaling NaN)", and the corpus spells out the outcome for this operation
  // in logb.decTest rows logbx824 to logbx826
  if (this->is_snan()) {
    throw NumericInvalidOperationError{};
  }

  if (this->is_nan()) {
    return *this;
  }

  if (this->is_infinite()) {
    return Decimal::infinity();
  }

  if (this->is_zero()) {
    throw NumericDivisionByZeroError{};
  }

  std::int64_t digits;
  if ((this->flags_ & FLAG_BIG) != 0) {
    auto big = coefficient_as_big(this->coefficient_, this->coefficient_high_,
                                  this->flags_);
    digits = static_cast<std::int64_t>(big.digit_count());
  } else {
    digits = static_cast<std::int64_t>(
        digit_count(static_cast<std::uint64_t>(this->coefficient_)));
  }

  auto adjusted = digits + this->exponent_ - 1;
  return Decimal{adjusted};
}

auto Decimal::scale_by(const Decimal &scale) const -> Decimal {
  if (this->is_snan()) {
    throw NumericInvalidOperationError{};
  }

  if (scale.is_snan()) {
    throw NumericInvalidOperationError{};
  }

  if (this->is_qnan()) {
    return *this;
  }

  if (scale.is_qnan()) {
    return scale;
  }

  if (!scale.is_finite() || scale.exponent_ != 0) {
    throw NumericInvalidOperationError{};
  }

  if (!scale.is_int64()) {
    throw NumericOverflowError{};
  }

  // The scale is judged against how far the current exponent leaves it to
  // travel, rather than after being added to it, because a scale near either
  // signed limit would overflow that sum. Both bounds stay narrow enough to
  // work out, since the exponent and the range it must land in are the same
  // width. An infinity carries the exponent every one of them is built with,
  // which leaves the bounds standing at the ends of the range the scale itself
  // has to fall inside
  const auto exponent{static_cast<std::int64_t>(this->exponent_)};
  const auto scale_value{scale.to_int64()};
  if (scale_value > std::numeric_limits<std::int32_t>::max() - exponent ||
      scale_value < std::numeric_limits<std::int32_t>::min() - exponent) {
    throw NumericOverflowError{};
  }

  // The General Decimal Arithmetic Specification reads the scale before it
  // reads the value, stating that the second operand "must be a finite integer
  // with an exponent of zero" in a bounded range, and only then that "if the
  // first operand is infinite then that Infinity is returned"
  if (this->is_infinite()) {
    return *this;
  }

  const auto new_exponent{exponent + scale_value};

  Decimal result{*this};
  result.exponent_ = static_cast<std::int32_t>(new_exponent);
  result.flags_ =
      static_cast<std::uint8_t>(result.flags_ & ~FLAG_INTEGER_LITERAL);
  return result;
}

auto Decimal::compare_total(const Decimal &other) const -> Decimal {

  auto left_class = total_order_class(*this);
  auto right_class = total_order_class(other);

  if (left_class != right_class) {
    if (left_class < right_class) {
      return Decimal{-1};
    }

    return Decimal{1};
  }

  bool is_negative = left_class < 0;

  if (this->is_nan()) {
    auto left_payload = this->nan_payload();
    auto right_payload = other.nan_payload();
    if (left_payload != right_payload) {
      bool left_less = left_payload < right_payload;
      if (is_negative) {
        left_less = !left_less;
      }

      return left_less ? Decimal{-1} : Decimal{1};
    }

    return Decimal{0};
  }

  if (this->is_infinite()) {
    return Decimal{0};
  }

  if (this->is_zero()) {
    if (this->exponent_ != other.exponent_) {
      bool left_less = this->exponent_ < other.exponent_;
      if (is_negative) {
        left_less = !left_less;
      }

      return left_less ? Decimal{-1} : Decimal{1};
    }

    return Decimal{0};
  }

  int magnitude_compare;
  if (((this->flags_ & FLAG_BIG) != 0) || ((other.flags_ & FLAG_BIG) != 0)) {
    auto left_big = coefficient_as_big(this->coefficient_,
                                       this->coefficient_high_, this->flags_);
    auto right_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);
    auto left_digit_count = static_cast<std::int64_t>(left_big.digit_count());
    auto right_digit_count = static_cast<std::int64_t>(right_big.digit_count());
    auto left_adjusted = this->exponent_ + left_digit_count - 1;
    auto right_adjusted = other.exponent_ + right_digit_count - 1;

    if (left_adjusted != right_adjusted) {
      magnitude_compare = left_adjusted < right_adjusted ? -1 : 1;
    } else {
      BigCoefficient::align_exponents(left_big, right_big, this->exponent_,
                                      other.exponent_);
      magnitude_compare = left_big.compare(right_big);
    }
  } else {
    if (this->exponent_ == other.exponent_) {
      if (this->coefficient_ < other.coefficient_) {
        magnitude_compare = -1;
      } else if (this->coefficient_ > other.coefficient_) {
        magnitude_compare = 1;
      } else {
        magnitude_compare = 0;
      }
    } else {
      auto left_digits =
          digit_count(static_cast<std::uint64_t>(this->coefficient_));
      auto right_digits =
          digit_count(static_cast<std::uint64_t>(other.coefficient_));
      // An adjusted exponent can land past the range the exponent itself
      // spans, so the two are worked out as widely as the branch above does
      auto left_adjusted = static_cast<std::int64_t>(this->exponent_) +
                           static_cast<std::int64_t>(left_digits) - 1;
      auto right_adjusted = static_cast<std::int64_t>(other.exponent_) +
                            static_cast<std::int64_t>(right_digits) - 1;

      if (left_adjusted != right_adjusted) {
        magnitude_compare = left_adjusted < right_adjusted ? -1 : 1;
      } else {
        auto exponent_difference = this->exponent_ - other.exponent_;
        // Two coefficients of a single limb standing at the same adjusted
        // exponent are as far apart in exponent as they are in digit count,
        // and a single limb spells no more than eighteen digits
        if (exponent_difference > 0) {
          assert(exponent_difference <= 18);
          auto multiplier =
              POWERS_OF_10[static_cast<std::uint32_t>(exponent_difference)];
          auto product =
              static_cast<sourcemeta::core::uint128_t>(this->coefficient_) *
              multiplier;
          auto right_128 =
              static_cast<sourcemeta::core::uint128_t>(other.coefficient_);
          if (product < right_128) {
            magnitude_compare = -1;
          } else if (product > right_128) {
            magnitude_compare = 1;
          } else {
            magnitude_compare = 0;
          }
        } else {
          auto difference = static_cast<std::uint32_t>(-exponent_difference);
          assert(difference <= 18);
          auto multiplier = POWERS_OF_10[difference];
          auto product =
              static_cast<sourcemeta::core::uint128_t>(other.coefficient_) *
              multiplier;
          auto left_128 =
              static_cast<sourcemeta::core::uint128_t>(this->coefficient_);
          if (left_128 < product) {
            magnitude_compare = -1;
          } else if (left_128 > product) {
            magnitude_compare = 1;
          } else {
            magnitude_compare = 0;
          }
        }
      }
    }
  }

  if (magnitude_compare != 0) {
    if (is_negative) {
      magnitude_compare = -magnitude_compare;
    }

    return magnitude_compare < 0 ? Decimal{-1} : Decimal{1};
  }

  if (this->exponent_ != other.exponent_) {
    bool left_less = this->exponent_ < other.exponent_;
    if (is_negative) {
      left_less = !left_less;
    }

    return left_less ? Decimal{-1} : Decimal{1};
  }

  return Decimal{0};
}

auto Decimal::divide_integer(const Decimal &other) const -> Decimal {
  if (this->is_snan() || other.is_snan()) {
    throw NumericInvalidOperationError{};
  }

  if (this->is_nan() || other.is_nan()) {
    return propagate_nan(*this, other);
  }

  if (this->is_infinite() && other.is_infinite()) {
    throw NumericInvalidOperationError{};
  }

  bool result_negative = ((this->flags_ ^ other.flags_) & FLAG_SIGN) != 0;

  if (this->is_infinite()) {
    Decimal result =
        result_negative ? Decimal::negative_infinity() : Decimal::infinity();
    return result;
  }

  if (other.is_zero()) {
    if (this->is_zero()) {
      throw NumericInvalidOperationError{};
    }

    throw NumericDivisionByZeroError{};
  }

  if (other.is_infinite()) {
    Decimal result;
    if (result_negative) {
      result.flags_ = FLAG_SIGN;
    }

    return result;
  }

  if (this->is_zero()) {
    Decimal result;
    if (result_negative) {
      result.flags_ = FLAG_SIGN;
    }

    return result;
  }

  // A divisor that outgrows the dividend goes into it no whole times, which
  // the comparison settles from the exponents rather than by lining up two
  // coefficients that the distance between them would make enormous
  Decimal dividend_magnitude{*this};
  dividend_magnitude.flags_ =
      static_cast<std::uint8_t>(dividend_magnitude.flags_ & ~FLAG_SIGN);
  Decimal divisor_magnitude{other};
  divisor_magnitude.flags_ =
      static_cast<std::uint8_t>(divisor_magnitude.flags_ & ~FLAG_SIGN);
  if (dividend_magnitude < divisor_magnitude) {
    Decimal result;
    if (result_negative) {
      result.flags_ = FLAG_SIGN;
    }

    return result;
  }

  auto dividend_big = coefficient_as_big(this->coefficient_,
                                         this->coefficient_high_, this->flags_);
  auto divisor_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);

  BigCoefficient::align_exponents(dividend_big, divisor_big, this->exponent_,
                                  other.exponent_);

  auto [quotient, remainder] = dividend_big.divide_modulo(divisor_big);

  Decimal result;
  store_big_result(result.coefficient_, result.coefficient_high_, result.flags_,
                   std::move(quotient), result_negative);
  // The dividend reaches the divisor, which the comparison above settled, so
  // the divisor goes into it at least the once
  assert(!result.is_zero());
  result.exponent_ = 0;
  return result;
}

auto Decimal::operator==(const Decimal &other) const -> bool {
  if (this->is_nan() || other.is_nan()) {
    return false;
  }

  if (this->is_infinite() && other.is_infinite()) {
    return (this->flags_ & FLAG_SIGN) == (other.flags_ & FLAG_SIGN);
  }

  if (this->is_infinite() || other.is_infinite()) {
    return false;
  }

  if (this->is_zero() && other.is_zero()) {
    return true;
  }

  if ((this->flags_ & FLAG_SIGN) != (other.flags_ & FLAG_SIGN)) {
    return false;
  }

  auto left_coefficient = this->coefficient_;
  auto left_exponent = this->exponent_;
  auto right_coefficient = other.coefficient_;
  auto right_exponent = other.exponent_;

  if (((this->flags_ & FLAG_BIG) != 0) || ((other.flags_ & FLAG_BIG) != 0)) {
    auto left_big = coefficient_as_big(this->coefficient_,
                                       this->coefficient_high_, this->flags_);
    auto right_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);

    // Two values of the same sign stand at the same order of magnitude before
    // they can be the same number, which the ordering settles the same way. The
    // distance between two exponents reaches past the range either of them
    // spans, so a pair that answers here would otherwise be lined up over a
    // coefficient as long as that distance
    const auto left_digit_count{
        static_cast<std::int64_t>(left_big.digit_count())};
    const auto right_digit_count{
        static_cast<std::int64_t>(right_big.digit_count())};
    if (left_exponent + left_digit_count !=
        right_exponent + right_digit_count) {
      return false;
    }

    BigCoefficient::align_exponents(left_big, right_big, left_exponent,
                                    right_exponent);
    return left_big.compare(right_big) == 0;
  }

  strip_trailing_zeros(left_coefficient, left_exponent);
  strip_trailing_zeros(right_coefficient, right_exponent);
  return left_coefficient == right_coefficient &&
         left_exponent == right_exponent;
}

auto Decimal::operator!=(const Decimal &other) const -> bool {
  return !(*this == other);
}

auto Decimal::operator<(const Decimal &other) const -> bool {
  if (this->is_nan() || other.is_nan()) {
    return false;
  }

  if (this->is_infinite()) {
    if ((this->flags_ & FLAG_SIGN) != 0) {
      return !other.is_infinite() || ((other.flags_ & FLAG_SIGN) == 0);
    }

    return false;
  }

  if (other.is_infinite()) {
    if ((other.flags_ & FLAG_SIGN) != 0) {
      return false;
    }

    return true;
  }

  bool left_negative = (this->flags_ & FLAG_SIGN) != 0;
  bool right_negative = (other.flags_ & FLAG_SIGN) != 0;
  bool left_zero = this->is_zero();
  bool right_zero = other.is_zero();

  if (left_zero && right_zero) {
    return false;
  }

  if (left_zero) {
    return !right_negative;
  }

  if (right_zero) {
    return left_negative;
  }

  if (left_negative && !right_negative) {
    return true;
  }

  if (!left_negative && right_negative) {
    return false;
  }

  int magnitude_compare;

  if (((this->flags_ & FLAG_BIG) != 0) || ((other.flags_ & FLAG_BIG) != 0)) {
    auto left_big = coefficient_as_big(this->coefficient_,
                                       this->coefficient_high_, this->flags_);
    auto right_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);

    auto left_digit_count = static_cast<std::int64_t>(left_big.digit_count());
    auto right_digit_count = static_cast<std::int64_t>(right_big.digit_count());
    auto left_adjusted = this->exponent_ + left_digit_count - 1;
    auto right_adjusted = other.exponent_ + right_digit_count - 1;

    if (left_adjusted != right_adjusted) {
      magnitude_compare = left_adjusted < right_adjusted ? -1 : 1;
    } else {
      BigCoefficient::align_exponents(left_big, right_big, this->exponent_,
                                      other.exponent_);
      magnitude_compare = left_big.compare(right_big);
    }

  } else {
    if (this->exponent_ == other.exponent_) {
      if (this->coefficient_ < other.coefficient_) {
        magnitude_compare = -1;
      } else if (this->coefficient_ > other.coefficient_) {
        magnitude_compare = 1;
      } else {
        magnitude_compare = 0;
      }

    } else {
      auto left_digits =
          digit_count(static_cast<std::uint64_t>(this->coefficient_));
      auto right_digits =
          digit_count(static_cast<std::uint64_t>(other.coefficient_));
      // An adjusted exponent can land past the range the exponent itself
      // spans, so the two are worked out as widely as the branch above does
      auto left_adjusted = static_cast<std::int64_t>(this->exponent_) +
                           static_cast<std::int64_t>(left_digits) - 1;
      auto right_adjusted = static_cast<std::int64_t>(other.exponent_) +
                            static_cast<std::int64_t>(right_digits) - 1;

      if (left_adjusted != right_adjusted) {
        magnitude_compare = left_adjusted < right_adjusted ? -1 : 1;
      } else {
        auto exponent_difference = this->exponent_ - other.exponent_;
        // Two coefficients of a single limb standing at the same adjusted
        // exponent are as far apart in exponent as they are in digit count,
        // and a single limb spells no more than eighteen digits
        if (exponent_difference > 0) {
          assert(exponent_difference <= 18);
          auto multiplier =
              POWERS_OF_10[static_cast<std::uint32_t>(exponent_difference)];
          auto product =
              static_cast<sourcemeta::core::uint128_t>(this->coefficient_) *
              multiplier;
          auto right_128 =
              static_cast<sourcemeta::core::uint128_t>(other.coefficient_);
          if (product < right_128) {
            magnitude_compare = -1;
          } else if (product > right_128) {
            magnitude_compare = 1;
          } else {
            magnitude_compare = 0;
          }

        } else {
          auto difference = static_cast<std::uint32_t>(-exponent_difference);
          assert(difference <= 18);
          auto multiplier = POWERS_OF_10[difference];
          auto product =
              static_cast<sourcemeta::core::uint128_t>(other.coefficient_) *
              multiplier;
          auto left_128 =
              static_cast<sourcemeta::core::uint128_t>(this->coefficient_);
          if (left_128 < product) {
            magnitude_compare = -1;
          } else if (left_128 > product) {
            magnitude_compare = 1;
          } else {
            magnitude_compare = 0;
          }
        }
      }
    }
  }

  return left_negative ? magnitude_compare > 0 : magnitude_compare < 0;
}

auto Decimal::operator<=(const Decimal &other) const -> bool {
  if (this->is_nan() || other.is_nan()) {
    return false;
  }

  return !(other < *this);
}

auto Decimal::operator>(const Decimal &other) const -> bool {
  return other < *this;
}

auto Decimal::operator>=(const Decimal &other) const -> bool {
  if (this->is_nan() || other.is_nan()) {
    return false;
  }

  return !(*this < other);
}

auto Decimal::operator+=(const Decimal &other) -> Decimal & {
  if (!this->is_finite() || !other.is_finite()) {
    if (this->is_nan() || other.is_nan()) {
      *this = propagate_nan(*this, other);
      return *this;
    }

    if (this->is_infinite() && other.is_infinite()) {
      if ((this->flags_ & FLAG_SIGN) != (other.flags_ & FLAG_SIGN)) {
        *this = Decimal::nan();
      }

      return *this;
    }

    if (other.is_infinite()) {
      *this = other;
    }

    return *this;
  }

  // The General Decimal Arithmetic Specification states that for addition "the
  // exponent of the result is the minimum of the exponents of the two
  // operands", and that "the sign of a zero result is 0 unless either both
  // operands were negative or the signs of the operands were different and the
  // rounding is round-floor", so a positive zero addend clears the sign of a
  // negative zero
  if (this->is_zero() && other.is_zero()) {
    this->exponent_ = std::min(this->exponent_, other.exponent_);
    if ((other.flags_ & FLAG_SIGN) == 0) {
      this->flags_ = static_cast<std::uint8_t>(this->flags_ & ~FLAG_SIGN);
    }

    this->flags_ =
        static_cast<std::uint8_t>(this->flags_ & ~FLAG_INTEGER_LITERAL);
    return *this;
  }

  // Taking over the other operand only reaches the minimum exponent when the
  // zero does not sit below it. A zero that does carries the result down with
  // it, which means scaling the other operand up, so those go the general way
  if (other.is_zero() && other.exponent_ >= this->exponent_) {
    this->flags_ =
        static_cast<std::uint8_t>(this->flags_ & ~FLAG_INTEGER_LITERAL);
    return *this;
  }

  if (this->is_zero() && this->exponent_ >= other.exponent_) {
    *this = other;
    this->flags_ =
        static_cast<std::uint8_t>(this->flags_ & ~FLAG_INTEGER_LITERAL);
    return *this;
  }

  bool left_negative = (this->flags_ & FLAG_SIGN) != 0;
  bool right_negative = (other.flags_ & FLAG_SIGN) != 0;

  bool needs_big =
      ((this->flags_ & FLAG_BIG) != 0) || ((other.flags_ & FLAG_BIG) != 0);
  auto left_coefficient = this->coefficient_;
  auto right_coefficient = other.coefficient_;
  auto result_exponent = std::min(this->exponent_, other.exponent_);

  if (!needs_big) {
    // Two exponents at opposite ends of their range are further apart than
    // that range can hold, so the distance between them is measured more
    // widely
    if (this->exponent_ < other.exponent_) {
      const auto difference{static_cast<std::uint64_t>(
          static_cast<std::int64_t>(other.exponent_) - this->exponent_)};
      if (difference <= 18) {
        auto scaled =
            static_cast<sourcemeta::core::uint128_t>(right_coefficient) *
            POWERS_OF_10[difference];
        if (scaled <= static_cast<sourcemeta::core::uint128_t>(COMPACT_MAX)) {
          right_coefficient = static_cast<std::int64_t>(scaled);
        } else {
          needs_big = true;
        }

      } else {
        needs_big = true;
      }

    } else if (other.exponent_ < this->exponent_) {
      const auto difference{static_cast<std::uint64_t>(
          static_cast<std::int64_t>(this->exponent_) - other.exponent_)};
      if (difference <= 18) {
        auto scaled =
            static_cast<sourcemeta::core::uint128_t>(left_coefficient) *
            POWERS_OF_10[difference];
        if (scaled <= static_cast<sourcemeta::core::uint128_t>(COMPACT_MAX)) {
          left_coefficient = static_cast<std::int64_t>(scaled);
        } else {
          needs_big = true;
        }

      } else {
        needs_big = true;
      }
    }
  }

  if (needs_big) {
    auto left_big = coefficient_as_big(this->coefficient_,
                                       this->coefficient_high_, this->flags_);
    auto right_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);
    BigCoefficient::align_exponents(left_big, right_big, this->exponent_,
                                    other.exponent_);
    auto [result_big, result_negative] = BigCoefficient::add_signed(
        left_big, right_big, left_negative, right_negative);
    if (result_big.is_zero()) {
      result_negative = false;
    }

    // Storing the sum takes room of its own, and running out of it after the
    // operand gave its own room back would leave the operand pointing at
    // storage already handed in, which its destructor would hand in once more.
    // So the sum reaches somewhere that owns it first, and the operand only
    // gives up what it held once there is something to put in its place
    StagedResult staged;
    store_big_result(staged.coefficient, staged.coefficient_high, staged.flags,
                     std::move(result_big), result_negative);
    free_big_coefficient(this->coefficient_, this->flags_);
    this->coefficient_ = staged.coefficient;
    this->coefficient_high_ = staged.coefficient_high;
    this->flags_ = staged.flags;
    this->exponent_ = result_exponent;
    staged.release();
    return *this;
  }

  auto left_signed = left_negative ? -left_coefficient : left_coefficient;
  auto right_signed = right_negative ? -right_coefficient : right_coefficient;
  auto sum = left_signed + right_signed;

  std::int64_t result_coefficient;
  bool result_negative;
  if (sum < 0) {
    result_coefficient = -sum;
    result_negative = true;
  } else {
    result_coefficient = sum;
    result_negative = false;
  }

  if (result_coefficient == 0) {
    result_negative = false;
  }

  // A sum of two compact coefficients reaches one digit further than either of
  // them, so it can land beyond the compact range even though both addends sat
  // inside it. Storing it compact anyway would break the invariant the compact
  // arithmetic paths rely on, and the next addition over such a value overflows
  if (result_coefficient > COMPACT_MAX) {
    store_big_result(this->coefficient_, this->coefficient_high_, this->flags_,
                     BigCoefficient::from_uint64(
                         static_cast<std::uint64_t>(result_coefficient)),
                     result_negative);
    this->exponent_ = result_exponent;
    return *this;
  }

  this->coefficient_ = result_coefficient;
  this->exponent_ = result_exponent;
  this->flags_ = result_negative ? FLAG_SIGN : 0;

  return *this;
}

auto Decimal::operator-=(const Decimal &other) -> Decimal & {
  // Negating the right operand first would flip the sign that a NaN operand
  // must contribute to the result unchanged
  if (this->is_nan() || other.is_nan()) {
    *this = propagate_nan(*this, other);
    return *this;
  }

  return *this += (-other);
}

auto Decimal::operator*=(const Decimal &other) -> Decimal & {
  if (!this->is_finite() || !other.is_finite()) {
    if (this->is_nan() || other.is_nan()) {
      *this = propagate_nan(*this, other);
      return *this;
    }

    if (this->is_infinite()) {
      if (other.is_zero()) {
        *this = Decimal::nan();
        return *this;
      }

      if ((other.flags_ & FLAG_SIGN) != 0) {
        this->flags_ ^= FLAG_SIGN;
      }

      return *this;
    }

    // Neither operand is a NaN and this one stands within bounds, so the one
    // without them is the other
    assert(other.is_infinite());
    if (this->is_zero()) {
      *this = Decimal::nan();
      return *this;
    }

    auto sign = ((this->flags_ ^ other.flags_) & FLAG_SIGN);
    *this = other;
    this->flags_ =
        static_cast<std::uint8_t>((this->flags_ & ~FLAG_SIGN) | sign);
    return *this;
  }

  bool result_negative = ((this->flags_ ^ other.flags_) & FLAG_SIGN) != 0;
  auto result_exponent_64 =
      static_cast<std::int64_t>(this->exponent_) + other.exponent_;
  if (result_exponent_64 > std::numeric_limits<std::int32_t>::max() ||
      result_exponent_64 < std::numeric_limits<std::int32_t>::min()) {
    throw NumericOverflowError{};
  }

  if (((this->flags_ & FLAG_BIG) != 0) || ((other.flags_ & FLAG_BIG) != 0)) {
    auto left_big = coefficient_as_big(this->coefficient_,
                                       this->coefficient_high_, this->flags_);
    auto right_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);
    auto product = left_big.multiply(right_big);

    StagedResult staged;
    store_big_result(staged.coefficient, staged.coefficient_high, staged.flags,
                     std::move(product), result_negative);
    settle_exact_result(this->coefficient_, this->coefficient_high_,
                        this->exponent_, this->flags_, staged,
                        result_exponent_64);
    return *this;
  }

  auto product = static_cast<sourcemeta::core::uint128_t>(this->coefficient_) *
                 static_cast<sourcemeta::core::uint128_t>(other.coefficient_);

  StagedResult staged;
  if (product <= static_cast<sourcemeta::core::uint128_t>(COMPACT_MAX)) {
    staged.coefficient = static_cast<std::int64_t>(product);
    // The General Decimal Arithmetic Specification states that "the sign of
    // the result of a multiplication or division will be 1 only if the
    // operands have different signs", which holds for a zero product too
    staged.flags = result_negative ? FLAG_SIGN : 0;
  } else {
    auto left_big = coefficient_as_big(this->coefficient_,
                                       this->coefficient_high_, this->flags_);
    auto right_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);
    auto result = left_big.multiply(right_big);
    store_big_result(staged.coefficient, staged.coefficient_high, staged.flags,
                     std::move(result), result_negative);
  }

  settle_exact_result(this->coefficient_, this->coefficient_high_,
                      this->exponent_, this->flags_, staged,
                      result_exponent_64);
  return *this;
}

// A quotient is written out in full exactly when its expansion terminates,
// which it does when the divisor, once the factors it shares with the base are
// taken out of it, divides the dividend. Each of those factors is paid out of
// the dividend wherever the dividend carries it, and the positions the
// expansion then takes are the longer of the two runs left unpaid, since a
// dividend widened by that many reaches a remainder of nothing. What is left
// over otherwise divides the base nowhere, so no number of positions ever
// clears it and the expansion runs on without end
auto terminating_fraction_digits(const BigCoefficient &dividend,
                                 const BigCoefficient &divisor)
    -> std::optional<std::uint32_t> {
  auto remaining = divisor.clone();

  std::uint32_t twos = 0;
  while (remaining.is_divisible_by_base_factor(2)) {
    remaining.divide_by_base_factor(2);
    twos++;
  }

  std::uint32_t fives = 0;
  while (remaining.is_divisible_by_base_factor(5)) {
    remaining.divide_by_base_factor(5);
    fives++;
  }

  // Taking the factors out of a copy of the dividend is what tells a paid
  // factor from an unpaid one, and the count of them bounds each walk, so a
  // dividend of nothing cannot keep one going
  if (twos > 0 || fives > 0) {
    auto reduced = dividend.clone();
    while (twos > 0 && reduced.is_divisible_by_base_factor(2)) {
      reduced.divide_by_base_factor(2);
      twos--;
    }

    while (fives > 0 && reduced.is_divisible_by_base_factor(5)) {
      reduced.divide_by_base_factor(5);
      fives--;
    }
  }

  const auto digits = twos > fives ? twos : fives;
  if (remaining.is_one()) {
    return digits;
  }

  const auto [whole, residue] = dividend.divide_modulo(remaining);
  if (residue.is_zero()) {
    return digits;
  }

  return std::nullopt;
}

auto Decimal::operator/=(const Decimal &other) -> Decimal & {
  if (this->is_nan() || other.is_nan()) {
    *this = propagate_nan(*this, other);
    return *this;
  }

  if (this->is_infinite() && other.is_infinite()) {
    throw NumericInvalidOperationError{};
  }

  if (this->is_infinite()) {
    if ((other.flags_ & FLAG_SIGN) != 0) {
      this->flags_ ^= FLAG_SIGN;
    }

    return *this;
  }

  if (other.is_zero()) {
    if (this->is_zero()) {
      throw NumericInvalidOperationError{};
    }

    throw NumericDivisionByZeroError{};
  }

  if (other.is_infinite()) {
    bool result_negative = ((this->flags_ ^ other.flags_) & FLAG_SIGN) != 0;
    free_big_coefficient(this->coefficient_, this->flags_);
    this->coefficient_ = 0;
    this->exponent_ = 0;
    this->flags_ = result_negative ? FLAG_SIGN : 0;
    return *this;
  }

  bool result_negative = ((this->flags_ ^ other.flags_) & FLAG_SIGN) != 0;

  auto dividend_big = coefficient_as_big(this->coefficient_,
                                         this->coefficient_high_, this->flags_);
  auto divisor_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);

  // An expansion that terminates is written out in full, so it is widened by
  // exactly the positions it takes and nothing of it is ever let go. Those
  // positions sit below the ideal exponent, and the lowest exponent the
  // storage spells is what limits how many of them there is room for, so an
  // expansion with no room to be written out is held to the working precision
  // like one that never terminates
  const auto terminating{
      terminating_fraction_digits(dividend_big, divisor_big)};
  const auto exponent_room{static_cast<std::int64_t>(this->exponent_) -
                           other.exponent_ -
                           std::numeric_limits<std::int32_t>::min()};
  const auto exact{terminating.has_value() &&
                   std::cmp_less_equal(terminating.value(), exponent_room)};

  // The specification lines the two coefficients up before the long division,
  // "while the coefficient of the dividend is less than the coefficient of the
  // divisor it is multiplied by 10", so a divisor spelled out in more digits
  // than the dividend needs that many more positions before the quotient
  // reaches the working precision at all. One position beyond it carries the
  // rounding decision. Only an expansion that runs on without end is held to
  // that precision, as it is the one case nothing else can bound
  auto guard_digits = static_cast<std::uint32_t>(WORKING_PRECISION) + 1;
  if (exact) {
    guard_digits = terminating.value();
  } else {
    const auto dividend_digits = dividend_big.digit_count();
    const auto divisor_digits = divisor_big.digit_count();
    if (divisor_digits > dividend_digits) {
      guard_digits +=
          static_cast<std::uint32_t>(divisor_digits - dividend_digits);
    }
  }

  // A zero dividend yields a zero quotient whatever the divisor, so it is not
  // widened to reach a precision it can never carry
  auto scaled = dividend_big.is_zero()
                    ? dividend_big.clone()
                    : dividend_big.multiply_pow10(guard_digits);
  auto [quotient, remainder] = scaled.divide_modulo(divisor_big);

  // Two exponents at opposite ends of their range are further apart than that
  // range can hold, so the result is worked out more widely and only narrowed
  // once it is final
  auto result_exponent = static_cast<std::int64_t>(this->exponent_) -
                         other.exponent_ - guard_digits;

  // The General Decimal Arithmetic Specification states that "after the
  // division, if the result is exact then the coefficient and exponent giving
  // the correct value and with the exponent closest to the ideal exponent is
  // returned", the ideal being "the exponent of the dividend less the exponent
  // of the divisor". The division above works below that ideal by as many
  // positions as it took to reach the working precision, so an exact quotient
  // hands back as many of its trailing zeros as it takes to climb there, and an
  // exact zero reaches it outright
  const bool residue{!remainder.is_zero()};
  if (!residue) {
    if (quotient.is_zero()) {
      result_exponent += guard_digits;
    } else {
      result_exponent += quotient.strip_trailing_zeros(
          static_cast<std::int32_t>(guard_digits));
    }
  }

  const auto quotient_digits = quotient.digit_count();

  StagedResult staged;
  // The specification states that "the sign of the result of a multiplication
  // or division will be 1 only if the operands have different signs", which
  // holds for a zero quotient too
  store_big_result(staged.coefficient, staged.coefficient_high, staged.flags,
                   std::move(quotient), result_negative);

  // The expansion terminates and there was room to write it out, so the
  // quotient is the correct value the specification asks be returned and every
  // digit of it is kept. A terminating expansion with no room reaches here as
  // well, and rounding it is what brings it back inside the exponent range
  if (exact) {
    assert(!residue);
    settle_exact_result(this->coefficient_, this->coefficient_high_,
                        this->exponent_, this->flags_, staged, result_exponent);
    return *this;
  }

  // The specification rounds the quotient "taking into account the remainder
  // from the division", so what the long division left behind decides a tie
  // among the positions the working precision drops
  check_rounded_exponent(result_exponent, quotient_digits);
  settle_rounded_result(this->coefficient_, this->coefficient_high_,
                        this->exponent_, this->flags_, staged, result_exponent,
                        residue);
  return *this;
}

auto Decimal::operator%=(const Decimal &other) -> Decimal & {
  if (this->is_nan() || other.is_nan()) {
    *this = propagate_nan(*this, other);
    return *this;
  }

  if (other.is_zero()) {
    throw NumericInvalidOperationError{};
  }

  if (this->is_infinite()) {
    *this = Decimal::nan();
    return *this;
  }

  if (other.is_infinite()) {
    return *this;
  }

  // The General Decimal Arithmetic Specification defines remainder as "the
  // residue of the dividend after the operation of calculating integer
  // division" and states that "the sign of the result, if non-zero, is the
  // same as that of the original dividend", so the result is derived from
  // the exact big integer division rather than from rounded arithmetic
  Decimal dividend_magnitude{*this};
  dividend_magnitude.flags_ =
      static_cast<std::uint8_t>(dividend_magnitude.flags_ & ~FLAG_SIGN);
  Decimal divisor_magnitude{other};
  divisor_magnitude.flags_ =
      static_cast<std::uint8_t>(divisor_magnitude.flags_ & ~FLAG_SIGN);

  // A divisor the dividend does not reach leaves the dividend as the residue,
  // though the exponent of the result is still the lower of the two, so a
  // divisor sitting below the dividend carries it down there and goes the
  // general way
  if (dividend_magnitude < divisor_magnitude &&
      this->exponent_ <= other.exponent_) {
    this->flags_ =
        static_cast<std::uint8_t>(this->flags_ & ~FLAG_INTEGER_LITERAL);
    return *this;
  }

  bool result_negative = (this->flags_ & FLAG_SIGN) != 0;
  auto result_exponent = std::min(this->exponent_, other.exponent_);

  auto dividend_big = coefficient_as_big(this->coefficient_,
                                         this->coefficient_high_, this->flags_);
  auto divisor_big = coefficient_as_big(other.coefficient_,
                                        other.coefficient_high_, other.flags_);

  auto exponent_difference =
      static_cast<std::int64_t>(this->exponent_) - other.exponent_;
  auto remainder = dividend_big.modulo_scaled(divisor_big, exponent_difference);

  // The residue reaches somewhere that owns it before the dividend gives up
  // what it held, so that running out of room to store it never leaves the
  // dividend pointing at storage it has already handed in
  StagedResult staged;
  store_big_result(staged.coefficient, staged.coefficient_high, staged.flags,
                   std::move(remainder), result_negative);
  free_big_coefficient(this->coefficient_, this->flags_);
  this->coefficient_ = staged.coefficient;
  this->coefficient_high_ = staged.coefficient_high;
  this->flags_ = staged.flags;
  this->exponent_ = result_exponent;
  staged.release();
  return *this;
}

auto Decimal::operator+(const Decimal &other) const -> Decimal {
  Decimal result{*this};
  result += other;
  return result;
}

auto Decimal::operator-(const Decimal &other) const -> Decimal {
  Decimal result{*this};
  result -= other;
  return result;
}

auto Decimal::operator*(const Decimal &other) const -> Decimal {
  Decimal result{*this};
  result *= other;
  return result;
}

auto Decimal::operator/(const Decimal &other) const -> Decimal {
  Decimal result{*this};
  result /= other;
  return result;
}

auto Decimal::operator%(const Decimal &other) const -> Decimal {
  Decimal result{*this};
  result %= other;
  return result;
}

auto Decimal::operator-() const -> Decimal {
  Decimal result{*this};
  result.flags_ ^= FLAG_SIGN;
  return result;
}

auto Decimal::operator+() const -> Decimal {
  return *this;
}

auto Decimal::operator++() -> Decimal & {
  *this += Decimal{1};
  return *this;
}

auto Decimal::operator++(int) -> Decimal {
  Decimal result{*this};
  ++(*this);
  return result;
}

auto Decimal::operator--() -> Decimal & {
  *this -= Decimal{1};
  return *this;
}

auto Decimal::operator--(int) -> Decimal {
  Decimal result{*this};
  --(*this);
  return result;
}

} // namespace sourcemeta::core
