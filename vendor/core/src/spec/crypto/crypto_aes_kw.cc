#include <sourcemeta/core/crypto_aes_kw.h>

#include "crypto_aes.h"

#include <algorithm>   // std::min
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint32_t
#include <optional>    // std::optional, std::nullopt
#include <string_view> // std::string_view

namespace sourcemeta::core {

namespace {
// AES Key Wrap operates on 64-bit semiblocks (RFC 3394 Section 2)
constexpr std::size_t SEMIBLOCK_BYTES{8};

auto is_valid_key_size(const std::size_t size) -> bool {
  return size == 16 || size == 24 || size == 32;
}
} // namespace

auto aes_key_wrap(const std::string_view key_encryption_key,
                  const std::string_view key,
                  const std::uint32_t maximum_input_bytes)
    -> std::optional<std::string> {
  // The key must be at least two semiblocks (RFC 3394 Section 2), and the bound
  // covers the extra semiblock the wrap prepends, which is the length a
  // provider is handed. The smallest wrap hands over three semiblocks, so a
  // bound below that admits nothing, and taking it away from the bound rather
  // than adding it to the length is what keeps the comparison from wrapping on
  // a length no buffer could back
  const auto bound{std::min(maximum_input_bytes, AES_KW_MAXIMUM_INPUT_BYTES)};
  if (!is_valid_key_size(key_encryption_key.size()) ||
      key.size() < 2 * SEMIBLOCK_BYTES || key.size() % SEMIBLOCK_BYTES != 0 ||
      bound < 3 * SEMIBLOCK_BYTES || key.size() > bound - SEMIBLOCK_BYTES) {
    return std::nullopt;
  }

  return aes_wrap(key_encryption_key, key);
}

auto aes_key_unwrap(const std::string_view key_encryption_key,
                    const std::string_view wrapped_key,
                    const std::uint32_t maximum_input_bytes)
    -> std::optional<std::string> {
  // The wrapped key is the integrity semiblock followed by at least two more
  const auto bound{std::min(maximum_input_bytes, AES_KW_MAXIMUM_INPUT_BYTES)};
  if (!is_valid_key_size(key_encryption_key.size()) ||
      wrapped_key.size() < 3 * SEMIBLOCK_BYTES ||
      wrapped_key.size() % SEMIBLOCK_BYTES != 0 || wrapped_key.size() > bound) {
    return std::nullopt;
  }

  return aes_unwrap(key_encryption_key, wrapped_key);
}

} // namespace sourcemeta::core
