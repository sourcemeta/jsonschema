#ifndef SOURCEMETA_CORE_CRYPTO_SHAKE256_H_
#define SOURCEMETA_CORE_CRYPTO_SHAKE256_H_

#ifndef SOURCEMETA_CORE_CRYPTO_EXPORT
#include <sourcemeta/core/crypto_export.h>
#endif

#include <cstddef>     // std::size_t
#include <string>      // std::string
#include <string_view> // std::string_view

namespace sourcemeta::core {

/// @ingroup crypto
/// Hash an input with the SHAKE256 extendable-output function (FIPS 202),
/// answering with as many octets as are asked for. Unlike the fixed-length
/// digests beside it, the output length is the caller's to choose, and any two
/// lengths share the shorter one as a prefix. This one is computed in process
/// on every build, as the system providers do not agree on an interface for an
/// extendable output. For example:
///
/// ```cpp
/// #include <sourcemeta/core/crypto.h>
/// #include <cassert>
///
/// const auto digest{sourcemeta::core::shake256("hello", 32)};
/// assert(digest.size() == 32);
/// ```
auto SOURCEMETA_CORE_CRYPTO_EXPORT shake256(const std::string_view input,
                                            const std::size_t output_length)
    -> std::string;

} // namespace sourcemeta::core

#endif
