#include <sourcemeta/core/punycode.h>
#include <sourcemeta/core/punycode_error.h>
#include <sourcemeta/core/unicode.h>

#include <algorithm> // std::min, std::ranges::sort
#include <cassert>   // assert
#include <cstddef>   // std::size_t, std::ptrdiff_t
#include <cstdint>   // std::uint32_t, std::uint64_t
#include <limits>    // std::numeric_limits
#include <vector>    // std::vector

namespace sourcemeta::core {

// RFC 3492 Section 5: Bootstring parameters for Punycode
// See https://www.rfc-editor.org/rfc/rfc3492#section-5
static constexpr std::uint32_t BASE{36};
static constexpr std::uint32_t TMIN{1};
static constexpr std::uint32_t TMAX{26};
static constexpr std::uint32_t SKEW{38};
static constexpr std::uint32_t DAMP{700};
static constexpr std::uint32_t INITIAL_BIAS{72};
static constexpr std::uint32_t INITIAL_N{0x80};
static constexpr char DELIMITER{'-'};

// RFC 3492 Section 5: digit-value to code point
// See https://www.rfc-editor.org/rfc/rfc3492#section-5
static constexpr auto encode_digit(const std::uint32_t digit) -> char {
  assert(digit < BASE);
  if (digit < 26) {
    return static_cast<char>('a' + digit);
  }

  return static_cast<char>('0' + digit - 26);
}

// RFC 3492 Section 5: code point to digit-value
// See https://www.rfc-editor.org/rfc/rfc3492#section-5
static auto decode_digit(const char code_point) -> std::uint32_t {
  if (code_point >= 'a' && code_point <= 'z') {
    return static_cast<std::uint32_t>(code_point - 'a');
  }
  if (code_point >= 'A' && code_point <= 'Z') {
    return static_cast<std::uint32_t>(code_point - 'A');
  }
  if (code_point >= '0' && code_point <= '9') {
    return static_cast<std::uint32_t>(code_point - '0' + 26);
  }

  throw PunycodeError("Invalid digit");
}

// RFC 3492 Section 6.1: Bias adaptation function
// See https://www.rfc-editor.org/rfc/rfc3492#section-6.1
static auto adapt_bias(std::uint32_t delta,
                       const std::uint32_t number_of_points,
                       const bool first_time) -> std::uint32_t {
  delta = first_time ? delta / DAMP : delta / 2;
  delta += delta / number_of_points;
  std::uint32_t result{0};
  while (delta > ((BASE - TMIN) * TMAX) / 2) {
    delta /= (BASE - TMIN);
    result += BASE;
  }

  return result + (((BASE - TMIN + 1) * delta) / (delta + SKEW));
}

static constexpr auto compute_threshold(const std::uint32_t step,
                                        const std::uint32_t bias)
    -> std::uint32_t {
  if (step <= bias) {
    return TMIN;
  }
  if (step >= bias + TMAX) {
    return TMAX;
  }

  return step - bias;
}

// RFC 3492 Section 6.2: one digit of the generalised variable-length integer
// that a delta is written as, folded into the running index it contributes to
static auto consume_digit(const std::string_view encoded, std::size_t &position,
                          std::uint32_t &insertion_index,
                          const std::uint32_t weight_factor) -> std::uint32_t {
  if (position >= encoded.size()) {
    throw PunycodeError("Unexpected end of input");
  }

  const std::uint32_t digit = decode_digit(encoded[position]);
  position += 1;

  if (digit > (std::numeric_limits<std::uint32_t>::max() - insertion_index) /
                  weight_factor) {
    throw PunycodeError("Decode overflow");
  }

  insertion_index += digit * weight_factor;
  return digit;
}

static constexpr auto is_basic(const char32_t code_point) -> bool {
  return code_point < INITIAL_N;
}

static auto punycode_encode(const std::u32string_view codepoints,
                            std::string &output,
                            const std::size_t maximum_code_points) -> void {
  // RFC 3492 Section 6.4 offers bounding the input as one way of keeping the
  // counters from wrapping, alongside the detection the arithmetic below
  // carries out. What a caller names only ever tightens the ceiling the
  // counters stand at, as a wider input than that has nowhere to be addressed
  if (codepoints.size() >
      std::min(maximum_code_points, PUNYCODE_MAXIMUM_CODE_POINTS)) {
    throw PunycodeError("Input is too large");
  }

  std::vector<char32_t> non_basic_sorted;
  non_basic_sorted.reserve(codepoints.size());

  for (const auto code_point : codepoints) {
    if (code_point > 0x10FFFF ||
        (code_point >= 0xD800 && code_point <= 0xDFFF)) {
      throw PunycodeError("Invalid code point");
    }

    if (is_basic(code_point)) {
      output.push_back(static_cast<char>(code_point));
    } else {
      non_basic_sorted.push_back(code_point);
    }
  }

  const auto basic_count =
      static_cast<std::uint32_t>(codepoints.size() - non_basic_sorted.size());

  if (basic_count > 0) {
    output.push_back(DELIMITER);
  }

  if (non_basic_sorted.empty()) {
    return;
  }

  std::ranges::sort(non_basic_sorted);

  std::uint32_t current_code_point{INITIAL_N};
  std::uint32_t delta{0};
  std::uint32_t bias{INITIAL_BIAS};
  std::uint32_t handled_count{basic_count};
  std::size_t sorted_index{0};

  while (handled_count < codepoints.size()) {
    const char32_t minimum = non_basic_sorted[sorted_index];

    const auto delta_increment =
        static_cast<std::uint64_t>(minimum - current_code_point) *
        (handled_count + 1);
    if (delta_increment > std::numeric_limits<std::uint32_t>::max() -
                              static_cast<std::uint64_t>(delta)) {
      throw PunycodeError("Encode overflow");
    }

    delta += static_cast<std::uint32_t>(delta_increment);
    current_code_point = minimum;

    for (const auto code_point : codepoints) {
      if (code_point < current_code_point) {
        if (delta == std::numeric_limits<std::uint32_t>::max()) {
          throw PunycodeError("Encode overflow");
        }

        delta += 1;
      } else if (code_point == current_code_point) {
        std::uint32_t quotient{delta};

        std::uint32_t step{BASE};
        std::uint32_t threshold{compute_threshold(step, bias)};
        while (quotient >= threshold) {
          const std::uint32_t base_minus_threshold = BASE - threshold;
          output.push_back(encode_digit(
              threshold + ((quotient - threshold) % base_minus_threshold)));
          quotient = (quotient - threshold) / base_minus_threshold;
          step += BASE;
          threshold = compute_threshold(step, bias);
        }

        output.push_back(encode_digit(quotient));
        bias =
            adapt_bias(delta, handled_count + 1, handled_count == basic_count);
        delta = 0;
        handled_count += 1;
      }
    }

    while (sorted_index < non_basic_sorted.size() &&
           non_basic_sorted[sorted_index] == current_code_point) {
      sorted_index += 1;
    }

    delta += 1;
    current_code_point += 1;
  }
}

static auto punycode_decode(const std::string_view encoded,
                            std::u32string &decoded,
                            const std::size_t maximum_encoded_bytes) -> void {
  // RFC 3492 Section 6.4 offers bounding the input as one way of keeping the
  // position counter from wrapping, alongside the detection the arithmetic
  // below carries out. What a caller names only ever tightens the ceiling the
  // counter stands at, as a wider input than that has nowhere to be addressed
  if (encoded.size() >
      std::min(maximum_encoded_bytes, PUNYCODE_MAXIMUM_ENCODED_BYTES)) {
    throw PunycodeError("Input is too large");
  }

  std::uint32_t current_code_point{INITIAL_N};
  std::uint32_t insertion_index{0};
  std::uint32_t bias{INITIAL_BIAS};

  decoded.reserve(encoded.size());

  const auto delimiter_position = encoded.rfind(DELIMITER);
  std::size_t position{0};

  // RFC 3492 Section 6.2: the delimiter is consumed only when at least one
  // basic code point precedes it. A leading delimiter is not consumed and
  // becomes the first extended digit, which fails to decode.
  if (delimiter_position != std::string_view::npos && delimiter_position > 0) {
    for (std::size_t index = 0; index < delimiter_position; index += 1) {
      const auto code_point = static_cast<unsigned char>(encoded[index]);
      if (!is_basic(code_point)) {
        throw PunycodeError("Non-basic code point before delimiter");
      }

      decoded.push_back(code_point);
    }

    position = delimiter_position + 1;
  }

  while (position < encoded.size()) {
    const std::uint32_t previous_insertion_index{insertion_index};
    std::uint32_t weight_factor{1};

    std::uint32_t step{BASE};
    std::uint32_t threshold{compute_threshold(step, bias)};
    std::uint32_t digit{
        consume_digit(encoded, position, insertion_index, weight_factor)};
    while (digit >= threshold) {
      // The digit already throws on the inputs that would overflow here. It is
      // let through only while the running weight leaves room for it, and it is
      // never below the threshold at this point, so both could hold at once
      // only while the threshold stays under half the base. Bias adaptation
      // cannot reach far enough for that to last beyond the sixth digit of a
      // code point, and the running weight is still an order of magnitude under
      // this bound there
      const std::uint32_t base_minus_threshold = BASE - threshold;
      assert(weight_factor <=
             std::numeric_limits<std::uint32_t>::max() / base_minus_threshold);

      weight_factor *= base_minus_threshold;
      step += BASE;
      threshold = compute_threshold(step, bias);
      digit = consume_digit(encoded, position, insertion_index, weight_factor);
    }

    const auto output_length = static_cast<std::uint32_t>(decoded.size()) + 1;
    bias = adapt_bias(insertion_index - previous_insertion_index, output_length,
                      previous_insertion_index == 0);

    const std::uint32_t increment = insertion_index / output_length;
    if (increment >
        std::numeric_limits<std::uint32_t>::max() - current_code_point) {
      throw PunycodeError("Decode overflow");
    }

    // RFC 3492 Section 6.2 fails here when the code point decoded is a basic
    // one. That cannot happen: the running code point starts at the first
    // non-basic one and only ever grows, and the check above rules out the wrap
    // that is the one way it could come back under
    current_code_point += increment;
    insertion_index %= output_length;

    if (current_code_point > 0x10FFFF ||
        (current_code_point >= 0xD800 && current_code_point <= 0xDFFF)) {
      throw PunycodeError("Invalid code point");
    }

    decoded.insert(decoded.begin() +
                       static_cast<std::ptrdiff_t>(insertion_index),
                   static_cast<char32_t>(current_code_point));
    insertion_index += 1;
  }
}

auto utf32_to_punycode(std::u32string_view input,
                       const std::size_t maximum_code_points) -> std::string {
  std::string result;
  punycode_encode(input, result, maximum_code_points);
  return result;
}

auto punycode_to_utf32(const std::string_view input,
                       const std::size_t maximum_encoded_bytes)
    -> std::u32string {
  std::u32string result;
  punycode_decode(input, result, maximum_encoded_bytes);
  return result;
}

auto utf8_to_punycode(std::istream &input, std::ostream &output,
                      const std::size_t maximum_code_points) -> void {
  const auto codepoints = utf8_to_utf32(input);
  if (!codepoints.has_value()) {
    throw PunycodeError("Invalid UTF-8 input");
  }

  std::string result;
  punycode_encode(codepoints.value(), result, maximum_code_points);
  output << result;
}

auto punycode_to_utf8(std::istream &input, std::ostream &output,
                      const std::size_t maximum_encoded_bytes) -> void {
  // The bound is held to while the stream is read rather than once it has all
  // arrived, so that what a caller refuses is never taken in to begin with
  const auto bound{
      std::min(maximum_encoded_bytes, PUNYCODE_MAXIMUM_ENCODED_BYTES)};
  std::string encoded;
  char character{0};
  while (input.get(character)) {
    encoded.push_back(character);
    if (encoded.size() > bound) {
      throw PunycodeError("Input is too large");
    }
  }

  std::u32string decoded;
  punycode_decode(encoded, decoded, maximum_encoded_bytes);
  for (const auto code_point : decoded) {
    codepoint_to_utf8(code_point, output);
  }
}

auto utf8_to_punycode(const std::string_view input,
                      const std::size_t maximum_code_points) -> std::string {
  const auto codepoints = utf8_to_utf32(input);
  if (!codepoints.has_value()) {
    throw PunycodeError("Invalid UTF-8 input");
  }

  std::string result;
  punycode_encode(codepoints.value(), result, maximum_code_points);
  return result;
}

auto punycode_to_utf8(const std::string_view input,
                      const std::size_t maximum_encoded_bytes) -> std::string {
  std::u32string decoded;
  punycode_decode(input, decoded, maximum_encoded_bytes);
  std::string output;
  output.reserve(decoded.size());
  for (const auto code_point : decoded) {
    codepoint_to_utf8(code_point, output);
  }
  return output;
}

} // namespace sourcemeta::core
