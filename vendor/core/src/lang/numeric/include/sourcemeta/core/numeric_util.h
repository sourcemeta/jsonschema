#ifndef SOURCEMETA_CORE_NUMERIC_UTIL_H_
#define SOURCEMETA_CORE_NUMERIC_UTIL_H_

#include <sourcemeta/core/numeric_decimal.h>

#include <algorithm>   // std::max
#include <bit>         // std::bit_cast, std::bit_width, std::countr_zero
#include <cassert>     // assert
#include <cmath>       // std::modf, std::floor, std::isfinite
#include <concepts>    // std::floating_point, std::integral, std::same_as
#include <cstdint>     // std::uint8_t, std::int64_t, std::uint64_t,
                       // std::uint32_t
#include <limits>      // std::numeric_limits
#include <type_traits> // std::conditional_t
#include <utility>     // std::cmp_greater_equal, std::cmp_less_equal

namespace sourcemeta::core {

/// @ingroup numeric
/// Convert a value to a Decimal, returning a copy if it is already one
template <typename T> auto to_decimal(const T &value) -> Decimal {
  if constexpr (std::same_as<T, Decimal>) {
    return value;
  } else {
    return Decimal{value};
  }
}

/// @ingroup numeric
/// A type that is either a Decimal or a built-in integral type
template <typename T>
concept decimal_or_integral = std::same_as<T, Decimal> || std::integral<T>;

/// @ingroup numeric
/// True when at least one of the given types is a Decimal
template <typename... Ts>
concept any_decimal = (std::same_as<Ts, Decimal> || ...);

/// @ingroup numeric
/// Check whether the given character is an ASCII decimal digit (`'0'`-`'9'`).
/// For example:
///
/// ```cpp
/// #include <sourcemeta/core/numeric.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_digit('0'));
/// assert(sourcemeta::core::is_digit('9'));
/// assert(!sourcemeta::core::is_digit('a'));
/// assert(!sourcemeta::core::is_digit(' '));
/// ```
constexpr auto is_digit(const char character) -> bool {
  return character >= '0' && character <= '9';
}

/// @ingroup numeric
/// Check whether the given character is a non-zero ASCII decimal digit
/// (`'1'`-`'9'`). For example:
///
/// ```cpp
/// #include <sourcemeta/core/numeric.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_positive_digit('1'));
/// assert(sourcemeta::core::is_positive_digit('9'));
/// assert(!sourcemeta::core::is_positive_digit('0'));
/// assert(!sourcemeta::core::is_positive_digit('a'));
/// ```
constexpr auto is_positive_digit(const char character) -> bool {
  return character >= '1' && character <= '9';
}

/// @ingroup numeric
/// Check whether a value fits in an unsigned 8-bit byte. A value standing
/// between two whole numbers does not fit one
template <typename T> constexpr auto is_byte(const T &value) -> bool {
  if constexpr (std::same_as<T, Decimal>) {
    return value.is_finite() && value.is_integral() && value >= Decimal{0} &&
           value <= Decimal{255};
  } else if constexpr (std::floating_point<T>) {
    // A byte counts in whole numbers, so a value standing between two of them
    // is no more one than a value standing outside the range at all, which is
    // what the decimal above asks of its own value too
    return value >= 0 && value <= std::numeric_limits<std::uint8_t>::max() &&
           static_cast<T>(static_cast<std::uint8_t>(value)) == value;
  } else {
    return value >= 0 && value <= std::numeric_limits<std::uint8_t>::max();
  }
}

/// @ingroup numeric
/// Compute the floor of the division of two integral values. Supports
/// primitive integers, Decimal operands, and mixed combinations.
template <typename Dividend, typename Divisor>
  requires decimal_or_integral<Dividend> && decimal_or_integral<Divisor>
auto divide_floor(const Dividend &dividend, const Divisor &divisor) {
  if constexpr (any_decimal<Dividend, Divisor>) {
    Decimal decimal_dividend{to_decimal(dividend)};
    const Decimal decimal_divisor{to_decimal(divisor)};
    assert(decimal_dividend.is_integral());
    assert(decimal_divisor.is_integral());
    assert(decimal_divisor > Decimal{0});
    if (decimal_divisor == Decimal{1}) {
      return decimal_dividend;
    }
    if (decimal_dividend >= Decimal{0}) {
      return decimal_dividend.divide_integer(decimal_divisor);
    }
    // The dividend is held to being integral above, which leaves out a value
    // that is not a number, so the branch above settles that what reaches here
    // is negative and negating it is what makes it absolute
    const Decimal absolute_dividend{-decimal_dividend};
    const Decimal quotient{absolute_dividend.divide_integer(decimal_divisor)};
    if (absolute_dividend % decimal_divisor == Decimal{0}) {
      return -quotient;
    }
    return -(quotient + Decimal{1});

  } else {
    const auto signed_dividend{static_cast<std::int64_t>(dividend)};
    const auto unsigned_divisor{static_cast<std::uint64_t>(divisor)};
    assert(unsigned_divisor > 0);
    if (unsigned_divisor == 1) {
      return signed_dividend;
    }
    if (signed_dividend >= 0) {
      return static_cast<std::int64_t>(
          static_cast<std::uint64_t>(signed_dividend) / unsigned_divisor);
    } // Negate in unsigned to avoid UB for INT64_MIN
    const std::uint64_t absolute_dividend{
        static_cast<std::uint64_t>(0) -
        static_cast<std::uint64_t>(signed_dividend)};
    return -(static_cast<std::int64_t>(
        1 + ((absolute_dividend - 1) / unsigned_divisor)));
  }
}

/// @ingroup numeric
/// Compute the ceiling of the division of two integral values. Supports
/// primitive integers, Decimal operands, and mixed combinations.
template <typename Dividend, typename Divisor>
  requires decimal_or_integral<Dividend> && decimal_or_integral<Divisor>
auto divide_ceil(const Dividend &dividend, const Divisor &divisor) {
  if constexpr (any_decimal<Dividend, Divisor>) {
    Decimal decimal_dividend{to_decimal(dividend)};
    const Decimal decimal_divisor{to_decimal(divisor)};
    assert(decimal_dividend.is_integral());
    assert(decimal_divisor.is_integral());
    assert(decimal_divisor > Decimal{0});
    if (decimal_divisor == Decimal{1}) {
      return decimal_dividend;
    }
    if (decimal_dividend >= Decimal{0}) {
      Decimal quotient{decimal_dividend.divide_integer(decimal_divisor)};
      if (decimal_dividend % decimal_divisor == Decimal{0}) {
        return quotient;
      }
      return quotient + Decimal{1};
    }
    // The dividend is held to being integral above, which leaves out a value
    // that is not a number, so the branch above settles that what reaches here
    // is negative and negating it is what makes it absolute
    const Decimal absolute_dividend{-decimal_dividend};
    return -(absolute_dividend.divide_integer(decimal_divisor));

  } else {
    const auto signed_dividend{static_cast<std::int64_t>(dividend)};
    const auto unsigned_divisor{static_cast<std::uint64_t>(divisor)};
    assert(unsigned_divisor > 0);
    if (unsigned_divisor == 1) {
      return signed_dividend;
    }
    if (signed_dividend >= 0) {
      if (static_cast<std::uint64_t>(signed_dividend) + unsigned_divisor <
          unsigned_divisor) {
        return static_cast<std::int64_t>(
            (static_cast<std::uint64_t>(signed_dividend) / unsigned_divisor) +
            1 - (1 / unsigned_divisor));
      }
      return static_cast<std::int64_t>(
          (static_cast<std::uint64_t>(signed_dividend) + unsigned_divisor - 1) /
          unsigned_divisor);

    } // Negate in unsigned to avoid UB for INT64_MIN
    return -(static_cast<std::int64_t>(
        (static_cast<std::uint64_t>(0) -
         static_cast<std::uint64_t>(signed_dividend)) /
        unsigned_divisor));
  }
}

/// @ingroup numeric
/// Count the number of multiples of a given multiplier that fall within
/// the closed range [minimum, maximum]. Supports primitive integers,
/// Decimal operands, and mixed combinations.
template <typename Minimum, typename Maximum, typename Multiplier>
  requires decimal_or_integral<Minimum> && decimal_or_integral<Maximum> &&
           decimal_or_integral<Multiplier>
auto count_multiples(const Minimum &minimum, const Maximum &maximum,
                     const Multiplier &multiplier) {
  if constexpr (any_decimal<Minimum, Maximum, Multiplier>) {
    const Decimal decimal_minimum{to_decimal(minimum)};
    const Decimal decimal_maximum{to_decimal(maximum)};
    const Decimal decimal_multiplier{to_decimal(multiplier)};
    assert(decimal_minimum.is_integral());
    assert(decimal_maximum.is_integral());
    assert(decimal_multiplier.is_integral());
    assert(decimal_minimum <= decimal_maximum);
    assert(decimal_multiplier > Decimal{0});
    return divide_floor(decimal_maximum, decimal_multiplier) -
           divide_floor(decimal_minimum - Decimal{1}, decimal_multiplier);
  } else {
    const auto signed_minimum{static_cast<std::int64_t>(minimum)};
    const auto signed_maximum{static_cast<std::int64_t>(maximum)};
    const auto signed_multiplier{static_cast<std::int64_t>(multiplier)};
    assert(signed_minimum <= signed_maximum);
    assert(signed_multiplier > 0);
    const auto unsigned_multiplier{
        static_cast<std::uint64_t>(signed_multiplier)};
    const auto multiples_to_maximum{
        divide_floor(signed_maximum, unsigned_multiplier)};
    const auto multiples_below_minimum{
        divide_floor(signed_minimum, unsigned_multiplier)};
    // Count the multiples up to the maximum and subtract those strictly below
    // the minimum. The lower bound is derived without forming one less than the
    // smallest value, which would overflow for the most negative input, and the
    // subtraction is performed in unsigned arithmetic so the difference cannot
    // overflow a signed integer
    const std::uint64_t minimum_is_multiple{
        signed_minimum % signed_multiplier == 0 ? 1U : 0U};
    return static_cast<std::uint64_t>(multiples_to_maximum) -
           static_cast<std::uint64_t>(multiples_below_minimum) +
           minimum_is_multiple;
  }
}

/// @ingroup numeric
/// The maximum value representable by an unsigned integer of T bits
// The upper-case spelling this constant would otherwise take collides with the
// UINT_MAX macro from the C standard library
template <unsigned int T>
// NOLINTNEXTLINE(readability-identifier-naming)
constexpr auto uint_max = [] -> std::uint64_t {
  static_assert(T > 0 && T < 64, "uint_max<T> requires 0 < T < 64");
  return (std::uint64_t{1} << T) - 1;
}();

/// @ingroup numeric
/// Check whether a value falls within the closed range [lower, higher]
/// using signed 64-bit bounds
template <typename T>
constexpr auto is_within(const T &value, const std::int64_t lower,
                         const std::int64_t higher) noexcept -> bool {
  // Compare across signedness without converting an unsigned value against a
  // negative bound, which would otherwise wrap the bound to a large positive
  return std::cmp_greater_equal(value, lower) &&
         std::cmp_less_equal(value, higher);
}

/// @ingroup numeric
/// Check whether a value falls within the closed range [lower, higher]
/// using unsigned 64-bit bounds
template <typename T>
constexpr auto is_within(const T &value, const std::uint64_t lower,
                         const std::uint64_t higher) noexcept -> bool {
  if constexpr (std::floating_point<T>) {
    // Two to the sixty fourth stands above every bound these parameters hold,
    // and is where the conversion below stops holding the whole part it takes
    constexpr T BEYOND_BOUNDS{static_cast<T>(std::uint64_t{1} << 63) *
                              static_cast<T>(2)};
    if (value >= 0 && value < BEYOND_BOUNDS) {
      // Weigh the whole part against the bounds as they are written rather
      // than against a conversion of them, since a bound too fine for the
      // format to hold rounds onto a value standing outside the range, and
      // turn away a fraction reaching past the upper bound, which falls
      // outside the range just as a larger whole number does
      const std::uint64_t whole{static_cast<std::uint64_t>(value)};
      return whole >= lower &&
             (whole < higher ||
              (whole == higher && static_cast<T>(whole) == value));
    }

    return false;
  } else {
    if (value >= 0) {
      return static_cast<std::uint64_t>(value) >= lower &&
             static_cast<std::uint64_t>(value) <= higher;
    }

    return false;
  }
}

/// @ingroup numeric
/// Check whether a Decimal value falls within the closed range
/// [lower, higher]
inline auto is_within(const Decimal &value, const Decimal &lower,
                      const Decimal &higher) -> bool {
  return value >= lower && value <= higher;
}

/// @ingroup numeric
/// Compute the absolute value of an integer or Decimal
template <typename T> auto abs(const T &value) {
  if constexpr (std::same_as<T, Decimal>) {
    return value.is_signed() ? -value : value;
  } else {
    if (value < 0) {
      // Negate in unsigned to avoid UB for INT64_MIN
      return static_cast<std::uint64_t>(0) - static_cast<std::uint64_t>(value);
    }
    return static_cast<std::uint64_t>(value);
  }
}

/// @ingroup numeric
/// Find the smallest exponent in [exponent_start, exponent_end] such that
/// base raised to the next power exceeds the given value, i.e.
/// `(base ^ exponent) <= value < (base ^ (exponent + 1))`. When no exponent in
/// the range satisfies that, the nearest bound of the range is the answer:
/// `exponent_start` when the value falls below every power the range offers,
/// and `exponent_end` when it reaches past all of them. The base must be two
/// or more: a base of one raises no power past the value it starts from, and a
/// base of zero names no power at all
constexpr auto closest_smallest_exponent(const std::uint64_t value,
                                         const std::uint8_t base,
                                         const std::uint8_t exponent_start,
                                         const std::uint8_t exponent_end)
    -> std::uint8_t {
  assert(exponent_start <= exponent_end);
  assert(base > 1);
  std::uint64_t result{1};
  std::uint8_t exponent{0};
  // Test whether the next power exceeds the value without forming it, since
  // the running power multiplied by the base could wrap the accumulator
  while (exponent < exponent_end && result <= value / base) {
    result *= base;
    exponent++;
  }

  return std::max(exponent, exponent_start);
}

/// @ingroup numeric
/// Correct IEEE 754 floating-point imprecision by rounding values that
/// are extremely close to the nearest integer
template <std::floating_point Real>
constexpr auto correct_ieee754(const Real value) -> Real {
  assert(std::isfinite(value));
  const Real threshold{static_cast<Real>(0.000000001)};
  const Real base{std::floor(value)};
  const Real next{base + 1};
  if (next - value <= threshold) {
    return next;
  }
  if (value - base <= threshold) {
    return base;
  }
  return value;
}

/// @ingroup numeric
/// Extract the integer digits and decimal point position from a
/// floating-point value. The point_position output indicates how many
/// digits from the right the decimal point sits.
template <std::integral Integer, std::floating_point Real>
constexpr auto real_digits(Real value, std::uint64_t &point_position)
    -> Integer {
  assert(std::isfinite(value));
  Real integral_part;
  std::uint64_t shifts{0};

  Real fractional_part{std::modf(value, &integral_part)};
  while (fractional_part != Real{0}) {
    value *= 10;
    shifts += 1;
    fractional_part = std::modf(correct_ieee754(value), &integral_part);
  }

  point_position = shifts;
  return static_cast<Integer>(std::floor(integral_part));
}

/// @ingroup numeric
/// Compare two floating-point values for equality within a small tolerance of
/// four units in the last place, which absorbs the rounding error a typical
/// computation accumulates. A NaN is never equal to anything, and an infinity
/// is equal only to the same infinity. For example:
///
/// ```cpp
/// #include <sourcemeta/core/numeric.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::real_equal(0.1 + 0.2, 0.3));
/// assert(!sourcemeta::core::real_equal(1.0, 2.0));
/// ```
template <std::floating_point Real>
  requires(sizeof(Real) == sizeof(std::uint32_t) ||
           sizeof(Real) == sizeof(std::uint64_t))
auto real_equal(const Real left, const Real right) -> bool {
  using Bits = std::conditional_t<sizeof(Real) == sizeof(std::uint32_t),
                                  std::uint32_t, std::uint64_t>;

  // A NaN equals nothing and an infinity equals only the same infinity, both
  // handled exactly here. Only finite values fall through to the tolerance
  // below, which would otherwise treat the largest finite value and infinity as
  // equal because their encodings are adjacent
  if (!std::isfinite(left) || !std::isfinite(right)) {
    return left == right;
  }

  // Map the sign-and-magnitude bit pattern to a biased ordering in which
  // adjacent representable values differ by one, so their distance counts the
  // units in the last place between them
  constexpr Bits SIGN_BIT{Bits{1} << ((8 * sizeof(Bits)) - 1)};
  const Bits left_bits{std::bit_cast<Bits>(left)};
  const Bits right_bits{std::bit_cast<Bits>(right)};
  const Bits left_biased{(SIGN_BIT & left_bits) != 0
                             ? static_cast<Bits>(~left_bits + Bits{1})
                             : static_cast<Bits>(SIGN_BIT | left_bits)};
  const Bits right_biased{(SIGN_BIT & right_bits) != 0
                              ? static_cast<Bits>(~right_bits + Bits{1})
                              : static_cast<Bits>(SIGN_BIT | right_bits)};
  constexpr Bits MAXIMUM_UNITS_IN_LAST_PLACE{4};
  return (left_biased >= right_biased
              ? left_biased - right_biased
              : right_biased - left_biased) <= MAXIMUM_UNITS_IN_LAST_PLACE;
}

/// @ingroup numeric
/// Check whether an integer is exactly one of the values an IEEE 754-2019
/// binary interchange format holds. Section 3.3 of that standard makes every
/// finite value of such a format an integral significand scaled by a power of
/// two. An integer scales by a non negative power of two whose leading bit sits
/// no higher than the width of the integer itself, which every format here
/// reaches, so the width of its odd part is all that can leave it outside. For
/// example:
///
/// ```cpp
/// #include <sourcemeta/core/numeric.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_representable_as<float>(16777215));
/// assert(!sourcemeta::core::is_representable_as<float>(16777217));
/// ```
template <std::floating_point Real, std::integral Integer>
constexpr auto is_representable_as(const Integer value) -> bool {
  static_assert(sizeof(Integer) <= sizeof(std::uint64_t),
                "The magnitude of the integer must fit in 64 bits");
  const auto magnitude{sourcemeta::core::abs(value)};
  return magnitude == 0 ||
         std::bit_width(magnitude >> std::countr_zero(magnitude)) <=
             std::numeric_limits<Real>::digits;
}

// The narrowing in the function below is reached only for a magnitude the
// guard before it admits. A caller naming a constant too large for the
// narrower format has that cast folded where the guard is not yet in play,
// though, and the fold is reported as an overflow. The push sits ahead of the
// documentation so that nothing comes between it and what it documents
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4756)
#endif

/// @ingroup numeric
/// Check whether a floating-point value is exactly one of the values a
/// narrower IEEE 754-2019 binary interchange format holds. The magnitude is
/// settled before narrowing, as a conversion the narrower format cannot reach
/// is not defined, and what returns from the round trip unchanged is what that
/// format holds exactly. A value too small for it falls to zero and fails that
/// comparison, while an infinity and every NaN belong to either format. For
/// example:
///
/// ```cpp
/// #include <sourcemeta/core/numeric.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_representable_as<float>(0.5));
/// assert(!sourcemeta::core::is_representable_as<float>(3.14));
/// ```
template <std::floating_point Real, std::floating_point Wider>
auto is_representable_as(const Wider value) -> bool {
  // A format whose significand and exponent range both cover those of another
  // holds every one of its values, which the width in bytes only stands in for
  if constexpr (std::numeric_limits<Real>::digits >=
                    std::numeric_limits<Wider>::digits &&
                std::numeric_limits<Real>::max_exponent >=
                    std::numeric_limits<Wider>::max_exponent &&
                std::numeric_limits<Real>::min_exponent <=
                    std::numeric_limits<Wider>::min_exponent) {
    return true;
  } else {
    if (!std::isfinite(value)) {
      return true;
    }

    constexpr auto LIMIT{static_cast<Wider>(std::numeric_limits<Real>::max())};
    // Bound the operand itself so constant folding cannot overflow the cast.
    const auto bounded{value > LIMIT || value < -LIMIT ? Wider{0} : value};
    return static_cast<Wider>(static_cast<Real>(bounded)) == value;
  }
}

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace sourcemeta::core

#endif
