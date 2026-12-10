#include <sourcemeta/core/crypto.h>

#include "crypto_fill_random.h"

#include <algorithm>   // std::min
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint8_t
#include <span>        // std::span
#include <string>      // std::string
#include <type_traits> // std::is_same_v

namespace sourcemeta::core {

// Writing random bytes into the string's storage reinterprets its char buffer
// as bytes, which is well-defined only because std::uint8_t aliases unsigned
// char, the type permitted to alias any object representation
static_assert(std::is_same_v<std::uint8_t, unsigned char>);

auto RandomSource::fill(std::span<std::uint8_t> buffer) const -> void {
  std::size_t offset{0};
  while (offset < buffer.size()) {
    const auto chunk{std::min(buffer.size() - offset, this->maximum_per_call_)};
    if (!this->draw_(buffer.subspan(offset, chunk))) {
      throw CryptoError{this->message_};
    }

    offset += chunk;
  }
}

auto system_random_source() -> const RandomSource & {
  static const RandomSource SOURCE{system_entropy_draw,
                                   system_entropy_maximum_per_call(),
                                   system_entropy_message()};
  return SOURCE;
}

auto random_bytes(std::span<std::uint8_t> buffer, const RandomSource &source)
    -> void {
  source.fill(buffer);
}

auto random_bytes(const std::size_t length, const RandomSource &source)
    -> std::string {
  std::string result(length, '\0');
  random_bytes(
      std::span<std::uint8_t>{reinterpret_cast<std::uint8_t *>(result.data()),
                              length},
      source);
  return result;
}

} // namespace sourcemeta::core
