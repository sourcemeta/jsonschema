#include <sourcemeta/core/crypto_ecdh.h>

#include "crypto_bignum.h"
#include "crypto_ecc.h"
#include "crypto_other.h"

#include <cassert>  // assert
#include <optional> // std::optional, std::nullopt
#include <string>   // std::string

// A from-scratch ECDH primitive for the reference backend, over the shared
// constant-time elliptic curve arithmetic. The shared secret is the affine x
// coordinate of the peer point multiplied by the own scalar (SEC1, the form
// RFC 7518 Section 4.6 consumes)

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
} // namespace

auto ecdh_derive(const PrivateKey &private_key, const PublicKey &public_key)
    -> std::optional<std::string> {
  const auto *const private_internal{private_key.internal()};
  const auto *const public_internal{public_key.internal()};
  if (private_internal == nullptr || public_internal == nullptr ||
      private_internal->kind != PrivateKey::Type::EllipticCurve ||
      public_internal->kind != PublicKey::Type::EllipticCurve ||
      private_internal->elliptic_curve != public_internal->elliptic_curve) {
    return std::nullopt;
  }

  const auto parameters{to_curve_parameters(private_internal->elliptic_curve)};
  const auto peer_x{
      bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(public_internal->coordinate_x)};
  const auto peer_y{
      bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(public_internal->coordinate_y)};
  // Invalid-curve defense: a pair of coordinates becomes a key only where it is
  // a point of the curve, which is the one place an EC public key is built on
  // this backend, so the peer key carries that already
  assert(point_on_curve(peer_x, peer_y, parameters));

  const JacobianPoint peer_point{
      .x = peer_x, .y = peer_y, .z = bignum_from_u64<CURVE_BIGNUM_CAPACITY>(1)};
  auto scalar{
      bignum_from_bytes<CURVE_BIGNUM_CAPACITY>(private_internal->scalar)};
  const SecureBignumScope scalar_scope{scalar};
  const auto product{
      point_scalar_multiply_constant_time(scalar, peer_point, parameters)};
  const auto shared_x{point_affine_x_constant_time(product, parameters)};
  return bignum_to_bytes(shared_x, parameters.field_bytes);
}

#undef SOURCEMETA_CORE_CRYPTO_LEAVING_CASE

} // namespace sourcemeta::core
