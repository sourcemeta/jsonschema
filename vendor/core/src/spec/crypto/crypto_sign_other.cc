#include <sourcemeta/core/crypto.h>
#include <sourcemeta/core/text.h>

#include "crypto_bignum.h"
#include "crypto_der.h"
#include "crypto_ecc.h"
#include "crypto_eddsa.h"
#include "crypto_fill_random.h"
#include "crypto_helpers.h"
#include "crypto_other.h"
#include "crypto_pkcs8.h"
#include "crypto_rsa_other.h"

#include <array>       // std::array
#include <cassert>     // assert
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint8_t, std::uint32_t
#include <exception>   // std::exception
#include <optional>    // std::optional, std::nullopt
#include <span>        // std::span
#include <string>      // std::string
#include <string_view> // std::string_view
#include <utility>     // std::move, std::pair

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
namespace {

// The DigestInfo prefixes for the EMSA-PKCS1-v1_5 encoding, taken verbatim
// from RFC 8017 Section 9.2 Note 1
constexpr std::array<std::uint8_t, 19> DIGEST_INFO_SHA256{
    {0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03,
     0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20}};
constexpr std::array<std::uint8_t, 19> DIGEST_INFO_SHA384{
    {0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03,
     0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30}};
constexpr std::array<std::uint8_t, 19> DIGEST_INFO_SHA512{
    {0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03,
     0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40}};

auto digest_info_prefix(const SignatureHashFunction hash) -> std::string_view {
  switch (hash) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(SignatureHashFunction::SHA512)
    break;
    case SignatureHashFunction::SHA256:
      return {reinterpret_cast<const char *>(DIGEST_INFO_SHA256.data()),
              DIGEST_INFO_SHA256.size()};
    case SignatureHashFunction::SHA384:
      return {reinterpret_cast<const char *>(DIGEST_INFO_SHA384.data()),
              DIGEST_INFO_SHA384.size()};
  }

  return {reinterpret_cast<const char *>(DIGEST_INFO_SHA512.data()),
          DIGEST_INFO_SHA512.size()};
}

// EMSA-PKCS1-v1_5 encoding (RFC 8017 Section 9.2)
auto build_encoded_message(const SignatureHashFunction hash,
                           const std::string_view message,
                           const std::size_t key_length)
    -> std::optional<std::string> {
  const auto prefix{digest_info_prefix(hash)};
  const auto digest{digest_message(hash, message)};
  const auto encoded_length{prefix.size() + digest.size()};
  if (key_length < encoded_length + 11) {
    return std::nullopt;
  }

  std::string result;
  result.reserve(key_length);
  result.push_back('\x00');
  result.push_back('\x01');
  result.append(key_length - encoded_length - 3, '\xff');
  result.push_back('\x00');
  result.append(prefix);
  result.append(digest);
  return result;
}

// MGF1 mask generation (RFC 8017 Appendix B.2.1)
auto mask_generation(const SignatureHashFunction hash,
                     const std::string_view seed, const std::size_t length)
    -> std::string {
  std::string result;
  result.reserve(length + 64);
  std::uint32_t counter{0};
  while (result.size() < length) {
    std::string block{seed};
    append_big_endian_uint32(block, counter);
    result.append(digest_message(hash, block));
    counter += 1;
  }

  result.resize(length);
  return result;
}

// EMSA-PSS encoding (RFC 8017 Section 9.1.1), with the salt length fixed to the
// hash function output as RFC 7518 Section 3.5 requires
auto emsa_pss_encode(const RandomSource &source,
                     const SignatureHashFunction hash,
                     const std::string_view message,
                     const std::size_t encoded_bits)
    -> std::optional<std::string> {
  const auto message_digest{digest_message(hash, message)};
  const auto hash_length{message_digest.size()};
  const auto salt_length{hash_length};
  const auto encoded_length{(encoded_bits + 7) / 8};
  if (encoded_length < hash_length + salt_length + 2) {
    return std::nullopt;
  }

  const auto salt{random_bytes(salt_length, source)};
  std::string primed(8, '\x00');
  primed.append(message_digest);
  primed.append(salt);
  const auto hash_value{digest_message(hash, primed)};

  const auto database_length{encoded_length - hash_length - 1};
  std::string database(database_length - salt_length - 1, '\x00');
  database.push_back('\x01');
  database.append(salt);
  const auto mask{mask_generation(hash, hash_value, database_length)};
  for (std::size_t index = 0; index < database_length; ++index) {
    database[index] = static_cast<char>(database[index] ^ mask[index]);
  }

  // RFC 8017 Section 9.1.1 step 11: clear the leftmost 8emLen - emBits bits
  const auto unused_bits{(8 * encoded_length) - encoded_bits};
  const auto unused_mask{
      static_cast<std::uint8_t>((0xff00u >> unused_bits) & 0xffu)};
  database[0] = static_cast<char>(static_cast<std::uint8_t>(database[0]) &
                                  static_cast<std::uint8_t>(~unused_mask));

  std::string result{std::move(database)};
  result.append(hash_value);
  result.push_back('\xbc');
  return result;
}

auto to_curve_parameters(const EllipticCurve curve) -> EllipticCurveParameters {
  switch (curve) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(EllipticCurve::P521)
    break;
    case EllipticCurve::P256:
      return curve_p256();
    case EllipticCurve::P384:
      return curve_p384();
  }

  return curve_p521();
}

struct HashSizes {
  std::size_t block_bytes;
  std::size_t output_bytes;
};

auto hash_sizes(const SignatureHashFunction hash) -> HashSizes {
  switch (hash) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(SignatureHashFunction::SHA512)
    break;
    case SignatureHashFunction::SHA256:
      return {.block_bytes = 64, .output_bytes = 32};
    case SignatureHashFunction::SHA384:
      return {.block_bytes = 128, .output_bytes = 48};
  }

  return {.block_bytes = 128, .output_bytes = 64};
}

// HMAC (RFC 2104) keyed on the signature hash function, the primitive that the
// deterministic nonce generator is built on. The key, the block-sized pads, and
// the result all derive from the private key, so they are kept in wiping
// storage
auto hmac(const SignatureHashFunction hash, const std::string_view key,
          const std::string_view message) -> SecureString {
  const auto block_bytes{hash_sizes(hash).block_bytes};
  // RFC 2104 Section 2 hashes a key longer than the block first. Every key this
  // sees is the generator state of RFC 6979 Section 3.2, which is one digest
  // wide and so always within the block of the same hash
  assert(key.size() <= block_bytes);
  SecureString block_key{key};
  block_key.resize(block_bytes, '\x00');

  SecureString inner_input(block_bytes, '\x00');
  SecureString outer_input(block_bytes, '\x00');
  for (std::size_t index{0}; index < block_bytes; ++index) {
    const auto byte{static_cast<unsigned char>(block_key[index])};
    inner_input[index] = static_cast<char>(byte ^ 0x36u);
    outer_input[index] = static_cast<char>(byte ^ 0x5cu);
  }

  inner_input.append(message);
  outer_input.append(secure_digest_message(hash, inner_input));
  return secure_digest_message(hash, outer_input);
}

// RFC 6979 Section 2.3.2 bits2int, which is also the FIPS 186-5 Section 6.4.1
// step 2 truncation of a bit string to the leftmost order-length bits
auto bits2int(const std::string_view bits, const std::size_t order_bits)
    -> CurveBignum {
  auto value{bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(bits)};
  const auto bit_length{bits.size() * 8};
  if (bit_length > order_bits) {
    value = bignum_shift_right(value, bit_length - order_bits);
  }

  return value;
}

// RFC 6979 Section 2.3.4 bits2octets, reducing the truncated hash modulo the
// order and encoding it to the fixed octet width
auto bits2octets(const std::string_view bits, const CurveBignum &order,
                 const std::size_t order_bits, const std::size_t order_bytes)
    -> std::string {
  auto value{bits2int(bits, order_bits)};
  bignum_reduce(value, order);
  return bignum_to_bytes(value, order_bytes);
}

auto sign_rsa(const PrivateKey::Internal &key,
              const std::string_view encoded_message) -> std::string {
  auto representative{
      rsa_private_operation(key, bignum_from_bytes(encoded_message))};
  bignum_normalize(representative);
  return bignum_to_bytes(representative, key.modulus.size());
}

// The first half of a signature over one nonce, which is the affine x of
// [k]G taken into the order (FIPS 186-5 Section 6.4.1 steps 5 and 6). The
// ladder leaves its projective output fixed-width rather than normalized, so it
// does not leak the secret nonce through a value-dependent loop
auto ecdsa_r_for_nonce(const CurveBignum &nonce, const JacobianPoint &generator,
                       const EllipticCurveParameters &parameters)
    -> CurveBignum {
  const auto point{
      point_scalar_multiply_constant_time(nonce, generator, parameters)};
  auto first_half{point_affine_x_constant_time(point, parameters)};
  bignum_reduce(first_half, parameters.order);
  return first_half;
}

// The second half of a signature over one nonce, k^-1 (z + r * d) mod n
// evaluated over the constant-time field arithmetic modulo the order
// (FIPS 186-5 Section 6.4.1 step 7). The nonce inverse and every partial sum
// that mixes in the private scalar d carry secret material, so each is wiped
// before returning; the resulting two halves are the public signature
auto ecdsa_s_for_nonce(const CurveBignum &nonce, const CurveBignum &first_half,
                       const CurveBignum &digest_integer,
                       const CurveBignum &private_scalar,
                       const EllipticCurveParameters &parameters)
    -> CurveBignum {
  const auto order_field{barrett_context(parameters.order)};
  auto nonce_inverse{field_inverse_ct(nonce, order_field)};
  const SecureBignumScope nonce_inverse_scope{nonce_inverse};
  auto private_reduced{barrett_reduce(private_scalar, order_field)};
  const SecureBignumScope private_reduced_scope{private_reduced};
  auto private_product{
      field_mod_multiply_ct(first_half, private_reduced, order_field)};
  const SecureBignumScope private_product_scope{private_product};
  const auto digest_reduced{barrett_reduce(digest_integer, order_field)};
  auto shifted_digest{
      field_add_ct(digest_reduced, private_product, order_field)};
  const SecureBignumScope shifted_digest_scope{shifted_digest};
  auto second_half{
      field_mod_multiply_ct(nonce_inverse, shifted_digest, order_field)};
  bignum_normalize(second_half);
  return second_half;
}

// RFC 6979 Section 3.2 step h, sub-step 3 advances the generator state before
// the next candidate is drawn. Section 3.3 notes that the reseeding the
// underlying construction offers is never invoked here, so this is that state
// advance and not a reseed
auto advance_nonce_generator(const SignatureHashFunction hash,
                             SecureString &hmac_key, SecureString &hmac_value)
    -> void {
  SecureString key_input{hmac_value};
  key_input.push_back('\x00');
  hmac_key = hmac(hash, hmac_key, key_input);
  hmac_value = hmac(hash, hmac_key, hmac_value);
}

// The two halves of a signature as a fixed-width pair, which is what the
// signing paths below hand back
auto ecdsa_concatenated_signature(const CurveBignum &first_half,
                                  const CurveBignum &second_half,
                                  const std::size_t field_bytes)
    -> std::string {
  std::string signature{bignum_to_bytes(first_half, field_bytes)};
  signature.append(bignum_to_bytes(second_half, field_bytes));
  return signature;
}

// The pair two usable halves answer with, and no value where either came out
// zero, which FIPS 186-5 Section 6.4.1 draws another candidate over. Both
// tests run whatever the first of them answers, as the halves are derived from
// a secret nonce. The judgement is held apart from the one on the nonce
// candidate below, which a message can bring about, since neither half can be
// brought to zero at all
auto ecdsa_signature_over_usable_halves(const CurveBignum &first_half,
                                        const CurveBignum &second_half,
                                        const std::size_t field_bytes)
    -> std::optional<std::string> {
  const auto unusable_signature{
      static_cast<unsigned>(bignum_is_zero(first_half)) |
      static_cast<unsigned>(bignum_is_zero(second_half))};
  if (unusable_signature != 0) {
    return std::nullopt;
  }

  return ecdsa_concatenated_signature(first_half, second_half, field_bytes);
}

// The signature for one nonce candidate (FIPS 186-5 Section 6.4.1), returning
// no value when the candidate must be rejected and a fresh one drawn. The
// arithmetic the rejections guard, and the pair they answer with, are held in
// functions beside this one, because a signature with either half zero is a
// chance of two to the minus the order's bit length and so nothing a test can
// arrange. FIPS 186-5 Section 6.4.1 step 11 ends in failure where a
// deterministic procedure yields the same nonce again, where advancing the
// generator state the way RFC 6979 does yields a different one
auto ecdsa_signature_for_nonce(const CurveBignum &nonce,
                               const CurveBignum &digest_integer,
                               const CurveBignum &private_scalar,
                               const JacobianPoint &generator,
                               const EllipticCurveParameters &parameters,
                               const std::size_t field_bytes)
    -> std::optional<std::string> {
  // Both tests run whatever the first of them answers, as the nonce is secret
  // and which of the two turned a candidate away is nothing to time
  const auto unusable_nonce{
      static_cast<unsigned>(bignum_is_zero(nonce)) |
      static_cast<unsigned>(bignum_compare(nonce, parameters.order) >= 0)};
  if (unusable_nonce != 0) {
    return std::nullopt;
  }

  const auto first_half{ecdsa_r_for_nonce(nonce, generator, parameters)};
  // The second half is well defined for a first half of zero, where the term
  // carrying it drops out, so both are taken before either is judged
  const auto second_half{ecdsa_s_for_nonce(nonce, first_half, digest_integer,
                                           private_scalar, parameters)};
  return ecdsa_signature_over_usable_halves(first_half, second_half,
                                            field_bytes);
}

// RFC 6979 Section 3.2 step h, sub-step 2 draws enough generator output to
// cover the order. The draw is the secret nonce, so it is taken in wiping
// storage before it is read out as an integer
auto ecdsa_nonce_candidate(const SignatureHashFunction hash,
                           const SecureString &hmac_key,
                           SecureString &hmac_value,
                           const std::size_t order_bits) -> CurveBignum {
  SecureString candidate;
  while (candidate.size() * 8 < order_bits) {
    hmac_value = hmac(hash, hmac_key, hmac_value);
    candidate.append(hmac_value);
  }

  return bits2int(candidate, order_bits);
}

// RFC 6979 Section 3.2 step h answers with the first signature a candidate
// yields. The bound it gives up at, and the refusal after the last attempt, are
// held here rather than left in the signing path below, as reaching either
// means two hundred and fifty six candidates refused in a row
auto ecdsa_signature_over_derived_nonces(
    const SignatureHashFunction hash, SecureString &hmac_key,
    SecureString &hmac_value, const std::size_t order_bits,
    const CurveBignum &digest_integer, const CurveBignum &private_scalar,
    const JacobianPoint &generator, const EllipticCurveParameters &parameters,
    const std::size_t field_bytes) -> std::optional<std::string> {
  for (std::size_t attempt = 0; attempt < 256; ++attempt) {
    auto nonce{ecdsa_nonce_candidate(hash, hmac_key, hmac_value, order_bits)};
    const SecureBignumScope nonce_scope{nonce};
    const auto signature{ecdsa_signature_for_nonce(nonce, digest_integer,
                                                   private_scalar, generator,
                                                   parameters, field_bytes)};
    if (signature.has_value()) {
      return signature;
    }

    advance_nonce_generator(hash, hmac_key, hmac_value);
  }

  return std::nullopt;
}

// ECDSA signature generation (FIPS 186-5 Section 6.4.1) with the per-signature
// nonce derived deterministically from the private key and the message digest,
// so that the signature never depends on the quality of the random generator
// (RFC 6979 Section 3.2)
auto sign_ecdsa(const EllipticCurve curve, const SignatureHashFunction hash,
                const std::string_view scalar, const std::string_view message)
    -> std::optional<std::string> {
  const auto parameters{to_curve_parameters(curve)};
  const auto field_bytes{parameters.field_bytes};
  const auto order_bits{bignum_bit_length(parameters.order)};
  const auto order_bytes{(order_bits + 7) / 8};
  const auto digest{digest_message(hash, message)};
  const auto digest_integer{bits2int(digest, order_bits)};
  auto private_scalar{bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(scalar)};
  const SecureBignumScope private_scalar_scope{private_scalar};
  const JacobianPoint generator{.x = parameters.generator_x,
                                .y = parameters.generator_y,
                                .z = bignum_from_u64<CURVE_BIGNUM_CAPACITY>(1)};

  auto private_octets{bignum_to_bytes(private_scalar, order_bytes)};
  const SecureStringScope private_octets_scope{private_octets};
  const auto hashed_octets{
      bits2octets(digest, parameters.order, order_bits, order_bytes)};

  // RFC 6979 Section 3.2 steps b to g: seed the HMAC generator. The generator
  // state and the private octets are derived from the private key, so they are
  // held in wiping storage that clears itself on every reassignment and on the
  // way out of this function
  const auto output_bytes{hash_sizes(hash).output_bytes};
  SecureString hmac_value(output_bytes, '\x01');
  SecureString hmac_key(output_bytes, '\x00');
  SecureString seed{hmac_value};
  seed.push_back('\x00');
  seed.append(private_octets);
  seed.append(hashed_octets);
  hmac_key = hmac(hash, hmac_key, seed);
  hmac_value = hmac(hash, hmac_key, hmac_value);
  seed = hmac_value;
  seed.push_back('\x01');
  seed.append(private_octets);
  seed.append(hashed_octets);
  hmac_key = hmac(hash, hmac_key, seed);
  hmac_value = hmac(hash, hmac_key, hmac_value);

  return ecdsa_signature_over_derived_nonces(
      hash, hmac_key, hmac_value, order_bits, digest_integer, private_scalar,
      generator, parameters, field_bytes);
}

// The public point [d]G of an elliptic curve private key recovered from its
// scalar, so a key parsed from a PEM document, which carries only the scalar on
// this backend, can still expose its public JWK
auto ec_public_from_scalar(const EllipticCurve curve,
                           const std::string_view scalar)
    -> std::pair<std::string, std::string> {
  const auto parameters{to_curve_parameters(curve)};
  const JacobianPoint generator{.x = parameters.generator_x,
                                .y = parameters.generator_y,
                                .z = bignum_from_u64<CURVE_BIGNUM_CAPACITY>(1)};
  auto scalar_number{bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(scalar)};
  const SecureBignumScope scalar_scope{scalar_number};
  // The complete-formula ladder returns a projective point, whose affine
  // coordinates are X / Z and Y / Z, not the Jacobian X / Z^2 and Y / Z^3, so
  // the normalization mirrors the constant-time affine recovery of the signing
  // path rather than the Jacobian point_to_affine
  const auto product{point_scalar_multiply_constant_time(
      scalar_number, generator, parameters)};
  const auto field{curve_field_context(parameters)};
  const auto z_inverse{field_inverse_ct(product.z, field)};
  auto coordinate_x{field_mod_multiply_ct(product.x, z_inverse, field)};
  auto coordinate_y{field_mod_multiply_ct(product.y, z_inverse, field)};
  bignum_normalize(coordinate_x);
  bignum_normalize(coordinate_y);
  return {bignum_to_bytes(coordinate_x, parameters.field_bytes),
          bignum_to_bytes(coordinate_y, parameters.field_bytes)};
}

// RFC 5915 Section 3: ECPrivateKey is a SEQUENCE whose second field is the
// private scalar as an OCTET STRING. Walking that structure is what admitted
// this key in the first place, so reading it again here can only repeat checks
// already made and turns nothing away. The document carries the scalar alone on
// this backend, so the public point is recomputed from it
auto ec_private_key_from_pkcs8(const PKCS8Key &parsed) -> PrivateKey {
  const auto sequence{der_read(parsed.key)};
  assert(sequence.has_value() && sequence->tag == 0x30);
  const auto version{der_read(sequence->content)};
  assert(version.has_value() && version->tag == 0x02);
  const auto scalar{der_read(version->rest)};
  assert(scalar.has_value() && scalar->tag == 0x04);
  const auto stripped_scalar{strip_left(scalar->content, '\x00')};
  auto padded_scalar{
      pad_left(stripped_scalar, curve_field_bytes(parsed.curve), '\x00')};
  const SecureStringScope padded_scalar_scope{padded_scalar};
  auto point{ec_public_from_scalar(parsed.curve, padded_scalar)};
  return PrivateKey{
      new PrivateKey::Internal{.kind = PrivateKey::Type::EllipticCurve,
                               .modulus = {},
                               .public_exponent = {},
                               .private_exponent = {},
                               .prime1 = {},
                               .prime2 = {},
                               .exponent1 = {},
                               .exponent2 = {},
                               .coefficient = {},
                               .scalar = padded_scalar,
                               .elliptic_curve = parsed.curve,
                               .edwards_seed = {},
                               .edwards_curve = {},
                               .coordinate_x = std::move(point.first),
                               .coordinate_y = std::move(point.second)}};
}

// RFC 8017 Appendix A.1.2 has RSAPrivateKey be a SEQUENCE of version, modulus,
// publicExponent, privateExponent and the further primes, and reading it apart
// is what admitted this key in the first place, so nothing is re-read here.
// Only the two-prime form, which is the one version zero names, can have its
// private operation taken through those primes by the cheaper path of RFC 8017
// Section 5.1.2 step 2.b, as the multi-prime form needs the further primes that
// follow them and this backend has no use for the five on their own
auto rsa_private_key_from_pkcs8(const PKCS8Key &parsed) -> PrivateKey {
  assert(parsed.rsa.version.size() == 1);
  const auto two_prime{parsed.rsa.version.front() == '\x00'};
  return PrivateKey{new PrivateKey::Internal{
      .kind = PrivateKey::Type::RSA,
      .modulus = std::string{parsed.rsa.modulus},
      .public_exponent = std::string{parsed.rsa.public_exponent},
      .private_exponent = std::string{parsed.rsa.private_exponent},
      .prime1 = two_prime ? std::string{parsed.rsa.prime1} : std::string{},
      .prime2 = two_prime ? std::string{parsed.rsa.prime2} : std::string{},
      .exponent1 =
          two_prime ? std::string{parsed.rsa.exponent1} : std::string{},
      .exponent2 =
          two_prime ? std::string{parsed.rsa.exponent2} : std::string{},
      .coefficient =
          two_prime ? std::string{parsed.rsa.coefficient} : std::string{},
      .scalar = {},
      .elliptic_curve = {},
      .edwards_seed = {},
      .edwards_curve = {},
      .rsa_pss_restricted = parsed.rsa_pss_restricted,
      .coordinate_x = {},
      .coordinate_y = {}}};
}

} // namespace

PrivateKey::PrivateKey(Internal *internal) noexcept : internal_{internal} {
}

PrivateKey::~PrivateKey() {
  if (internal_ != nullptr) {
    secure_zero(internal_->private_exponent);
    secure_zero(internal_->prime1);
    secure_zero(internal_->prime2);
    secure_zero(internal_->exponent1);
    secure_zero(internal_->exponent2);
    secure_zero(internal_->coefficient);
    secure_zero(internal_->scalar);
    secure_zero(internal_->edwards_seed);
    delete internal_;
  }
}

PrivateKey::PrivateKey(PrivateKey &&other) noexcept
    : internal_{other.internal_} {
  other.internal_ = nullptr;
}

auto PrivateKey::operator=(PrivateKey &&other) noexcept -> PrivateKey & {
  if (this != &other) {
    if (internal_ != nullptr) {
      secure_zero(internal_->private_exponent);
      secure_zero(internal_->prime1);
      secure_zero(internal_->prime2);
      secure_zero(internal_->exponent1);
      secure_zero(internal_->exponent2);
      secure_zero(internal_->coefficient);
      secure_zero(internal_->scalar);
      secure_zero(internal_->edwards_seed);
      delete internal_;
    }

    internal_ = other.internal_;
    other.internal_ = nullptr;
  }

  return *this;
}

auto PrivateKey::type() const noexcept -> Type {
  // A moved-from key holds no state, so reading its kind is a use-after-move
  assert(internal_ != nullptr);
  return internal_->kind;
}

auto make_private_key(const std::string_view pem) -> std::optional<PrivateKey> {
  auto der{pem_to_der(pem)};
  if (!der.has_value()) {
    return std::nullopt;
  }

  // The decoded PKCS#8 holds the whole private key, so it is wiped on return
  const SecureStringScope der_scope{der.value()};
  const auto parsed{parse_pkcs8(der.value())};
  if (!parsed.has_value()) {
    return std::nullopt;
  }

  switch (parsed->kind) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(PKCS8KeyKind::Edwards)
    break;
    case PKCS8KeyKind::RSA:
      return rsa_private_key_from_pkcs8(parsed.value());
    case PKCS8KeyKind::EllipticCurve:
      return ec_private_key_from_pkcs8(parsed.value());
  }

  const auto seed{der_read(parsed->key)};
  if (!seed.has_value() || seed->tag != 0x04 ||
      seed->content.size() != eddsa_public_key_bytes(parsed->edwards_curve)) {
    return std::nullopt;
  }

  return PrivateKey{
      new PrivateKey::Internal{.kind = PrivateKey::Type::Edwards,
                               .modulus = {},
                               .public_exponent = {},
                               .private_exponent = {},
                               .prime1 = {},
                               .prime2 = {},
                               .exponent1 = {},
                               .exponent2 = {},
                               .coefficient = {},
                               .scalar = {},
                               .elliptic_curve = {},
                               .edwards_seed = std::string{seed->content},
                               .edwards_curve = parsed->edwards_curve,
                               .coordinate_x = {},
                               .coordinate_y = {}}};
}

auto make_ec_private_key(const EllipticCurve curve,
                         const std::string_view scalar,
                         const std::string_view coordinate_x,
                         const std::string_view coordinate_y)
    -> std::optional<PrivateKey> {
  const auto stripped{strip_left(scalar, '\x00')};
  const auto width{curve_field_bytes(curve)};
  if (stripped.empty() || stripped.size() > width ||
      strip_left(coordinate_x, '\x00').size() > width ||
      strip_left(coordinate_y, '\x00').size() > width ||
      !ec_private_scalar_in_range(scalar, curve)) {
    return std::nullopt;
  }

  auto padded_scalar{pad_left(stripped, width, '\x00')};
  const SecureStringScope padded_scalar_scope{padded_scalar};
  // The stored public point must be the one the scalar actually generates, so a
  // document pairing the scalar with a different or off-curve public key is
  // rejected rather than trusted. A signature-based correspondence check cannot
  // catch this on a deterministic backend, where an attacker can craft a valid
  // point that verifies one precomputed signature (a duplicate-signature
  // key-selection attack), so the point is recomputed and compared directly
  const auto expected{ec_public_from_scalar(curve, padded_scalar)};
  if (pad_left(strip_left(coordinate_x, '\x00'), width, '\x00') !=
          expected.first ||
      pad_left(strip_left(coordinate_y, '\x00'), width, '\x00') !=
          expected.second) {
    return std::nullopt;
  }

  return PrivateKey{
      new PrivateKey::Internal{.kind = PrivateKey::Type::EllipticCurve,
                               .modulus = {},
                               .public_exponent = {},
                               .private_exponent = {},
                               .prime1 = {},
                               .prime2 = {},
                               .exponent1 = {},
                               .exponent2 = {},
                               .coefficient = {},
                               .scalar = std::string{padded_scalar},
                               .elliptic_curve = curve,
                               .edwards_seed = {},
                               .edwards_curve = {},
                               .coordinate_x = expected.first,
                               .coordinate_y = expected.second}};
}

auto generate_ec_private_key(const EllipticCurve curve,
                             const RandomSource &random_source_fallback)
    -> std::optional<PrivateKey> {
  const auto parameters{to_curve_parameters(curve)};
  const auto order_bits{bignum_bit_length(parameters.order)};
  const auto width{curve_field_bytes(curve)};
  const auto excess_bits{(width * 8u) - order_bits};

  // Rejection sampling into [1, order). Masking the surplus high bits keeps the
  // retry rate low even for P-521, whose order fills only 521 of its 528 bits.
  // The draws are bounded because the generator is the caller's, and one that
  // never lands in range would otherwise never let go
  std::string scalar(width, '\x00');
  const SecureStringScope scalar_scope{scalar};
  CurveBignum scalar_number;
  const SecureBignumScope scalar_number_scope{scalar_number};
  bool in_range{false};
  for (std::size_t attempt = 0; attempt < 256 && !in_range; ++attempt) {
    try {
      random_source_fallback.fill(std::span<std::uint8_t>{
          reinterpret_cast<std::uint8_t *>(scalar.data()), width});
    } catch (const std::exception &) {
      return std::nullopt;
    }

    scalar[0] =
        static_cast<char>(static_cast<std::uint8_t>(scalar[0]) &
                          static_cast<std::uint8_t>(0xffu >> excess_bits));
    scalar_number = bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(scalar);
    in_range = !bignum_is_zero(scalar_number) &&
               bignum_compare(scalar_number, parameters.order) < 0;
  }

  if (!in_range) {
    return std::nullopt;
  }

  const auto point{ec_public_from_scalar(curve, scalar)};
  return PrivateKey{
      new PrivateKey::Internal{.kind = PrivateKey::Type::EllipticCurve,
                               .modulus = {},
                               .public_exponent = {},
                               .private_exponent = {},
                               .prime1 = {},
                               .prime2 = {},
                               .exponent1 = {},
                               .exponent2 = {},
                               .coefficient = {},
                               .scalar = scalar,
                               .elliptic_curve = curve,
                               .edwards_seed = {},
                               .edwards_curve = {},
                               .coordinate_x = point.first,
                               .coordinate_y = point.second}};
}

auto make_edwards_private_key(const EdwardsCurve curve,
                              const std::string_view seed)
    -> std::optional<PrivateKey> {
  if (seed.size() != eddsa_public_key_bytes(curve)) {
    return std::nullopt;
  }

  return PrivateKey{new PrivateKey::Internal{.kind = PrivateKey::Type::Edwards,
                                             .modulus = {},
                                             .public_exponent = {},
                                             .private_exponent = {},
                                             .prime1 = {},
                                             .prime2 = {},
                                             .exponent1 = {},
                                             .exponent2 = {},
                                             .coefficient = {},
                                             .scalar = {},
                                             .elliptic_curve = {},
                                             .edwards_seed = std::string{seed},
                                             .edwards_curve = curve,
                                             .coordinate_x = {},
                                             .coordinate_y = {}}};
}

auto rsassa_pkcs1_v15_sign(const PrivateKey &key,
                           const SignatureHashFunction hash,
                           const std::string_view message)
    -> std::optional<std::string> {
  const auto *internal{key.internal()};
  if (internal == nullptr || internal->kind != PrivateKey::Type::RSA) {
    return std::nullopt;
  }

  // An id-RSASSA-PSS key is restricted to PSS and must not sign PKCS1v15
  if (internal->rsa_pss_restricted) {
    return std::nullopt;
  }

  const auto encoded{
      build_encoded_message(hash, message, internal->modulus.size())};
  if (!encoded.has_value()) {
    return std::nullopt;
  }

  return sign_rsa(*internal, encoded.value());
}

auto rsassa_pss_sign(const PrivateKey &key, const SignatureHashFunction hash,
                     const std::string_view message,
                     const RandomSource &random_source_fallback)
    -> std::optional<std::string> {
  const auto *internal{key.internal()};
  if (internal == nullptr || internal->kind != PrivateKey::Type::RSA) {
    return std::nullopt;
  }

  const auto encoded_bits{
      bignum_bit_length(bignum_from_bytes(internal->modulus)) - 1};
  const auto encoded{
      emsa_pss_encode(random_source_fallback, hash, message, encoded_bits)};
  if (!encoded.has_value()) {
    return std::nullopt;
  }

  return sign_rsa(*internal, encoded.value());
}

auto ecdsa_sign(const PrivateKey &key, const SignatureHashFunction hash,
                const std::string_view message) -> std::optional<std::string> {
  const auto *internal{key.internal()};
  if (internal == nullptr ||
      internal->kind != PrivateKey::Type::EllipticCurve) {
    return std::nullopt;
  }

  return sign_ecdsa(internal->elliptic_curve, hash, internal->scalar, message);
}

auto eddsa_sign(const PrivateKey &key, const std::string_view message)
    -> std::optional<std::string> {
  const auto *internal{key.internal()};
  if (internal == nullptr || internal->kind != PrivateKey::Type::Edwards) {
    return std::nullopt;
  }

  if (internal->edwards_curve == EdwardsCurve::Ed25519) {
    return edwards25519_sign(internal->edwards_seed, message);
  }

  return edwards448_sign(internal->edwards_seed, message);
}

auto derive_public_key(const PrivateKey &key) -> std::optional<PublicKey> {
  const auto *internal{key.internal()};
  if (internal == nullptr) {
    return std::nullopt;
  }

  switch (internal->kind) {
    SOURCEMETA_CORE_CRYPTO_LEAVING_CASE(PrivateKey::Type::Edwards)
    break;
    case PrivateKey::Type::RSA:
      return make_rsa_public_key(internal->modulus, internal->public_exponent);
    case PrivateKey::Type::EllipticCurve:
      // The public coordinates are populated for every elliptic curve private
      // key, whether supplied directly or recomputed from a PEM scalar at
      // parse time
      assert(!internal->coordinate_x.empty());
      return make_ec_public_key(internal->elliptic_curve,
                                internal->coordinate_x, internal->coordinate_y);
  }

  const auto point{internal->edwards_curve == EdwardsCurve::Ed25519
                       ? edwards25519_public_key(internal->edwards_seed)
                       : edwards448_public_key(internal->edwards_seed)};
  return make_eddsa_public_key(internal->edwards_curve, point);
}

#undef SOURCEMETA_CORE_CRYPTO_LEAVING_CASE

} // namespace sourcemeta::core
