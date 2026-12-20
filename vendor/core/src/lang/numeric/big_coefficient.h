#ifndef SOURCEMETA_CORE_NUMERIC_BIG_COEFFICIENT_H_
#define SOURCEMETA_CORE_NUMERIC_BIG_COEFFICIENT_H_

#include <sourcemeta/core/numeric_error.h>
#include <sourcemeta/core/numeric_uint128.h>

#include <algorithm>   // std::max, std::copy, std::fill, std::min
#include <array>       // std::array
#include <bit>         // std::endian
#include <cassert>     // assert
#include <cstdint>     // std::int32_t, std::int64_t, std::uint32_t,
                       // std::uint64_t, std::uintptr_t, std::uint8_t
#include <cstring>     // std::memcpy
#include <limits>      // std::numeric_limits
#include <string>      // std::string, std::to_string
#include <string_view> // std::string_view
#include <utility>     // std::cmp_less, std::pair, std::move

namespace {

constexpr std::uint8_t FLAG_SIGN = 0x01;
constexpr std::uint8_t FLAG_NAN = 0x02;
constexpr std::uint8_t FLAG_SNAN = 0x04;
constexpr std::uint8_t FLAG_INFINITE = 0x08;
constexpr std::uint8_t FLAG_BIG = 0x10;
constexpr std::uint8_t FLAG_HEAP = 0x20;
constexpr std::uint8_t FLAG_INTEGER_LITERAL = 0x40;

constexpr std::uint8_t SPECIAL_MASK =
    FLAG_NAN | FLAG_SNAN | FLAG_INFINITE | FLAG_BIG;

constexpr std::array<std::uint64_t, 20> POWERS_OF_10 = {{
    1ULL,                    // 10^0
    10ULL,                   // 10^1
    100ULL,                  // 10^2
    1000ULL,                 // 10^3
    10000ULL,                // 10^4
    100000ULL,               // 10^5
    1000000ULL,              // 10^6
    10000000ULL,             // 10^7
    100000000ULL,            // 10^8
    1000000000ULL,           // 10^9
    10000000000ULL,          // 10^10
    100000000000ULL,         // 10^11
    1000000000000ULL,        // 10^12
    10000000000000ULL,       // 10^13
    100000000000000ULL,      // 10^14
    1000000000000000ULL,     // 10^15
    10000000000000000ULL,    // 10^16
    100000000000000000ULL,   // 10^17
    1000000000000000000ULL,  // 10^18
    10000000000000000000ULL, // 10^19
}};

constexpr std::uint64_t BASE = 1000000000000000000ULL; // 10^18
constexpr std::int32_t BASE_DIGITS = 18;

// Lining two exponents up costs a digit for every step between them, and
// nothing here bounds that distance, as an exponent spans the whole of its own
// type. Two otherwise ordinary operands can therefore call for a coefficient of
// billions of digits. This holds any single coefficient to eight mebibytes,
// which is far wider than any decimal format calls for, and reports whatever
// asks for more as beyond what can be represented rather than allocating it
constexpr std::uint32_t MAXIMUM_WORDS = 1048576;

// How many digits are taken in one go, and what folding that many of them
// scales the running value by
constexpr std::uint32_t GATHERED_DIGITS = 8;
constexpr std::uint64_t GATHERED_SCALE = 100000000ULL; // 10^8

// Take eight digits in one go. Every byte of the word holds one digit once the
// bias that makes it a character is taken away, and the three multiplications
// fold the bytes into pairs, the pairs into quadruples, and the quadruples into
// the whole. Where the bytes of a word land is what makes the folding line up,
// so only the layout this is written for may use it
inline auto gather_digits(const char *digits) noexcept -> std::uint64_t {
  std::uint64_t word = 0;
  std::memcpy(&word, digits, sizeof(word));
  word -= static_cast<std::uint64_t>('0') * 0x0101010101010101ULL;
  const auto pairs = ((word * ((10ULL << 8) + 1)) >> 8) & 0x00FF00FF00FF00FFULL;
  const auto quadruples =
      ((pairs * ((100ULL << 16) + 1)) >> 16) & 0x0000FFFF0000FFFFULL;
  return (quadruples * ((10000ULL << 32) + 1)) >> 32;
}

// Fold a run of digits into one value. Folding one digit at a time makes every
// digit wait on the one before it, so as much of the run as possible is taken
// eight at a time instead, which both shortens the chain and does fewer
// multiplications. The caller guarantees the run holds nothing but digits
inline auto fold_digits(const char *digits, const std::uint32_t count) noexcept
    -> std::uint64_t {
  std::uint64_t value = 0;
  std::uint32_t index = 0;
  if constexpr (std::endian::native == std::endian::little) {
    while (index + GATHERED_DIGITS <= count) {
      value = (value * GATHERED_SCALE) + gather_digits(digits + index);
      index += GATHERED_DIGITS;
    }
  }

  while (index < count) {
    value = (value * 10) + static_cast<std::uint64_t>(digits[index] - '0');
    index += 1;
  }

  return value;
}

constexpr std::int64_t COMPACT_MAX =
    static_cast<std::int64_t>(BASE - 1); // 999999999999999999

class BigCoefficient {
  static constexpr std::uint32_t INLINE_CAPACITY = 4;
  // Every limb of the store stays written, and the ones at or past the length
  // stay zero, which is what lets a value of fewer limbs than the store holds
  // be read a limb at a time without reaching for one that was never written
  std::array<std::uint64_t, INLINE_CAPACITY> inline_words_{};

  [[nodiscard]] auto is_inline() const -> bool {
    return this->capacity <= INLINE_CAPACITY;
  }

public:
  std::uint64_t *words{nullptr};
  // A coefficient stands at a length of zero only between being built and
  // being given one, and after a move that leaves it for its destructor or for
  // an assignment over it, so every read of a value finds a limb to read
  std::uint32_t length{0};
  std::uint32_t capacity;

  explicit BigCoefficient(std::uint32_t requested_capacity) {
    if (requested_capacity > MAXIMUM_WORDS) {
      throw sourcemeta::core::NumericOverflowError{};
    }

    if (requested_capacity <= INLINE_CAPACITY) {
      this->words = this->inline_words_.data();
      this->capacity = INLINE_CAPACITY;
    } else {
      this->words = new std::uint64_t[requested_capacity]();
      this->capacity = requested_capacity;
    }
  }

  ~BigCoefficient() {
    if (!this->is_inline()) {
      delete[] this->words;
    }
  }

  BigCoefficient(BigCoefficient &&other) noexcept
      : length{other.length}, capacity{other.capacity} {
    if (other.is_inline()) {
      this->inline_words_ = other.inline_words_;
      this->words = this->inline_words_.data();
    } else {
      this->words = other.words;
      other.words = other.inline_words_.data();
    }

    other.inline_words_.fill(0);
    other.length = 0;
    other.capacity = INLINE_CAPACITY;
  }

  auto operator=(BigCoefficient &&other) noexcept -> BigCoefficient & {
    // Every assignment here takes a coefficient built on the spot, and a
    // compiler that is given one to assign over itself says so
    assert(this != &other);
    if (!this->is_inline()) {
      delete[] this->words;
    }

    this->length = other.length;
    this->capacity = other.capacity;
    if (other.is_inline()) {
      this->inline_words_ = other.inline_words_;
      this->words = this->inline_words_.data();
    } else {
      this->words = other.words;
      other.words = other.inline_words_.data();
    }

    other.inline_words_.fill(0);
    other.length = 0;
    other.capacity = INLINE_CAPACITY;
    return *this;
  }

  BigCoefficient(const BigCoefficient &) = delete;
  auto operator=(const BigCoefficient &) -> BigCoefficient & = delete;

  [[nodiscard]] auto clone() const -> BigCoefficient {
    BigCoefficient result{this->length};
    result.length = this->length;
    std::copy(this->words, this->words + this->length, result.words);
    return result;
  }

  auto trim() -> void {
    while (this->length > 1 && this->words[this->length - 1] == 0) {
      this->length--;
    }
  }

  // A coefficient stands at a length of zero only before it is given one and
  // after a move has emptied it, and neither is read for its value, while no
  // producer leaves an empty limb standing on top of what it hands back, so a
  // zero is the single limb that holds nothing
  [[nodiscard]] auto is_zero() const -> bool {
    return this->length == 1 && this->words[0] == 0;
  }

  [[nodiscard]] auto is_one() const -> bool {
    return this->length == 1 && this->words[0] == 1;
  }

  // Every limb above the lowest holds a whole number of bases, and a factor of
  // the base divides the base, so what the lowest limb leaves behind is what
  // the whole coefficient leaves behind
  [[nodiscard]] auto
  is_divisible_by_base_factor(const std::uint64_t divisor) const -> bool {
    return this->words[0] % divisor == 0;
  }

  [[nodiscard]] auto digit_count() const -> std::uint64_t {
    if (this->is_zero()) {
      return 1;
    }

    auto top_word = this->words[this->length - 1];
    std::uint64_t top_digits = 0;
    while (top_word > 0) {
      top_word /= 10;
      top_digits++;
    }
    return top_digits +
           (static_cast<std::uint64_t>(this->length - 1) * BASE_DIGITS);
  }

  // Only a coefficient the decimal holds on the heap is spelled out this way,
  // and one reaches that heap at three limbs. A coefficient stands at a length
  // of zero only before it is given one and after a move has emptied it, and
  // neither reaches here, so there is always a top limb to read
  [[nodiscard]] auto to_string() const -> std::string {
    assert(!this->is_zero());
    std::string result;
    auto top = this->words[this->length - 1];
    result += std::to_string(top);

    for (auto index = this->length - 1; index > 0; index--) {
      auto word_string = std::to_string(this->words[index - 1]);
      result.append(static_cast<std::size_t>(BASE_DIGITS) - word_string.size(),
                    '0');
      result += word_string;
    }

    return result;
  }

  // Stripping no more than a given number of digits lets a caller climb to an
  // exponent it must not pass
  auto strip_trailing_zeros(
      const std::int32_t maximum = std::numeric_limits<std::int32_t>::max())
      -> std::int32_t {
    // A coefficient stands at a length of zero only before it is given one and
    // after a move has emptied it, and neither reaches here, while a zero
    // reaches here as a single limb, since no producer leaves an empty limb
    // standing on top, so the one state left to turn away is the zero
    assert(!this->is_zero());
    if (maximum <= 0) {
      return 0;
    }

    std::int32_t total_stripped = 0;

    // A coefficient that is not zero holds something somewhere, so the walk up
    // the empty limbs is stopped by the top limb if nothing below stops it
    // first, which leaves that limb for the value to stand in
    std::uint32_t zero_words = 0;
    while (zero_words + 1 < this->length && this->words[zero_words] == 0) {
      zero_words++;
    }

    zero_words =
        std::min(zero_words, static_cast<std::uint32_t>(maximum / BASE_DIGITS));

    if (zero_words > 0) {
      std::copy(this->words + zero_words, this->words + this->length,
                this->words);
      this->length -= zero_words;
      // What the shift leaves behind is no longer part of the value
      std::fill(this->words + this->length,
                this->words + this->length + zero_words, 0ULL);
      total_stripped += static_cast<std::int32_t>(zero_words) * BASE_DIGITS;
    }

    // Each word holds a fixed slice of the whole number, so dividing by 10 must
    // carry the remainder of every higher word into the word below
    while (total_stripped < maximum && this->words[0] % 10 == 0) {
      std::uint64_t borrow = 0;
      for (auto index = this->length; index > 0; index--) {
        const auto word = this->words[index - 1];
        this->words[index - 1] = (word / 10) + (borrow * (BASE / 10));
        borrow = word % 10;
      }

      if (this->length > 1 && this->words[this->length - 1] == 0) {
        this->length--;
      }

      total_stripped++;
    }

    return total_stripped;
  }

  // A divisor that the word base is a multiple of divides each word in place,
  // carrying what one word leaves over into the word below, the same way that
  // stripping a trailing zero does. The caller establishes that the whole
  // number divides evenly, which the word base being a multiple of the divisor
  // reduces to the lowest word doing so
  auto divide_by_base_factor(const std::uint64_t divisor) -> void {
    std::uint64_t borrow = 0;
    for (auto index = this->length; index > 0; index--) {
      const auto word = this->words[index - 1];
      this->words[index - 1] = (word / divisor) + (borrow * (BASE / divisor));
      borrow = word % divisor;
    }

    if (this->length > 1 && this->words[this->length - 1] == 0) {
      this->length--;
    }
  }

  [[nodiscard]] auto compare(const BigCoefficient &other) const -> int {
    if (this->length != other.length) {
      return this->length < other.length ? -1 : 1;
    }

    for (auto index = this->length; index > 0; index--) {
      if (this->words[index - 1] != other.words[index - 1]) {
        return this->words[index - 1] < other.words[index - 1] ? -1 : 1;
      }
    }

    return 0;
  }

  [[nodiscard]] auto add(const BigCoefficient &other) const -> BigCoefficient {
    auto max_length = std::max(this->length, other.length);
    BigCoefficient result{max_length + 1};
    std::uint64_t carry = 0;
    for (std::uint32_t index = 0; index < max_length; index++) {
      sourcemeta::core::uint128_t sum = carry;
      if (index < this->length) {
        sum += this->words[index];
      }

      if (index < other.length) {
        sum += other.words[index];
      }

      result.words[index] = static_cast<std::uint64_t>(sum % BASE);
      carry = static_cast<std::uint64_t>(sum / BASE);
    }

    result.length = max_length;
    if (carry > 0) {
      result.words[result.length] = carry;
      result.length++;
    }

    result.trim();
    return result;
  }

  [[nodiscard]] auto subtract(const BigCoefficient &other) const
      -> BigCoefficient {
    BigCoefficient result{this->length};
    std::int64_t borrow = 0;
    for (std::uint32_t index = 0; index < this->length; index++) {
      auto left_word = static_cast<std::int64_t>(this->words[index]);
      std::int64_t right_word = 0;
      if (index < other.length) {
        right_word = static_cast<std::int64_t>(other.words[index]);
      }

      auto difference = left_word - right_word - borrow;
      if (difference < 0) {
        difference += static_cast<std::int64_t>(BASE);
        borrow = 1;
      } else {
        borrow = 0;
      }

      result.words[index] = static_cast<std::uint64_t>(difference);
    }

    result.length = this->length;
    result.trim();
    return result;
  }

  [[nodiscard]] auto multiply(const BigCoefficient &other) const
      -> BigCoefficient {
    auto result_length = this->length + other.length;
    BigCoefficient result{result_length};
    result.length = result_length;
    std::fill(result.words, result.words + result_length, 0ULL);

    for (std::uint32_t index_left = 0; index_left < this->length;
         index_left++) {
      sourcemeta::core::uint128_t carry = 0;
      for (std::uint32_t index_right = 0; index_right < other.length;
           index_right++) {
        auto position = index_left + index_right;
        auto product =
            (static_cast<sourcemeta::core::uint128_t>(this->words[index_left]) *
             other.words[index_right]) +
            result.words[position] + carry;
        result.words[position] = static_cast<std::uint64_t>(product % BASE);
        carry = product / BASE;
      }

      if (carry > 0) {
        result.words[index_left + other.length] +=
            static_cast<std::uint64_t>(carry);
      }
    }

    result.trim();
    return result;
  }

  [[nodiscard]] auto multiply_pow10(std::uint32_t power) const
      -> BigCoefficient {
    if (power == 0) {
      return this->clone();
    }

    auto full_words = power / BASE_DIGITS;
    auto residual = power % BASE_DIGITS;
    BigCoefficient result{this->length + full_words + 1};

    std::fill(result.words, result.words + full_words, 0ULL);
    std::copy(this->words, this->words + this->length,
              result.words + full_words);
    result.length = this->length + full_words;

    if (residual > 0) {
      auto multiplier = POWERS_OF_10[residual];
      sourcemeta::core::uint128_t carry = 0;
      for (std::uint32_t index = full_words; index < result.length; index++) {
        auto product =
            (static_cast<sourcemeta::core::uint128_t>(result.words[index]) *
             multiplier) +
            carry;
        result.words[index] = static_cast<std::uint64_t>(product % BASE);
        carry = product / BASE;
      }

      if (carry > 0) {
        result.words[result.length] = static_cast<std::uint64_t>(carry);
        result.length++;
      }
    }

    result.trim();
    return result;
  }

  [[nodiscard]] auto divide_modulo(const BigCoefficient &divisor) const
      -> std::pair<BigCoefficient, BigCoefficient> {
    auto compare_result = this->compare(divisor);
    if (compare_result < 0) {
      BigCoefficient quotient{1};
      quotient.words[0] = 0;
      quotient.length = 1;
      return {std::move(quotient), this->clone()};
    }

    if (compare_result == 0) {
      BigCoefficient quotient{1};
      quotient.words[0] = 1;
      quotient.length = 1;
      BigCoefficient remainder{1};
      remainder.words[0] = 0;
      remainder.length = 1;
      return {std::move(quotient), std::move(remainder)};
    }

    // A division by nothing has an answer of its own that this one cannot
    // give, and every caller settles it before reaching here
    assert(!divisor.is_zero());

    // Taking a divisor of one limb apart here, rather than only the single
    // limb it is, is what leaves the long division below with the two limbs it
    // reads. Saying it this way keeps that fact where the range propagation of
    // a warnings-as-errors build can see it, which an assertion would not,
    // since the builds that need it are the ones that drop assertions
    if (divisor.length <= 1) {
      BigCoefficient quotient{this->length};
      quotient.length = this->length;
      sourcemeta::core::uint128_t remainder = 0;
      for (auto index = this->length; index > 0; index--) {
        auto current = (remainder * BASE) + this->words[index - 1];
        quotient.words[index - 1] =
            static_cast<std::uint64_t>(current / divisor.words[0]);
        remainder = current % divisor.words[0];
      }

      quotient.trim();
      BigCoefficient remainder_big{1};
      remainder_big.words[0] = static_cast<std::uint64_t>(remainder);
      remainder_big.length = 1;
      return {std::move(quotient), std::move(remainder_big)};
    }

    // Long division per Knuth, The Art of Computer Programming, volume 2,
    // section 4.3.1, algorithm D, which normalizes both operands so that the
    // top divisor word is at least half the base. This guarantees that each
    // trial quotient word is at most one in excess after the two word
    // correction test, so the cost is quadratic in the word count instead of
    // linear in the magnitude of the quotient
    auto normalizer = BASE / (divisor.words[divisor.length - 1] + 1);

    BigCoefficient normalized_divisor{divisor.length};
    normalized_divisor.length = divisor.length;
    sourcemeta::core::uint128_t normalize_carry = 0;
    for (std::uint32_t index = 0; index < divisor.length; index++) {
      auto product =
          (static_cast<sourcemeta::core::uint128_t>(divisor.words[index]) *
           normalizer) +
          normalize_carry;
      normalized_divisor.words[index] =
          static_cast<std::uint64_t>(product % BASE);
      normalize_carry = product / BASE;
    }

    BigCoefficient normalized_dividend{this->length + 1};
    normalized_dividend.length = this->length + 1;
    normalize_carry = 0;
    for (std::uint32_t index = 0; index < this->length; index++) {
      auto product =
          (static_cast<sourcemeta::core::uint128_t>(this->words[index]) *
           normalizer) +
          normalize_carry;
      normalized_dividend.words[index] =
          static_cast<std::uint64_t>(product % BASE);
      normalize_carry = product / BASE;
    }

    normalized_dividend.words[this->length] =
        static_cast<std::uint64_t>(normalize_carry);

    auto quotient_length = this->length - divisor.length + 1;
    BigCoefficient quotient{quotient_length};
    quotient.length = quotient_length;

    auto top_divisor_word = normalized_divisor.words[divisor.length - 1];
    auto next_divisor_word = normalized_divisor.words[divisor.length - 2];

    for (auto position = quotient_length; position > 0;) {
      position--;
      auto numerator =
          (static_cast<sourcemeta::core::uint128_t>(
               normalized_dividend.words[position + divisor.length]) *
           BASE) +
          normalized_dividend.words[position + divisor.length - 1];
      auto trial_word = numerator / top_divisor_word;
      auto trial_remainder = numerator % top_divisor_word;
      while (trial_word >= BASE ||
             trial_word * next_divisor_word >
                 (trial_remainder * BASE) +
                     normalized_dividend.words[position + divisor.length - 2]) {
        trial_word -= 1;
        trial_remainder += top_divisor_word;
        if (trial_remainder >= BASE) {
          break;
        }
      }

      std::uint64_t borrow = 0;
      for (std::uint32_t index = 0; index < divisor.length; index++) {
        auto subtrahend =
            (trial_word * normalized_divisor.words[index]) + borrow;
        auto subtrahend_low = static_cast<std::uint64_t>(subtrahend % BASE);
        borrow = static_cast<std::uint64_t>(subtrahend / BASE);
        auto &word = normalized_dividend.words[position + index];
        if (word < subtrahend_low) {
          word += BASE - subtrahend_low;
          borrow++;
        } else {
          word -= subtrahend_low;
        }
      }

      auto top_word = normalized_dividend.words[position + divisor.length];
      if (top_word < borrow) {
        trial_word -= 1;
        std::uint64_t add_carry = 0;
        for (std::uint32_t index = 0; index < divisor.length; index++) {
          auto &word = normalized_dividend.words[position + index];
          auto sum = word + normalized_divisor.words[index] + add_carry;
          if (sum >= BASE) {
            word = sum - BASE;
            add_carry = 1;
          } else {
            word = sum;
            add_carry = 0;
          }
        }

        normalized_dividend.words[position + divisor.length] =
            top_word + add_carry - borrow;
      } else {
        normalized_dividend.words[position + divisor.length] =
            top_word - borrow;
      }

      quotient.words[position] = static_cast<std::uint64_t>(trial_word);
    }

    BigCoefficient remainder{divisor.length};
    remainder.length = divisor.length;
    sourcemeta::core::uint128_t denormalize_carry = 0;
    for (auto index = divisor.length; index > 0; index--) {
      auto current =
          (denormalize_carry * BASE) + normalized_dividend.words[index - 1];
      remainder.words[index - 1] =
          static_cast<std::uint64_t>(current / normalizer);
      denormalize_carry = current % normalizer;
    }

    quotient.trim();
    remainder.trim();
    return {std::move(quotient), std::move(remainder)};
  }

  [[nodiscard]] auto multiply_modulo(const BigCoefficient &other,
                                     const BigCoefficient &modulus) const
      -> BigCoefficient {
    auto product = this->multiply(other);
    return product.divide_modulo(modulus).second;
  }

  [[nodiscard]] static auto pow10_modulo(std::uint64_t power,
                                         const BigCoefficient &modulus)
      -> BigCoefficient {
    BigCoefficient base{1};
    base.words[0] = 10;
    base.length = 1;
    base = base.divide_modulo(modulus).second;

    BigCoefficient result{1};
    result.words[0] = 1;
    result.length = 1;
    result = result.divide_modulo(modulus).second;

    auto remaining = power;
    while (remaining > 0) {
      if ((remaining & 1) != 0u) {
        result = result.multiply_modulo(base, modulus);
      }

      remaining >>= 1;
      if (remaining > 0) {
        base = base.multiply_modulo(base, modulus);
      }
    }

    return result;
  }

  // The exponent difference between two decimal operands can reach billions,
  // so scaling the dividend coefficient digit by digit before dividing would
  // materialize gigabytes. When the dividend carries the larger exponent,
  // reducing it first and folding the scale in through modular exponentiation
  // keeps every intermediate bounded by the divisor size. When the divisor
  // carries the larger exponent, its coefficient is scaled up by the full
  // difference, so callers must first rule out dividends smaller in magnitude
  // than the divisor, which bounds that scaling by the dividend digit count
  [[nodiscard]] auto modulo_scaled(const BigCoefficient &divisor,
                                   std::int64_t exponent_difference) const
      -> BigCoefficient {
    if (exponent_difference > 0) {
      auto reduced = this->divide_modulo(divisor).second;
      auto scale = pow10_modulo(static_cast<std::uint64_t>(exponent_difference),
                                divisor);
      return reduced.multiply_modulo(scale, divisor);
    }

    if (exponent_difference < 0) {
      auto scaled_divisor = divisor.multiply_pow10(
          static_cast<std::uint32_t>(-exponent_difference));
      return this->divide_modulo(scaled_divisor).second;
    }

    return this->divide_modulo(divisor).second;
  }

  [[nodiscard]] static auto from_uint64(std::uint64_t value) -> BigCoefficient {
    if (value < BASE) {
      BigCoefficient result{1};
      result.words[0] = value;
      result.length = 1;
      return result;
    }

    BigCoefficient result{2};
    result.words[0] = value % BASE;
    result.words[1] = value / BASE;
    result.length = 2;
    return result;
  }

  [[nodiscard]] static auto from_digits(const char *digits, std::uint32_t count)
      -> BigCoefficient {
    auto word_count = (count + BASE_DIGITS - 1) / BASE_DIGITS;
    BigCoefficient result{word_count};
    result.length = word_count;

    for (std::uint32_t word_index = 0; word_index < word_count; word_index++) {
      std::uint64_t word = 0;
      auto end_position = count - (word_index * BASE_DIGITS);
      auto start_position =
          end_position > static_cast<std::uint32_t>(BASE_DIGITS)
              ? end_position - static_cast<std::uint32_t>(BASE_DIGITS)
              : 0U;
      word =
          fold_digits(digits + start_position, end_position - start_position);
      result.words[word_index] = word;
    }

    result.trim();
    return result;
  }

  [[nodiscard]] auto to_uint128(std::int32_t exponent) const
      -> sourcemeta::core::uint128_t {
    // A negative exponent on an integral value means the coefficient carries
    // trailing zeros that the scale removes, so dividing recovers the true
    // magnitude rather than returning a result that is too large by a power of
    // ten. The scale comes off here, while the coefficient is still held to its
    // full width, because a coefficient wide enough to need the scale is also
    // wide enough to wrap as it narrows
    if (exponent < 0) {
      // The value is whole, which is what puts the zeros the scale removes
      // inside the coefficient, so the coefficient outspells the scale
      const auto scale_digits{-static_cast<std::int64_t>(exponent)};
      assert(std::cmp_less(scale_digits, this->digit_count()));

      // Whole words come off by being skipped rather than divided away, so no
      // divisor is built and a scale as wide as the coefficient stays within
      // the word limit
      const auto whole_words{static_cast<std::uint32_t>(
          scale_digits / static_cast<std::int64_t>(BASE_DIGITS))};
      const auto residual{static_cast<std::uint32_t>(
          scale_digits % static_cast<std::int64_t>(BASE_DIGITS))};

      sourcemeta::core::uint128_t value = 0;
      for (auto index = this->length; index > whole_words; index--) {
        value = (value * BASE) + this->words[index - 1];
      }

      return residual == 0 ? value : value / POWERS_OF_10[residual];
    }

    sourcemeta::core::uint128_t value = 0;
    for (auto index = this->length; index > 0; index--) {
      value = (value * BASE) + this->words[index - 1];
    }

    // The value is one the caller has already found a narrow type for, so the
    // exponent it stands at is small enough for the loop to walk
    assert(value != 0);
    while (exponent > 0) {
      value *= 10;
      exponent--;
    }

    return value;
  }

  struct AddSignedResult;

  [[nodiscard]] static auto add_signed(const BigCoefficient &left,
                                       const BigCoefficient &right,
                                       bool left_negative, bool right_negative)
      -> AddSignedResult;

  static auto align_exponents(BigCoefficient &left, BigCoefficient &right,
                              std::int32_t left_exponent,
                              std::int32_t right_exponent) -> void;
};

struct BigCoefficient::AddSignedResult {
  BigCoefficient coefficient;
  bool is_negative;
};

auto BigCoefficient::add_signed(const BigCoefficient &left,
                                const BigCoefficient &right, bool left_negative,
                                bool right_negative)
    -> BigCoefficient::AddSignedResult {
  if (left_negative == right_negative) {
    return {.coefficient = left.add(right), .is_negative = left_negative};
  }

  auto comparison = left.compare(right);
  if (comparison >= 0) {
    return {.coefficient = left.subtract(right), .is_negative = left_negative};
  }

  return {.coefficient = right.subtract(left), .is_negative = right_negative};
}

auto BigCoefficient::align_exponents(BigCoefficient &left,
                                     BigCoefficient &right,
                                     std::int32_t left_exponent,
                                     std::int32_t right_exponent) -> void {
  // Two exponents at opposite ends of their range are further apart than that
  // range can hold, so the distance between them is measured more widely
  const auto difference = static_cast<std::int64_t>(left_exponent) -
                          static_cast<std::int64_t>(right_exponent);
  if (difference > 0) {
    left = left.multiply_pow10(static_cast<std::uint32_t>(difference));
  } else if (difference < 0) {
    right = right.multiply_pow10(static_cast<std::uint32_t>(-difference));
  }
}

// Lemire, "Computing the number of digits of an integer even faster" (2021)
auto digit_count(std::uint64_t value) -> std::uint32_t {
  if (value == 0) {
    return 1;
  }

#if defined(_MSC_VER)
  unsigned long bit_index;
  _BitScanReverse64(&bit_index, value);
  const auto bits = static_cast<std::uint32_t>(bit_index) & 63U;
#else
  // The leading bit stands no higher than the sixty fourth, which is what
  // holds the approximation inside the table it reads. Masking says so where
  // the range propagation of a warnings-as-errors build can see it, which an
  // assertion would not, since the builds that need it drop assertions
  const auto bits =
      63U - (static_cast<std::uint32_t>(__builtin_clzll(value)) & 63U);
#endif
  auto approximation = 1 + ((bits * 77) >> 8);
  if (value >= POWERS_OF_10[approximation]) {
    approximation++;
  }

  return approximation;
}

auto store_big_pointer(std::int64_t &coefficient, BigCoefficient &&big)
    -> void {
  auto *heap_big = new BigCoefficient{std::move(big)};
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  auto as_integer = reinterpret_cast<std::uintptr_t>(heap_big);
  std::memcpy(&coefficient, &as_integer, sizeof(coefficient));
}

auto load_big_pointer(std::int64_t coefficient) -> BigCoefficient * {
  std::uintptr_t as_integer;
  std::memcpy(&as_integer, &coefficient, sizeof(as_integer));
  // NOLINTNEXTLINE(performance-no-int-to-ptr)
  return reinterpret_cast<BigCoefficient *>(as_integer);
}

auto coefficient_to_digit_string(std::int64_t coefficient,
                                 std::uint64_t coefficient_high,
                                 std::uint8_t flags) -> std::string {
  if ((flags & FLAG_HEAP) != 0) {
    return load_big_pointer(coefficient)->to_string();
  }

  if ((flags & FLAG_BIG) != 0) {
    auto high_string = std::to_string(coefficient_high);
    auto low_string = std::to_string(static_cast<std::uint64_t>(coefficient));
    std::string result = high_string;
    result.append(static_cast<std::size_t>(BASE_DIGITS) - low_string.size(),
                  '0');
    result += low_string;
    return result;
  }

  return std::to_string(coefficient);
}

auto modular_pow10(std::uint32_t exponent, std::uint64_t modulus)
    -> std::uint64_t {
  if (modulus == 1) {
    return 0;
  }

  if (exponent == 0) {
    return 1;
  }

  if (exponent <= 19) {
    return POWERS_OF_10[exponent] % modulus;
  }

  std::uint64_t result = 1;
  std::uint64_t base = 10 % modulus;
  auto remaining = exponent;
  while (remaining > 0) {
    if ((remaining & 1) != 0u) {
      result = static_cast<std::uint64_t>(
          static_cast<sourcemeta::core::uint128_t>(result) * base % modulus);
    }

    base = static_cast<std::uint64_t>(
        static_cast<sourcemeta::core::uint128_t>(base) * base % modulus);
    remaining >>= 1;
  }

  return result;
}

// Round-half-even (banker's rounding) to WORKING_PRECISION significant digits
constexpr std::int32_t WORKING_PRECISION = 16;

// How many positions the working precision drops from a coefficient of the
// given width, which is what rounding to it adds to the exponent
auto precision_excess(const std::uint64_t digits) -> std::int32_t {
  // A quotient handed back its trailing zeros stands narrower than the guard
  // positions alone would leave it, and narrower than the precision at that,
  // in which case the precision drops nothing from it
  if (digits <= static_cast<std::uint64_t>(WORKING_PRECISION)) {
    return 0;
  }

  return static_cast<std::int32_t>(
      digits - static_cast<std::uint64_t>(WORKING_PRECISION));
}

// An operation that cannot represent its result exactly reports that it left
// something behind, which only decides a tie that the dropped digits alone
// would settle by parity
auto rounds_up_half_even(const std::string_view kept,
                         const std::string_view dropped,
                         const bool residue = false) -> bool {
  // Both callers reach here having given up at least one position, since
  // neither weighs a coefficient it is keeping whole
  assert(!dropped.empty());
  if (dropped.front() < '5') {
    return false;
  }

  if (dropped.front() > '5') {
    return true;
  }

  for (std::size_t index = 1; index < dropped.size(); index++) {
    if (dropped[index] != '0') {
      return true;
    }
  }

  if (residue) {
    return true;
  }

  return !kept.empty() && (kept.back() - '0') % 2 != 0;
}

// The exponent is carried more widely than it is stored, because dropping
// positions raises it and the caller is the one that knows whether the raised
// value still fits
auto round_to_precision(std::int64_t &coefficient,
                        std::uint64_t &coefficient_high, std::int64_t &exponent,
                        std::uint8_t &flags, const bool residue = false)
    -> void {
  // A quotient is all that is rounded, and a division answers for an operand
  // that is not a number, or without bound, long before the long division
  assert((flags & (FLAG_NAN | FLAG_SNAN | FLAG_INFINITE)) == 0);

  if ((flags & FLAG_BIG) != 0) {
    auto digit_string =
        coefficient_to_digit_string(coefficient, coefficient_high, flags);
    auto total_digits = static_cast<std::int32_t>(digit_string.size());
    // A coefficient reaches the wide form by filling a second limb, which puts
    // it past the precision on its own
    assert(total_digits > WORKING_PRECISION);
    auto excess = total_digits - WORKING_PRECISION;

    auto kept =
        digit_string.substr(0, static_cast<std::size_t>(WORKING_PRECISION));
    auto dropped =
        digit_string.substr(static_cast<std::size_t>(WORKING_PRECISION));

    const auto round_up = rounds_up_half_even(kept, dropped, residue);

    if ((flags & FLAG_HEAP) != 0) {
      delete load_big_pointer(coefficient);
    }

    std::int64_t new_coefficient = 0;
    for (auto character : kept) {
      new_coefficient = (new_coefficient * 10) + (character - '0');
    }
    if (round_up) {
      new_coefficient++;
      // The round operation of the decimal arithmetic specification shortens
      // the result by one digit and raises the exponent to match when the
      // increment carries past the precision being rounded to. Leaving that
      // out hands back one digit more than was asked for
      if (digit_count(static_cast<std::uint64_t>(new_coefficient)) >
          static_cast<std::uint32_t>(WORKING_PRECISION)) {
        new_coefficient /= 10;
        excess++;
      }
    }

    coefficient = new_coefficient;
    coefficient_high = 0;
    exponent += excess;
    flags = static_cast<std::uint8_t>(flags & ~(FLAG_BIG | FLAG_HEAP));
    return;
  }

  // A quotient handed back its trailing zeros can stand narrower than the
  // precision, and there is nothing to drop from one that does
  auto digits = digit_count(static_cast<std::uint64_t>(coefficient));
  if (static_cast<std::int32_t>(digits) <= WORKING_PRECISION) {
    return;
  }

  auto excess = static_cast<std::int32_t>(digits) - WORKING_PRECISION;
  std::int64_t divisor = 1;
  for (std::int32_t index = 0; index < excess; index++) {
    divisor *= 10;
  }

  auto quotient = coefficient / divisor;
  auto remainder = coefficient % divisor;
  auto half = divisor / 2;

  if (remainder > half ||
      (remainder == half && (residue || quotient % 2 != 0))) {
    quotient++;
    if (digit_count(static_cast<std::uint64_t>(quotient)) >
        static_cast<std::uint32_t>(WORKING_PRECISION)) {
      quotient /= 10;
      excess++;
    }
  }

  coefficient = quotient;
  coefficient_high = 0;
  exponent += excess;
}

auto free_big_coefficient(std::int64_t coefficient, std::uint8_t flags)
    -> void {
  if ((flags & FLAG_HEAP) != 0) {
    delete load_big_pointer(coefficient);
  }
}

auto coefficient_as_big(std::int64_t coefficient,
                        std::uint64_t coefficient_high, std::uint8_t flags)
    -> BigCoefficient {
  if ((flags & FLAG_HEAP) != 0) {
    return load_big_pointer(coefficient)->clone();
  }

  if ((flags & FLAG_BIG) != 0) {
    // A coefficient of a single limb is carried in the compact form, so one
    // carried in the wide form has an upper limb with something in it
    assert(coefficient_high > 0);
    BigCoefficient result{2};
    result.words[0] = static_cast<std::uint64_t>(coefficient);
    result.words[1] = coefficient_high;
    result.length = 2;
    return result;
  }

  return BigCoefficient::from_uint64(static_cast<std::uint64_t>(coefficient));
}

auto store_big_result(std::int64_t &coefficient,
                      std::uint64_t &coefficient_high, std::uint8_t &flags,
                      BigCoefficient result_big, bool result_negative) -> void {
  // Every limb is held below the base it counts in, which is the largest the
  // narrow form takes plus one, so a lone limb always fits it and asking
  // whether it does can only ever answer yes
  assert(result_big.length == 0 || result_big.words[0] < BASE);
  if (result_big.length <= 1) {
    coefficient = static_cast<std::int64_t>(result_big.words[0]);
    coefficient_high = 0;
    flags = result_negative ? FLAG_SIGN : 0;
  } else if (result_big.length <= 2) {
    coefficient = static_cast<std::int64_t>(result_big.words[0]);
    coefficient_high = result_big.words[1];
    flags =
        static_cast<std::uint8_t>(FLAG_BIG | (result_negative ? FLAG_SIGN : 0));
  } else {
    store_big_pointer(coefficient, std::move(result_big));
    coefficient_high = 0;
    flags = static_cast<std::uint8_t>(FLAG_BIG | FLAG_HEAP |
                                      (result_negative ? FLAG_SIGN : 0));
  }
}

} // namespace

#endif
