#include "crypto_fill_random.h"

#include <openssl/rand.h> // RAND_bytes

#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <limits>  // std::numeric_limits
#include <span>    // std::span

namespace sourcemeta::core {

auto system_entropy_draw(const std::span<std::uint8_t> chunk) -> bool {
  return RAND_bytes(chunk.data(), static_cast<int>(chunk.size())) == 1;
}

auto system_entropy_maximum_per_call() -> std::size_t {
  // RAND_bytes takes a signed int length, so a larger span is filled in chunks
  // rather than narrowed into a truncated or negative length
  return static_cast<std::size_t>(std::numeric_limits<int>::max());
}

auto system_entropy_message() -> StaticString {
  return "Could not generate random bytes with OpenSSL";
}

} // namespace sourcemeta::core
