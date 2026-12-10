#include <sourcemeta/core/text.h>
#include <sourcemeta/core/unicode.h>
#include <sourcemeta/core/uri.h>

#include "escaping.h"
#include "normalize.h"

#include <array>    // std::array
#include <cstdint>  // std::uint8_t
#include <optional> // std::optional, std::nullopt
#include <string>   // std::string

namespace sourcemeta::core {

namespace {

// Percent-decode the octets that an IRI may carry unencoded: the URI unreserved
// characters plus the non-ASCII characters permitted by RFC 3987. A
// percent-encoded ASCII unreserved octet is decoded on its own. A run of
// percent-encoded octets that together form a valid non-ASCII UTF-8 character
// is decoded to its literal bytes. Everything else, including private-use and
// reserved characters, is left percent-encoded.
// See https://www.rfc-editor.org/rfc/rfc3987#section-5.3.2.3
auto unescape_iunreserved_inplace(std::string &input) -> void {
  std::string output;
  output.reserve(input.size());

  for (std::string::size_type position{0}; position < input.size();) {
    if (!uri_is_percent_encoded(input, position)) {
      output += input[position];
      position += 1;
      continue;
    }

    const auto lead{
        static_cast<unsigned char>((hex_digit_value(input[position + 1]) << 4) |
                                   hex_digit_value(input[position + 2]))};
    const auto length{sourcemeta::core::utf8_lead_byte_size(lead)};

    if (length == 1) {
      if (uri_is_unreserved(static_cast<char>(lead))) {
        output += static_cast<char>(lead);
      } else {
        output += input[position];
        output += input[position + 1];
        output += input[position + 2];
      }
      position += 3;
      continue;
    }

    std::array<unsigned char, 4> bytes{};
    bytes[0] = lead;
    char32_t codepoint{0};
    if (length == 2) {
      codepoint = static_cast<char32_t>(lead & 0x1FU);
    } else if (length == 3) {
      codepoint = static_cast<char32_t>(lead & 0x0FU);
    } else {
      codepoint = static_cast<char32_t>(lead & 0x07U);
    }

    bool decodable{length >= 2};
    for (std::uint8_t offset{1}; decodable && offset < length; offset += 1) {
      const auto continuation_position{
          position + (static_cast<std::string::size_type>(offset) * 3)};
      if (!uri_is_percent_encoded(input, continuation_position)) {
        decodable = false;
        break;
      }
      const auto continuation{static_cast<unsigned char>(
          (hex_digit_value(input[continuation_position + 1]) << 4) |
          hex_digit_value(input[continuation_position + 2]))};
      if (!sourcemeta::core::is_utf8_continuation(continuation)) {
        decodable = false;
        break;
      }
      bytes[offset] = continuation;
      codepoint =
          (codepoint << 6) | static_cast<char32_t>(continuation & 0x3FU);
    }

    if (decodable && sourcemeta::core::is_valid_codepoint(codepoint) &&
        sourcemeta::core::utf8_codepoint_byte_count(codepoint) == length &&
        sourcemeta::core::is_ucschar(codepoint)) {
      for (std::uint8_t offset{0}; offset < length; offset += 1) {
        output += static_cast<char>(bytes[offset]);
      }
      position += static_cast<std::string::size_type>(length) * 3;
    } else {
      output += input[position];
      output += input[position + 1];
      output += input[position + 2];
      position += 3;
    }
  }

  input = std::move(output);
}

auto normalize_component(std::string &component, const bool iri) -> void {
  uri_normalize_percent_encoding_inplace(component);
  if (iri) {
    unescape_iunreserved_inplace(component);
  } else {
    uri_unescape_unreserved_inplace(component);
  }
}

} // namespace

auto URI::canonicalize() -> URI & {
  // Lowercase scheme (schemes are case-insensitive per RFC 3986)
  if (this->scheme_.has_value()) {
    sourcemeta::core::to_lowercase(this->scheme_.value());
  }

  // Canonicalize path by removing "." and ".." segments. RFC 3986 Section
  // 6.2.2.3 holds that "URI normalizers should remove dot-segments by applying
  // the remove_dot_segments algorithm to the path", and for a URI that carries
  // a scheme there is no later resolution for a leading block to matter to, so
  // the algorithm applies as written. Section 5.2.2 settles a reference that
  // declares a scheme the same way. Only a relative reference keeps the block,
  // which is what this module's extension is for
  if (this->path_.has_value()) {
    auto &current_path{this->path_.value()};
    sourcemeta::core::normalize_path(current_path, this->scheme_.has_value());
    if (current_path.empty()) {
      this->path_ = std::nullopt;
    }
  }

  // Remove empty fragment (empty fragments are optional per RFC 3986)
  if (this->fragment_.has_value() && this->fragment_.value().empty()) {
    this->fragment_ = std::nullopt;
  }

  // Percent-decode octets that form unreserved characters, or, for an IRI, the
  // wider set that also includes the non-ASCII characters permitted by RFC 3987
  // See https://www.rfc-editor.org/rfc/rfc3986#section-6.2.2.2
  // See https://www.rfc-editor.org/rfc/rfc3987#section-5.3.2.3
  if (this->path_.has_value()) {
    normalize_component(this->path_.value(), this->iri_);
  }

  if (this->query_.has_value()) {
    normalize_component(this->query_.value(), this->iri_);
  }

  if (this->fragment_.has_value()) {
    normalize_component(this->fragment_.value(), this->iri_);
  }

  if (this->userinfo_.has_value()) {
    normalize_component(this->userinfo_.value(), this->iri_);
  }

  // Hostnames are case-insensitive per RFC 3986, and the lowercasing must come
  // after decoding so that a percent-encoded uppercase letter is also folded
  if (this->host_.has_value()) {
    normalize_component(this->host_.value(), this->iri_);
    sourcemeta::core::to_lowercase(this->host_.value());
    // The case fold above also lowercases the digits inside percent-encoding
    // triplets, so the triplet hex is normalised back to uppercase last (RFC
    // 3986 Section 6.2.2.1 "the hexadecimal digits within a percent-encoding
    // triplet [...] should be normalized to use uppercase letters")
    uri_normalize_percent_encoding_inplace(this->host_.value());
  }

  // Remove default ports (80 for http, 443 for https)
  if (this->port_.has_value() && this->scheme_.has_value()) {
    const auto port_value = this->port_.value();
    const auto scheme_value = this->scheme_.value();

    if ((scheme_value == "http" && port_value == 80) ||
        (scheme_value == "https" && port_value == 443)) {
      this->port_ = std::nullopt;
    }
  }

  // RFC 3986 Section 6.2.3 holds that "a URI that uses the generic syntax for
  // authority with an empty path should be normalized to a path of "/"", and
  // names that spelling the normal form for the scheme. Eliding a default
  // port above is the other half of that same paragraph, so doing only the
  // one would answer a URI written with the port elided with a spelling the
  // paragraph calls equivalent to the normal form but different from it, and
  // two names for the one place would stop meeting
  //
  // That equivalence is the scheme's to define, which the same section rests
  // the example on, "because the "http" scheme [...] defines an empty path to
  // be equivalent to "/"". A scheme that reads an empty path as something
  // other than a root, rather than as nothing at all, is a scheme this would
  // be answering for, and Section 6.1 has comparison "strictly avoiding false
  // positives" where it merely minimises the opposite. So this goes no
  // further than the two the section spells out, which is as far as the port
  // above goes
  //
  // An authority that names no host is not the generic syntax the rule speaks
  // of either, and giving one a path matches nothing better, while resolving
  // a network-path reference leans on it staying as it is
  if (this->host_.has_value() && !this->host_.value().empty() &&
      this->scheme_.has_value() &&
      (this->scheme_.value() == "http" || this->scheme_.value() == "https") &&
      !this->path_.has_value()) {
    this->path_ = "/";
  }

  return *this;
}

auto URI::canonicalize(const std::string_view input) -> std::string {
  return URI{input}.canonicalize().recompose();
}

auto URI::try_canonicalize(const std::string_view input)
    -> std::optional<std::string> {
  // Whether an input is a URI at all is only settled by reading it apart, and
  // the reader turns down what it cannot read by throwing, so this is where
  // that refusal becomes an answer rather than something the caller handles
  try {
    return URI{input}.canonicalize().recompose();
  } catch (const URIParseError &) {
    return std::nullopt;
  }
}

} // namespace sourcemeta::core
