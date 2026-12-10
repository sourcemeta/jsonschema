#include "crypto_fill_random.h"

#include <Security/SecRandom.h> // SecRandomCopyBytes, kSecRandomDefault, errSecSuccess

#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <limits>  // std::numeric_limits
#include <span>    // std::span

namespace sourcemeta::core {

auto system_entropy_draw(const std::span<std::uint8_t> chunk) -> bool {
  return SecRandomCopyBytes(kSecRandomDefault, chunk.size(), chunk.data()) ==
         errSecSuccess;
}

auto system_entropy_maximum_per_call() -> std::size_t {
  // SecRandomCopyBytes takes a size_t length, so a buffer of any size it can
  // address is filled in one call
  return std::numeric_limits<std::size_t>::max();
}

auto system_entropy_message() -> StaticString {
  return "Could not generate random bytes with the Security framework";
}

} // namespace sourcemeta::core
