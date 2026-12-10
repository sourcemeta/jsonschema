#include <sourcemeta/core/crypto_shake256.h>

#include "crypto_keccak.h"

#include <array>       // std::array
#include <cstddef>     // std::size_t
#include <cstdint>     // std::uint8_t, std::uint64_t
#include <string>      // std::string
#include <string_view> // std::string_view

namespace sourcemeta::core {

// Hash a string with SHAKE256, returning the requested number of output bytes
auto shake256(const std::string_view input, const std::size_t output_length)
    -> std::string {
  // The bitrate is 1600 - 2 * 256 = 1088 bits, that is 136 octets
  constexpr std::size_t RATE{136};
  std::array<std::uint64_t, 25> state{};
  auto *state_data{state.data()};

  std::size_t pointer{0};
  for (const auto character : input) {
    state_data[pointer / 8] ^=
        static_cast<std::uint64_t>(static_cast<std::uint8_t>(character))
        << (8 * (pointer % 8));
    pointer += 1;
    if (pointer == RATE) {
      keccak_permute(state);
      pointer = 0;
    }
  }

  // The SHAKE domain separation suffix is the bits 1111, padded to the rate
  // with the pad10*1 rule
  state[pointer / 8] ^= static_cast<std::uint64_t>(0x1f) << (8 * (pointer % 8));
  state[(RATE - 1) / 8] ^= static_cast<std::uint64_t>(0x80)
                           << (8 * ((RATE - 1) % 8));
  keccak_permute(state);

  std::string output;
  output.reserve(output_length);
  std::size_t squeeze_pointer{0};
  while (output.size() < output_length) {
    output.push_back(static_cast<char>(
        (state_data[squeeze_pointer / 8] >> (8 * (squeeze_pointer % 8))) &
        0xffU));
    squeeze_pointer += 1;
    if (squeeze_pointer == RATE) {
      keccak_permute(state);
      squeeze_pointer = 0;
    }
  }

  return output;
}

} // namespace sourcemeta::core
