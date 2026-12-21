#ifndef SOURCEMETA_CORE_CRYPTO_HELPERS_H_
#define SOURCEMETA_CORE_CRYPTO_HELPERS_H_

#include <sourcemeta/core/crypto_secure.h>
#include <sourcemeta/core/crypto_sha256.h>
#include <sourcemeta/core/crypto_sha384.h>
#include <sourcemeta/core/crypto_sha512.h>
#include <sourcemeta/core/crypto_verify.h>
#include <sourcemeta/core/text.h>

#include <array>       // std::array
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint8_t, std::uint32_t
#include <string>      // std::string
#include <string_view> // std::string_view

namespace sourcemeta::core {

// Clang reads an exhaustive switch as carrying an arm for the value that never
// arrives, which this fold closes by labelling as the default the one arm that
// leaves the switch for the answer below it, so every compiler answers a value
// no enumerator names the same way. The directives sit at file scope, since one
// inside a function takes a region nothing reaches
#if defined(__clang__)
#define SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(value) default:
#else
#define SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(value) case value:
#endif

// The largest RSA key any backend accepts, so that every backend agrees on
// the range of valid key sizes
inline constexpr std::size_t MAXIMUM_KEY_BYTES{512};

// Append a 32-bit integer in big-endian (network) order, the encoding that the
// mask generation function of RFC 8017 and the Concat KDF of RFC 7518 use for
// their counters and length fields
inline auto append_big_endian_uint32(std::string &target,
                                     const std::uint32_t value) -> void {
  target.push_back(static_cast<char>((value >> 24U) & 0xffU));
  target.push_back(static_cast<char>((value >> 16U) & 0xffU));
  target.push_back(static_cast<char>((value >> 8U) & 0xffU));
  target.push_back(static_cast<char>(value & 0xffU));
}

// The same guard for a raw buffer, so a secret that a fixed-size digest array
// holds is wiped when leaving the current scope
struct SecureBufferScope {
  SecureBufferScope(void *const buffer, const std::size_t length) noexcept
      : data{buffer}, size{length} {
  }

  SecureBufferScope(const SecureBufferScope &) = delete;
  auto operator=(const SecureBufferScope &) -> SecureBufferScope & = delete;
  SecureBufferScope(SecureBufferScope &&) = delete;
  auto operator=(SecureBufferScope &&) -> SecureBufferScope & = delete;

  ~SecureBufferScope() {
    secure_zero(this->data, this->size);
  }

  void *const data;
  const std::size_t size;
};

// Whether one big-endian integer is strictly less than another, comparing by
// significant length first and then lexicographically once the leading zeros
// are stripped. Only for public operands, since it short-circuits on the first
// differing byte
inline auto octets_below(const std::string_view value,
                         const std::string_view bound) noexcept -> bool {
  const auto stripped_value{strip_left(value, '\x00')};
  const auto stripped_bound{strip_left(bound, '\x00')};
  if (stripped_value.size() != stripped_bound.size()) {
    return stripped_value.size() < stripped_bound.size();
  }

  return stripped_value < stripped_bound;
}

// The same comparison over two equal-length big-endian integers in constant
// time, by a full-width subtract that borrows out exactly when the first
// operand is smaller. It inspects every byte, so the timing does not reveal
// where the operands first differ, which matters when one of them is a secret
// scalar
inline auto octets_below_fixed(const std::string_view value,
                               const std::string_view bound) noexcept -> bool {
  unsigned int borrow{0};
  for (std::size_t index = value.size(); index > 0; --index) {
    const auto value_byte{
        static_cast<unsigned int>(static_cast<std::uint8_t>(value[index - 1]))};
    const auto bound_byte{
        static_cast<unsigned int>(static_cast<std::uint8_t>(bound[index - 1]))};
    borrow = ((value_byte - bound_byte - borrow) >> 8U) & 1U;
  }

  return borrow == 1;
}

// Whether an RSA public exponent is acceptable for the modulus: odd and in the
// range [3, n) (RFC 8017 Section 3.1). An even exponent is not invertible
// modulo the totient, e = 1 leaves the signature equal to the padded message
// and forges trivially, and an exponent at or above the modulus is not a valid
// key. Shared so every backend rejects such keys, not just the reference one
inline auto
rsa_public_exponent_acceptable(const std::string_view exponent,
                               const std::string_view modulus) noexcept
    -> bool {
  const auto stripped{strip_left(exponent, '\x00')};
  if (stripped.empty() ||
      (static_cast<std::uint8_t>(stripped.back()) & 1U) == 0 ||
      (stripped.size() == 1 &&
       static_cast<std::uint8_t>(stripped.back()) < 3)) {
    return false;
  }

  return octets_below(exponent, modulus);
}

inline auto curve_field_bytes(const EllipticCurve curve) noexcept
    -> std::size_t {
  switch (curve) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(EllipticCurve::P521)
    break;
    case EllipticCurve::P256:
      return 32;
    case EllipticCurve::P384:
      return 48;
  }

  return 66;
}

// The group order of each NIST prime curve as big-endian octets (FIPS 186-4
// Appendix D.1.2), so a private scalar can be range-checked against it
inline auto curve_order_bytes(const EllipticCurve curve) -> std::string {
  switch (curve) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(EllipticCurve::P521)
    break;
    case EllipticCurve::P256:
      return hex_to_bytes("ffffffff00000000ffffffffffffffffbce6faada7179e84"
                          "f3b9cac2fc632551")
          .value();
    case EllipticCurve::P384:
      return hex_to_bytes("ffffffffffffffffffffffffffffffffffffffffffffffff"
                          "c7634d81f4372ddf581a0db248b0a77aecec196accc52973")
          .value();
  }

  return hex_to_bytes("01fffffffffffffffffffffffffffffffffffffffffffffff"
                      "ffffffffffffffffffa51868783bf2f966b7fcc0148f709a5"
                      "d03bb5c9b8899c47aebb6fb71e91386409")
      .value();
}

// Whether an elliptic curve private scalar lies in the valid range [1, n)
// (SEC 1 Section 3.2.1). Shared so every backend rejects an out-of-range
// scalar. The scalar is secret, so it is folded into a fixed-width buffer and
// compared against the order without any value-dependent short-circuit: the
// loops always run their full length and accumulate the zero and overflow flags
inline auto ec_private_scalar_in_range(const std::string_view scalar,
                                       const EllipticCurve curve) -> bool {
  const auto width{curve_field_bytes(curve)};
  std::string folded(width, '\x00');
  // The buffer holds a copy of the secret scalar, so it is wiped on return
  const SecureStringScope folded_scope{folded};
  std::uint8_t overflow{0};
  for (std::size_t index = 0; index < scalar.size(); ++index) {
    const auto byte{
        static_cast<std::uint8_t>(scalar[scalar.size() - 1 - index])};
    if (index < width) {
      folded[width - 1 - index] = static_cast<char>(byte);
    } else {
      overflow = static_cast<std::uint8_t>(overflow | byte);
    }
  }

  std::uint8_t nonzero{0};
  for (const auto byte : folded) {
    nonzero =
        static_cast<std::uint8_t>(nonzero | static_cast<std::uint8_t>(byte));
  }

  // The three conditions are combined bitwise rather than with a short-circuit,
  // so the secret overflow and zero flags do not steer a branch
  const auto below{octets_below_fixed(folded, curve_order_bytes(curve))};
  const auto within{static_cast<unsigned int>(overflow == 0) &
                    static_cast<unsigned int>(nonzero != 0) &
                    static_cast<unsigned int>(below)};
  return within != 0;
}

// The public key octet length is fixed per curve (RFC 8032 Section 5.1.2)
inline auto eddsa_public_key_bytes(const EdwardsCurve curve) noexcept
    -> std::size_t {
  if (curve == EdwardsCurve::Ed25519) {
    return 32;
  }

  return 57;
}

// The bytes of a fixed-size digest array as a string, so that each arm of the
// dispatch below is a single expression over the digest it names
template <std::size_t Size>
inline auto digest_bytes(const std::array<std::uint8_t, Size> &digest)
    -> std::string {
  return {reinterpret_cast<const char *>(digest.data()), digest.size()};
}

// The same, in wiping storage, for the secret-bearing hashing where the message
// and the result derive from the private key. The parameter binds the caller's
// temporary rather than copying it, so the wipe lands on the only buffer the
// digest ever occupied
template <std::size_t Size>
inline auto secure_digest_bytes(std::array<std::uint8_t, Size> &&digest)
    -> SecureString {
  const SecureBufferScope digest_scope{digest.data(), digest.size()};
  return {reinterpret_cast<const char *>(digest.data()), digest.size()};
}

inline auto digest_message(const SignatureHashFunction hash,
                           const std::string_view message) -> std::string {
  switch (hash) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(SignatureHashFunction::SHA512)
    break;
    case SignatureHashFunction::SHA256:
      return digest_bytes(sha256_digest(message));
    case SignatureHashFunction::SHA384:
      return digest_bytes(sha384_digest(message));
  }

  return digest_bytes(sha512_digest(message));
}

// The digest of the deterministic nonce generator, which the private key feeds
inline auto secure_digest_message(const SignatureHashFunction hash,
                                  const std::string_view message)
    -> SecureString {
  switch (hash) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(SignatureHashFunction::SHA512)
    break;
    case SignatureHashFunction::SHA256:
      return secure_digest_bytes(sha256_digest(message));
    case SignatureHashFunction::SHA384:
      return secure_digest_bytes(sha384_digest(message));
  }

  return secure_digest_bytes(sha512_digest(message));
}

#undef SOURCEMETA_CORE_CRYPTO_LEAVING_CASE

} // namespace sourcemeta::core

#endif
