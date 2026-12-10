#ifndef SOURCEMETA_CORE_CRYPTO_FILL_RANDOM_H_
#define SOURCEMETA_CORE_CRYPTO_FILL_RANDOM_H_

#include <sourcemeta/core/text.h>

#include <cstddef> // std::size_t
#include <cstdint> // std::uint8_t
#include <span>    // std::span

namespace sourcemeta::core {

// The three parts of the system entropy source, each defined once per backend:
// the draw itself, which answers with whether it managed, the most the provider
// behind it takes in one call, and what a refusal raises. Keeping the draw a
// plain answer leaves the chunking and the refusal in one shared place rather
// than written out once per provider
auto system_entropy_draw(std::span<std::uint8_t> chunk) -> bool;
auto system_entropy_maximum_per_call() -> std::size_t;
auto system_entropy_message() -> StaticString;

} // namespace sourcemeta::core

#endif
