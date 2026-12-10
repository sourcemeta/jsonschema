#ifndef SOURCEMETA_BLAZE_BINPACK_LOADER_V1_ANY_H_
#define SOURCEMETA_BLAZE_BINPACK_LOADER_V1_ANY_H_

#include <sourcemeta/blaze/binpack.h>
#include <sourcemeta/core/json.h>

#include <cassert> // assert
#include <utility> // std::move
#include <vector>  // std::vector

namespace sourcemeta::blaze::v1 {

// The encoding names are the ones the JSON BinPack specification defines, so
// they keep their casing rather than following the C++ naming convention
// NOLINTBEGIN(readability-identifier-naming)

inline auto BYTE_CHOICE_INDEX(const sourcemeta::core::JSON &options)
    -> BinPackEncoding {
  assert(options.defines("choices"));
  const auto &choices{options.at("choices")};
  assert(choices.is_array());
  const auto &array{choices.as_array()};
  std::vector<sourcemeta::core::JSON> elements{array.cbegin(), array.cend()};
  return sourcemeta::blaze::BYTE_CHOICE_INDEX{.choices = std::move(elements)};
}

inline auto LARGE_CHOICE_INDEX(const sourcemeta::core::JSON &options)
    -> BinPackEncoding {
  assert(options.defines("choices"));
  const auto &choices{options.at("choices")};
  assert(choices.is_array());
  const auto &array{choices.as_array()};
  std::vector<sourcemeta::core::JSON> elements{array.cbegin(), array.cend()};
  return sourcemeta::blaze::LARGE_CHOICE_INDEX{.choices = std::move(elements)};
}

inline auto TOP_LEVEL_BYTE_CHOICE_INDEX(const sourcemeta::core::JSON &options)
    -> BinPackEncoding {
  assert(options.defines("choices"));
  const auto &choices{options.at("choices")};
  assert(choices.is_array());
  const auto &array{choices.as_array()};
  std::vector<sourcemeta::core::JSON> elements{array.cbegin(), array.cend()};
  return sourcemeta::blaze::TOP_LEVEL_BYTE_CHOICE_INDEX{
      .choices = std::move(elements)};
}

inline auto CONST_NONE(const sourcemeta::core::JSON &options)
    -> BinPackEncoding {
  assert(options.defines("value"));
  return sourcemeta::blaze::CONST_NONE{.value = options.at("value")};
}

inline auto ANY_PACKED_TYPE_TAG_BYTE_PREFIX(
    [[maybe_unused]] const sourcemeta::core::JSON &options) -> BinPackEncoding {
  return sourcemeta::blaze::ANY_PACKED_TYPE_TAG_BYTE_PREFIX{};
}

// NOLINTEND(readability-identifier-naming)
} // namespace sourcemeta::blaze::v1

#endif
