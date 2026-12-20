#ifndef SOURCEMETA_CORE_CRYPTO_PROVIDER_H_
#define SOURCEMETA_CORE_CRYPTO_PROVIDER_H_

#include <cassert> // assert

// A primitive that hands its work to a system provider has to answer for a
// refusal from it, where the backend that computes the same thing in process
// has no refusal to report: the operation it performs either runs or the
// process is already gone. Saying which of the two a build is keeps the answer
// where a provider build needs it and keeps the in-process build from carrying
// an arm nothing can take. The value is bound before it reaches either form, so
// the call behind it runs whether or not assertions are compiled in, and the
// directives sit outside the functions, since one inside takes a region nothing
// reaches
#if defined(SOURCEMETA_CORE_CRYPTO_BACKEND_REFERENCE)
#define SOURCEMETA_CORE_CRYPTO_PROVIDER_ANSWERED(value) assert(value);
#else
#define SOURCEMETA_CORE_CRYPTO_PROVIDER_ANSWERED(value)                        \
  if (!(value)) {                                                              \
    return std::nullopt;                                                       \
  }
#endif

// The same, where a refusal has no shorter answer than throwing, as the value
// the caller would otherwise be handed is a buffer of zeroes standing in for
// key material
#if defined(SOURCEMETA_CORE_CRYPTO_BACKEND_REFERENCE)
#define SOURCEMETA_CORE_CRYPTO_PROVIDER_RAISED(value, message) assert(value);
#else
#define SOURCEMETA_CORE_CRYPTO_PROVIDER_RAISED(value, message)                 \
  if (!(value)) {                                                              \
    throw sourcemeta::core::CryptoError(message);                              \
  }
#endif

#endif
