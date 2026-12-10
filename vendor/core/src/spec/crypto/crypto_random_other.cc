#include "crypto_fill_random.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // ULONG

// clang-format off
#include <bcrypt.h> // BCrypt*, BCRYPT_*
// clang-format on

#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <limits>  // std::numeric_limits
#include <span>    // std::span
#else
// glibc and the BSDs declare the entropy call in the random header while
// musl only declares it in the standard POSIX header, so both are needed
#include <sys/random.h> // getentropy
#include <unistd.h>     // getentropy

#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <span>    // std::span
#endif

namespace sourcemeta::core {

auto system_entropy_draw(const std::span<std::uint8_t> chunk) -> bool {
#if defined(_WIN32)
  // The kernel cryptographic generator is only reachable through CNG, as the
  // standard library offers no source that is guaranteed to be one
  return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, chunk.data(),
                                        static_cast<ULONG>(chunk.size()),
                                        BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#else
  // getentropy draws from the kernel cryptographic generator and fails
  // closed, never returning low-quality bytes
  return getentropy(chunk.data(), chunk.size()) == 0;
#endif
}

auto system_entropy_maximum_per_call() -> std::size_t {
#if defined(_WIN32)
  // BCryptGenRandom takes a ULONG length, so a larger span is filled in chunks
  // rather than narrowed into a wrapped length that would leave a suffix unset
  return std::numeric_limits<ULONG>::max();
#else
  // getentropy fills at most 256 octets per call
  return 256;
#endif
}

auto system_entropy_message() -> StaticString {
  // There is no second source behind the call. It is reached through the kernel
  // one that every system this builds on carries, and a refusal from it is a
  // refusal by whoever set the policy that produced it rather than a gap to
  // route around: reading the random device instead would walk past a sandbox
  // that turned the call away on purpose. So a failure here is final
#if defined(_WIN32)
  return "Could not generate random bytes with CNG";
#else
  return "Could not generate random bytes with the system entropy call";
#endif
}

} // namespace sourcemeta::core
