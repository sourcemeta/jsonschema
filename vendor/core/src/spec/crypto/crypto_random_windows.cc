#include "crypto_fill_random.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // ULONG

// clang-format off
#include <bcrypt.h> // BCryptGenRandom, BCRYPT_SUCCESS, BCRYPT_USE_SYSTEM_PREFERRED_RNG
// clang-format on

#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <limits>  // std::numeric_limits
#include <span>    // std::span

namespace sourcemeta::core {

auto system_entropy_draw(const std::span<std::uint8_t> chunk) -> bool {
  // The kernel cryptographic generator is only reachable through CNG, as the
  // standard library offers no source that is guaranteed to be one
  return BCRYPT_SUCCESS(BCryptGenRandom(
             nullptr, chunk.data(), static_cast<ULONG>(chunk.size()),
             BCRYPT_USE_SYSTEM_PREFERRED_RNG)) != FALSE;
}

auto system_entropy_maximum_per_call() -> std::size_t {
  // BCryptGenRandom takes a ULONG length, so a larger span is filled in chunks
  // rather than narrowed into a wrapped length that would leave a suffix unset
  return std::numeric_limits<ULONG>::max();
}

auto system_entropy_message() -> StaticString {
  return "Could not generate random bytes with CNG";
}

} // namespace sourcemeta::core
