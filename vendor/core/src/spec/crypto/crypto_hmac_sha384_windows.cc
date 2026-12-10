#include <sourcemeta/core/crypto_error.h>
#include <sourcemeta/core/crypto_hmac_sha384.h>
#include <sourcemeta/core/crypto_sha384.h>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // ULONG

// clang-format off
#include <bcrypt.h> // BCrypt*, BCRYPT_*
// clang-format on

#include <array>   // std::array
#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <limits>  // std::numeric_limits

namespace sourcemeta::core {

auto hmac_sha384_digest(const std::string_view key,
                        const std::string_view message)
    -> std::array<std::uint8_t, 48> {
  // A key longer than the block size is hashed first (RFC 2104 Section 2),
  // which also keeps the key length within the CNG length parameter. The
  // prehash runs before the provider is opened so that a throwing digest cannot
  // leak the handle. The secret interface is not const-qualified but never
  // writes through the pointer
  constexpr std::size_t block_size{128};
  std::array<std::uint8_t, 48> key_digest{};
  auto *secret{
      reinterpret_cast<unsigned char *>(const_cast<char *>(key.data()))};
  auto secret_size{key.size()};
  if (secret_size > block_size) {
    key_digest = sha384_digest(key);
    secret = key_digest.data();
    secret_size = key_digest.size();
  }

  BCRYPT_ALG_HANDLE algorithm{nullptr};
  if (!BCRYPT_SUCCESS(
          BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA384_ALGORITHM,
                                      nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))) {
    throw CryptoError("Could not open the CNG HMAC-SHA384 provider");
  }

  BCRYPT_HASH_HANDLE hash{nullptr};
  if (!BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &hash, nullptr, 0, secret,
                                       static_cast<ULONG>(secret_size), 0))) {
    BCryptCloseAlgorithmProvider(algorithm, 0);
    throw CryptoError("Could not create the CNG HMAC-SHA384 hash");
  }

  // The data interface is not const-qualified but never writes through
  // the pointer, and it takes a 32-bit length, so larger inputs must be
  // fed in chunks
  auto *remaining_data{
      reinterpret_cast<unsigned char *>(const_cast<char *>(message.data()))};
  auto remaining_size{message.size()};
  constexpr std::size_t maximum_chunk{std::numeric_limits<ULONG>::max()};
  auto success{true};
  while (remaining_size > 0 && success) {
    const auto chunk_size{remaining_size > maximum_chunk ? maximum_chunk
                                                         : remaining_size};
    success = BCRYPT_SUCCESS(BCryptHashData(hash, remaining_data,
                                            static_cast<ULONG>(chunk_size), 0));
    remaining_data += chunk_size;
    remaining_size -= chunk_size;
  }

  std::array<std::uint8_t, 48> digest{};
  if (success) {
    success = BCRYPT_SUCCESS(BCryptFinishHash(
        hash, digest.data(), static_cast<ULONG>(digest.size()), 0));
  }

  BCryptDestroyHash(hash);
  BCryptCloseAlgorithmProvider(algorithm, 0);
  if (!success) {
    throw CryptoError("Could not compute the CNG HMAC-SHA384 digest");
  }

  return digest;
}

} // namespace sourcemeta::core
