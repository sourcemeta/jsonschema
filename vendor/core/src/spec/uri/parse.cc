#include <sourcemeta/core/ip.h>
#include <sourcemeta/core/text.h>
#include <sourcemeta/core/unicode.h>
#include <sourcemeta/core/uri.h>

#include "escaping.h"
#include "grammar.h"

#include <cassert>      // assert
#include <cctype>       // std::isalpha, std::isdigit
#include <charconv>     // std::from_chars
#include <cstddef>      // std::size_t
#include <cstdint>      // std::uint64_t, std::uint8_t, std::uint32_t
#include <limits>       // std::numeric_limits
#include <optional>     // std::optional, std::nullopt
#include <string>       // std::string
#include <string_view>  // std::string_view
#include <system_error> // std::errc
#include <type_traits>  // std::conditional_t
#include <utility>      // std::pair, std::move

namespace {

using namespace sourcemeta::core;

auto validate_percent_encoded_utf8(const std::string_view input,
                                   std::string_view::size_type position)
    -> std::string_view::size_type {
  assert(input[position] == URI_PERCENT);

  if (position + 2 >= input.size()) [[unlikely]] {
    throw sourcemeta::core::URIParseError{
        static_cast<std::uint64_t>(position + 1)};
  }

  if (hex_digit_value(input[position + 1]) < 0 ||
      hex_digit_value(input[position + 2]) < 0) [[unlikely]] {
    throw sourcemeta::core::URIParseError{
        static_cast<std::uint64_t>(position + 1)};
  }
  return 3;
}

[[maybe_unused]] auto
decode_utf8_codepoint(const std::string_view input,
                      const std::string_view::size_type position)
    -> std::pair<char32_t, std::uint8_t> {
  const auto decoded{sourcemeta::core::utf8_decode(input, position)};
  if (!decoded.has_value()) [[unlikely]] {
    throw sourcemeta::core::URIParseError{
        static_cast<std::uint64_t>(position + 1)};
  }

  return {decoded.value().first,
          static_cast<std::uint8_t>(decoded.value().second)};
}

// Step past the character at the given position when RFC 3987 widens the
// production being read to admit it, and refuse the input otherwise. The only
// two outcomes are a position that moved and a refusal that leaves no caller
// to answer, so nothing is reported back. Reading a URI rather than an IRI
// widens nothing, so every character this is handed there is refused
template <bool IRI, bool AllowIPrivate = false>
auto accept_iri_extension(const std::string_view input,
                          std::string_view::size_type &position) -> void {
  if constexpr (IRI) {
    if ((static_cast<unsigned char>(input[position]) & 0x80U) != 0U) {
      const auto [codepoint, length] = decode_utf8_codepoint(input, position);
      if (sourcemeta::core::is_ucschar(codepoint)) {
        position += length;
        return;
      }

      if constexpr (AllowIPrivate) {
        if (sourcemeta::core::is_iprivate(codepoint)) {
          position += length;
          return;
        }
      }
    }
  }

  throw sourcemeta::core::URIParseError{
      static_cast<std::uint64_t>(position + 1)};
}

// Every reader below turns down what it was handed in the same two ways,
// depending on whether it was asked to check the input or to take it apart, so
// what a refusal answers with is spelled out once here
template <bool CheckOnly, typename Value>
auto parse_refused()
    -> std::conditional_t<CheckOnly, bool, std::optional<Value>> {
  if constexpr (CheckOnly) {
    return false;
  } else {
    return std::nullopt;
  }
}

// A reader that has found what it was after answers with the text it took or
// with the bare fact that it was there, and steps past the delimiter either
// way, so what being taken looks like is spelled out once here
template <bool CheckOnly>
auto parse_taken(const std::string_view input,
                 const std::string_view::size_type start,
                 std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<std::string>> {
  const auto taken{input.substr(start, position - start)};
  position += 1;
  if constexpr (CheckOnly) {
    return true;
  } else {
    return std::string{taken};
  }
}

template <bool CheckOnly>
auto parse_scheme(const std::string_view input,
                  std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<std::string>> {
  // A scheme is read first and from the front, and an input with nothing in it
  // is turned down before any of this runs
  assert(position < input.size());
  if (!std::isalpha(static_cast<unsigned char>(input[position]))) {
    return parse_refused<CheckOnly, std::string>();
  }

  const auto start = position;
  position += 1;

  while (position < input.size() && uri_is_scheme_char(input[position])) {
    position += 1;
  }

  if (position < input.size() && input[position] == URI_COLON) {
    return parse_taken<CheckOnly>(input, start, position);
  }

  position = start;
  return parse_refused<CheckOnly, std::string>();
}

template <bool CheckOnly>
auto parse_port(const std::string_view input,
                std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<unsigned long>> {
  if (position >= input.size() ||
      !std::isdigit(static_cast<unsigned char>(input[position]))) {
    return parse_refused<CheckOnly, unsigned long>();
  }

  const auto start = position;
  while (position < input.size() &&
         std::isdigit(static_cast<unsigned char>(input[position]))) {
    position += 1;
  }

  if constexpr (CheckOnly) {
    return true;
  } else {
    const auto port_view = input.substr(start, position - start);
    unsigned long port_value{};
    const auto result = std::from_chars(
        port_view.data(), port_view.data() + port_view.size(), port_value);
    if (result.ec != std::errc{}) [[unlikely]] {
      throw sourcemeta::core::URIParseError{
          static_cast<std::uint64_t>(start + 1)};
    }

    return port_value;
  }
}

// RFC 3986 Section 3.2.2: IP-literal = "[" ( IPv6address / IPvFuture ) "]",
// with IPvFuture = "v" 1*HEXDIG "." 1*( unreserved / sub-delims / ":" )
auto is_ip_literal(const std::string_view content) -> bool {
  if (content.empty()) {
    return false;
  }

  if (content.front() != 'v' && content.front() != 'V') {
    return sourcemeta::core::is_ipv6(content);
  }

  std::string_view::size_type position{1};
  while (position < content.size() && hex_digit_value(content[position]) >= 0) {
    position += 1;
  }

  if (position == 1 || position >= content.size() ||
      content[position] != URI_DOT) {
    return false;
  }

  position += 1;
  if (position >= content.size()) {
    return false;
  }

  for (; position < content.size(); position += 1) {
    const auto character{content[position]};
    if (!uri_is_unreserved(character) && !uri_is_sub_delim(character) &&
        character != URI_COLON) {
      return false;
    }
  }

  return true;
}

template <bool CheckOnly>
auto parse_ipv6(const std::string_view input,
                std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, void, std::string> {
  assert(input[position] == URI_OPEN_BRACKET);

  const auto start = position;
  position += 1;
  const bool is_ipvfuture = position < input.size() &&
                            (input[position] == 'v' || input[position] == 'V');

  // RFC 3986: IP-literal = "[" ( IPv6address / IPvFuture ) "]"
  if (is_ipvfuture) {
    // IPvFuture = "v" 1*HEXDIG "." 1*( unreserved / sub-delims / ":" )
    position += 1;

    // Require 1*HEXDIG for the version
    if (position >= input.size() || input[position] == URI_CLOSE_BRACKET ||
        hex_digit_value(input[position]) < 0) [[unlikely]] {
      throw sourcemeta::core::URIParseError{
          static_cast<std::uint64_t>(position + 1)};
    }
    while (position < input.size() && input[position] != URI_CLOSE_BRACKET &&
           hex_digit_value(input[position]) >= 0) {
      position += 1;
    }

    // Require "." separator
    if (position >= input.size() || input[position] != URI_DOT) [[unlikely]] {
      throw sourcemeta::core::URIParseError{
          static_cast<std::uint64_t>(position + 1)};
    }
    position += 1;

    // Require 1*( unreserved / sub-delims / ":" )
    if (position >= input.size() || input[position] == URI_CLOSE_BRACKET)
        [[unlikely]] {
      throw sourcemeta::core::URIParseError{
          static_cast<std::uint64_t>(position + 1)};
    }
    while (position < input.size() && input[position] != URI_CLOSE_BRACKET) {
      const auto current = input[position];
      if (!uri_is_unreserved(current) && !uri_is_sub_delim(current) &&
          current != URI_COLON) [[unlikely]] {
        throw sourcemeta::core::URIParseError{
            static_cast<std::uint64_t>(position + 1)};
      }
      position += 1;
    }
  } else {
    // IPv6address: only HEXDIG, ":", and "." are valid
    while (position < input.size() && input[position] != URI_CLOSE_BRACKET) {
      const auto current = input[position];
      if (hex_digit_value(current) < 0 && current != URI_COLON &&
          current != URI_DOT) [[unlikely]] {
        throw sourcemeta::core::URIParseError{
            static_cast<std::uint64_t>(position + 1)};
      }
      position += 1;
    }
  }

  if (position >= input.size()) [[unlikely]] {
    throw sourcemeta::core::URIParseError{
        static_cast<std::uint64_t>(start + 1)};
  }

  const auto literal{input.substr(start + 1, position - start - 1)};
  if (!is_ipvfuture && !sourcemeta::core::is_ipv6(literal)) [[unlikely]] {
    throw sourcemeta::core::URIParseError{
        static_cast<std::uint64_t>(start + 1)};
  }

  if constexpr (CheckOnly) {
    position += 1;
  } else {
    std::string ipv6{literal};
    position += 1;
    return ipv6;
  }
}

template <bool CheckOnly, bool IRI>
auto parse_host(const std::string_view input,
                std::string_view::size_type &position,
                [[maybe_unused]] bool &ip_literal)
    -> std::conditional_t<CheckOnly, void, std::string> {
  if (position >= input.size()) {
    if constexpr (!CheckOnly) {
      return std::string{};
    } else {
      return;
    }
  }

  if (input[position] == URI_OPEN_BRACKET) {
    ip_literal = true;
    return parse_ipv6<CheckOnly>(input, position);
  }

  const auto start = position;
  while (position < input.size()) {
    const auto current = input[position];
    if (current == URI_COLON || current == URI_SLASH ||
        current == URI_QUESTION || current == URI_HASH || current == URI_AT) {
      break;
    }

    if (current == URI_PERCENT) {
      const auto skip = validate_percent_encoded_utf8(input, position);
      position += skip;
    } else if (uri_is_unreserved(current) || uri_is_sub_delim(current)) {
      position += 1;
    } else {
      accept_iri_extension<IRI>(input, position);
    }
  }

  if constexpr (!CheckOnly) {
    if (position == start) {
      return std::string{};
    }

    return std::string{input.substr(start, position - start)};
  }
}

template <bool CheckOnly, bool IRI>
auto parse_userinfo(const std::string_view input,
                    std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<std::string>> {
  const auto start = position;
  while (position < input.size()) {
    const auto current = input[position];
    if (current == URI_AT) {
      if constexpr (CheckOnly) {
        position += 1;
        return true;
      } else {
        std::string userinfo{input.substr(start, position - start)};
        position += 1;
        return userinfo;
      }
    }

    if (current == URI_PERCENT) {
      const auto skip = validate_percent_encoded_utf8(input, position);
      position += skip;
    } else if (uri_is_unreserved(current) || uri_is_sub_delim(current) ||
               current == URI_COLON) {
      position += 1;
    } else if constexpr (IRI) {
      if ((static_cast<unsigned char>(current) & 0x80U) == 0U) {
        break;
      }
      const auto [codepoint, length] = decode_utf8_codepoint(input, position);
      if (!sourcemeta::core::is_ucschar(codepoint)) {
        break;
      }
      position += length;
    } else {
      break;
    }
  }

  position = start;
  return parse_refused<CheckOnly, std::string>();
}

template <bool CheckOnly, bool IRI>
auto parse_path(const std::string_view input,
                std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<std::string>> {
  if (position >= input.size()) {
    return parse_refused<CheckOnly, std::string>();
  }

  const auto first_char = input[position];
  if (first_char == URI_QUESTION || first_char == URI_HASH) {
    return parse_refused<CheckOnly, std::string>();
  }

  const auto start = position;
  while (position < input.size()) {
    const auto current = input[position];
    if (current == URI_QUESTION || current == URI_HASH) {
      break;
    }

    if (current == URI_PERCENT) {
      const auto skip = validate_percent_encoded_utf8(input, position);
      position += skip;
    } else if (uri_is_pchar(current) || current == URI_SLASH) {
      position += 1;
    } else {
      accept_iri_extension<IRI>(input, position);
    }
  }

  if constexpr (CheckOnly) {
    return true;
  } else {
    return std::string{input.substr(start, position - start)};
  }
}

template <bool CheckOnly, bool IRI>
auto parse_query(const std::string_view input,
                 std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<std::string>> {
  if (position >= input.size() || input[position] != URI_QUESTION) {
    return parse_refused<CheckOnly, std::string>();
  }

  position += 1;
  const auto start = position;

  while (position < input.size()) {
    const auto current = input[position];
    if (current == URI_HASH) {
      break;
    }

    if (current == URI_PERCENT) {
      const auto skip = validate_percent_encoded_utf8(input, position);
      position += skip;
    } else if (uri_is_pchar(current) || current == URI_SLASH ||
               current == URI_QUESTION) {
      position += 1;
    } else {
      accept_iri_extension<IRI, true>(input, position);
    }
  }

  if constexpr (CheckOnly) {
    return true;
  } else {
    return std::string{input.substr(start, position - start)};
  }
}

template <bool CheckOnly, bool IRI>
auto parse_fragment(const std::string_view input,
                    std::string_view::size_type &position)
    -> std::conditional_t<CheckOnly, bool, std::optional<std::string>> {
  if (position >= input.size()) {
    return parse_refused<CheckOnly, std::string>();
  }

  // Every reader ahead of this one either reads to the end of the input or
  // stops at the number sign that opens the fragment
  assert(input[position] == URI_HASH);
  position += 1;
  const auto start = position;

  while (position < input.size()) {
    const auto current = input[position];

    if (current == URI_PERCENT) {
      const auto skip = validate_percent_encoded_utf8(input, position);
      position += skip;
    } else if (uri_is_pchar(current) || current == URI_SLASH ||
               current == URI_QUESTION) {
      position += 1;
    } else {
      accept_iri_extension<IRI>(input, position);
    }
  }

  if constexpr (CheckOnly) {
    return true;
  } else {
    return std::string{input.substr(start, position - start)};
  }
}

template <bool CheckOnly, bool IRI>
auto parse_authority(const std::string_view input,
                     std::string_view::size_type &position,
                     [[maybe_unused]] std::optional<std::string> &userinfo,
                     [[maybe_unused]] std::optional<std::string> &host,
                     [[maybe_unused]] std::optional<std::uint32_t> &port,
                     [[maybe_unused]] bool &ip_literal) -> void {
  if constexpr (CheckOnly) {
    parse_userinfo<true, IRI>(input, position);
    parse_host<true, IRI>(input, position, ip_literal);
  } else {
    auto userinfo_raw = parse_userinfo<false, IRI>(input, position);
    if (userinfo_raw.has_value()) {
      uri_unescape_unreserved_inplace(userinfo_raw.value());
      userinfo = std::move(userinfo_raw.value());
    }

    auto host_raw = parse_host<false, IRI>(input, position, ip_literal);
    uri_unescape_unreserved_inplace(host_raw);
    host = std::move(host_raw);
  }

  // RFC 3986: authority = [ userinfo "@" ] host [ ":" port ]
  // port = *DIGIT (empty port after colon is valid)
  if (position < input.size() && input[position] == URI_COLON) {
    position += 1;
    if constexpr (CheckOnly) {
      parse_port<true>(input, position);
    } else {
      const auto port_start = position;
      const auto port_value = parse_port<false>(input, position);
      if (port_value.has_value()) {
        if (port_value.value() > std::numeric_limits<std::uint32_t>::max())
            [[unlikely]] {
          throw sourcemeta::core::URIParseError{
              static_cast<std::uint64_t>(port_start + 1)};
        }

        port = static_cast<std::uint32_t>(port_value.value());
        // RFC 3986 Section 3.2 reads a port only inside an authority, and the
        // host of an authority is always recorded even when it is empty, so a
        // port never stands without one. Callers rely on this to ask about the
        // authority through the host alone
        assert(host.has_value());
      }
    }
  }

  if (position < input.size() && input[position] == URI_AT) [[unlikely]] {
    throw sourcemeta::core::URIParseError{
        static_cast<std::uint64_t>(position + 1)};
  }
}

template <bool CheckOnly, bool IRI>
auto do_parse(const std::string_view input,
              [[maybe_unused]] std::optional<std::string> &scheme,
              [[maybe_unused]] std::optional<std::string> &userinfo,
              [[maybe_unused]] std::optional<std::string> &host,
              [[maybe_unused]] std::optional<std::uint32_t> &port,
              [[maybe_unused]] std::optional<std::string> &path,
              [[maybe_unused]] std::optional<std::string> &query,
              [[maybe_unused]] std::optional<std::string> &fragment,
              [[maybe_unused]] bool &ip_literal) -> bool {
  if (input.empty()) {
    return false;
  }

  std::string_view::size_type position{0};

  bool has_scheme;
  if constexpr (CheckOnly) {
    has_scheme = parse_scheme<true>(input, position);
  } else {
    scheme = parse_scheme<false>(input, position);
    has_scheme = scheme.has_value();
  }

  const auto has_authority = position + 1 < input.size() &&
                             input[position] == URI_SLASH &&
                             input[position + 1] == URI_SLASH;

  if (has_authority) {
    position += 2;
    parse_authority<CheckOnly, IRI>(input, position, userinfo, host, port,
                                    ip_literal);

    // RFC 3986: hier-part = "//" authority path-abempty
    // path-abempty = *( "/" segment ), so after authority the next character
    // must be "/", "?", "#", or end-of-input
    if (position < input.size() && input[position] != URI_SLASH &&
        input[position] != URI_QUESTION && input[position] != URI_HASH)
        [[unlikely]] {
      throw sourcemeta::core::URIParseError{
          static_cast<std::uint64_t>(position + 1)};
    }
  }

  const auto path_start = position;
  bool has_path;
  if constexpr (CheckOnly) {
    has_path = parse_path<true, IRI>(input, position);
  } else {
    auto parsed_path = parse_path<false, IRI>(input, position);
    has_path = parsed_path.has_value();

    if (has_path) {
      // RFC 3986: relative-ref without authority uses path-noscheme,
      // where the first segment must not contain a colon
      if (!has_scheme && !has_authority) {
        // A path is only taken once a character that belongs to one has been
        // read, so what comes back is never empty
        const auto &path_value = parsed_path.value();
        assert(!path_value.empty());
        if (path_value[0] != URI_SLASH) {
          const auto first_slash = path_value.find(URI_SLASH);
          const auto colon_pos = path_value.find(URI_COLON);
          if (colon_pos != std::string::npos &&
              (first_slash == std::string::npos || colon_pos < first_slash))
              [[unlikely]] {
            throw sourcemeta::core::URIParseError{
                static_cast<std::uint64_t>(colon_pos + 1)};
          }
        }
      }

      uri_unescape_unreserved_inplace(parsed_path.value());
      path = std::move(parsed_path.value());
    }
  }

  if constexpr (CheckOnly) {
    if ((has_path && !has_scheme && !has_authority) &&
        (input[path_start] != URI_SLASH)) {
      const auto path_view = input.substr(path_start, position - path_start);
      const auto first_slash = path_view.find(URI_SLASH);
      const auto colon_pos = path_view.find(URI_COLON);
      if (colon_pos != std::string_view::npos &&
          (first_slash == std::string_view::npos || colon_pos < first_slash))
          [[unlikely]] {
        throw sourcemeta::core::URIParseError{
            static_cast<std::uint64_t>(path_start + colon_pos + 1)};
      }
    }
  }

  if constexpr (CheckOnly) {
    parse_query<true, IRI>(input, position);
    parse_fragment<true, IRI>(input, position);
  } else {
    auto parsed_query = parse_query<false, IRI>(input, position);
    if (parsed_query.has_value()) {
      uri_unescape_unreserved_inplace(parsed_query.value());
      query = std::move(parsed_query.value());
    }

    auto parsed_fragment = parse_fragment<false, IRI>(input, position);
    if (parsed_fragment.has_value()) {
      uri_unescape_unreserved_inplace(parsed_fragment.value());
      fragment = std::move(parsed_fragment.value());
    }
  }

  // Each of the three above either takes what it reads or refuses it outright,
  // and the last reads to the end rather than stopping at a delimiter, so none
  // of them hands back an input with anything of it left over
  assert(position == input.size());

  return has_scheme;
}

} // namespace

namespace sourcemeta::core {

auto URI::parse(const std::string_view input) -> void {
  assert(!this->scheme_.has_value());
  assert(!this->userinfo_.has_value());
  assert(!this->host_.has_value());
  assert(!this->port_.has_value());
  assert(!this->path_.has_value());
  assert(!this->query_.has_value());
  assert(!this->fragment_.has_value());
  if (this->iri_) {
    do_parse<false, true>(input, this->scheme_, this->userinfo_, this->host_,
                          this->port_, this->path_, this->query_,
                          this->fragment_, this->ip_literal_);
  } else {
    do_parse<false, false>(input, this->scheme_, this->userinfo_, this->host_,
                           this->port_, this->path_, this->query_,
                           this->fragment_, this->ip_literal_);
  }
}

auto URI::is_scheme(const std::string_view input) noexcept -> bool {
  if (input.empty() || !is_alpha(input.front())) {
    return false;
  }
  for (const auto character : input) {
    if (!uri_is_scheme_char(character)) {
      return false;
    }
  }
  return true;
}

auto URI::ip_literal_brackets(const std::string_view input) noexcept
    -> std::pair<std::size_t, std::size_t> {
  const std::pair<std::size_t, std::size_t> none{std::string_view::npos,
                                                 std::string_view::npos};
  // RFC 3986 Section 3.2: "The authority component is preceded by a double
  // slash ("//") and is terminated by the next slash ("/"), question mark
  // ("?"), or number sign ("#") character, or by the end of the URI"
  std::size_t authority_start{0};
  const auto delimiter{input.find_first_of(":/?#")};
  if (delimiter != std::string_view::npos && input[delimiter] == ':' &&
      URI::is_scheme(input.substr(0, delimiter)) &&
      input.substr(delimiter + 1, 2) == "//") {
    authority_start = delimiter + 3;
  } else if (input.starts_with("//")) {
    authority_start = 2;
  } else {
    return none;
  }

  auto authority_end{input.find_first_of("/?#", authority_start)};
  if (authority_end == std::string_view::npos) {
    authority_end = input.size();
  }

  // RFC 3986 Section 3.2: authority = [ userinfo "@" ] host [ ":" port ],
  // where neither the host nor the port can contain an at sign
  const auto userinfo_end{
      input.substr(authority_start, authority_end - authority_start)
          .rfind('@')};
  const auto host{userinfo_end == std::string_view::npos
                      ? authority_start
                      : authority_start + userinfo_end + 1};

  // RFC 3986 Section 3.2.2: "A host identified by an Internet Protocol literal
  // address, version 6 [RFC3513] or later, is distinguished by enclosing the
  // IP literal within square brackets ("[" and "]"). This is the only place
  // where square bracket characters are allowed in the URI syntax"
  if (host >= authority_end || input[host] != '[') {
    return none;
  }

  const auto closing{input.find(']', host)};
  if (closing >= authority_end ||
      (closing + 1 != authority_end && input[closing + 1] != ':')) {
    return none;
  }

  // Brackets around anything else cannot appear in a URI reference
  if (!is_ip_literal(input.substr(host + 1, closing - host - 1))) {
    return none;
  }

  return {host, closing};
}

auto URI::is_gen_delim(const char character) noexcept -> bool {
  return uri_is_gen_delim(character);
}

auto URI::is_pchar(const char character) noexcept -> bool {
  return uri_is_pchar(character);
}

auto URI::is_uri(const std::string_view input) noexcept -> bool {
  try {
    std::optional<std::string> scheme;
    std::optional<std::string> userinfo;
    std::optional<std::string> host;
    std::optional<std::string> path;
    std::optional<std::string> query;
    std::optional<std::string> fragment;
    std::optional<std::uint32_t> port;
    bool ip_literal{false};
    return do_parse<true, false>(input, scheme, userinfo, host, port, path,
                                 query, fragment, ip_literal);
  } catch (...) {
    return false;
  }
}

auto URI::is_uri_reference(const std::string_view input) noexcept -> bool {
  try {
    std::optional<std::string> scheme;
    std::optional<std::string> userinfo;
    std::optional<std::string> host;
    std::optional<std::string> path;
    std::optional<std::string> query;
    std::optional<std::string> fragment;
    std::optional<std::uint32_t> port;
    bool ip_literal{false};
    do_parse<true, false>(input, scheme, userinfo, host, port, path, query,
                          fragment, ip_literal);
    return true;
  } catch (...) {
    return false;
  }
}

auto URI::is_absolute_path_reference(const std::string_view input) noexcept
    -> bool {
  // RFC 3986 Section 4.2: a relative reference beginning with a single slash.
  // Two slashes would make it a network-path reference, naming an authority
  // of its own, and the second slash is not a pchar so the path-absolute
  // production refuses it on its own terms
  if (input.empty() || input.front() != URI_SLASH) {
    return false;
  }

  // RFC 3986 Section 3.4 and Section 3.5: query and fragment both admit the
  // slash and the question mark on top of pchar, so the scan only has to widen
  // once each delimiter is passed
  bool within_path{true};
  bool within_query{false};
  for (std::string_view::size_type position{1}; position < input.size();
       position += 1) {
    const auto character{input[position]};
    if (character == URI_SLASH) {
      // RFC 3986 Section 3.3: segment-nz requires at least one pchar, so a
      // second slash cannot open the path
      if (within_path && position == 1) {
        return false;
      }

      continue;
    }

    if (character == URI_QUESTION) {
      if (within_path) {
        within_path = false;
        within_query = true;
        continue;
      }

      // A further question mark is content within a query or a fragment
      continue;
    }

    if (character == URI_HASH) {
      // RFC 3986 Section 3.5: the number sign is outside the fragment
      // character set, so only the first one delimits
      if (!within_path && !within_query) {
        return false;
      }

      within_path = false;
      within_query = false;
      continue;
    }

    // RFC 3986 Section 2.1: pct-encoded = "%" HEXDIG HEXDIG, which the shared
    // character predicate admits the percent sign for without checking
    if (character == URI_PERCENT) {
      if (position + 2 >= input.size() || !is_hex_digit(input[position + 1]) ||
          !is_hex_digit(input[position + 2])) {
        return false;
      }

      position += 2;
      continue;
    }

    if (!uri_is_pchar(character)) {
      return false;
    }
  }

  return true;
}

auto URI::is_iri(const std::string_view input) noexcept -> bool {
  try {
    std::optional<std::string> scheme;
    std::optional<std::string> userinfo;
    std::optional<std::string> host;
    std::optional<std::string> path;
    std::optional<std::string> query;
    std::optional<std::string> fragment;
    std::optional<std::uint32_t> port;
    bool ip_literal{false};
    return do_parse<true, true>(input, scheme, userinfo, host, port, path,
                                query, fragment, ip_literal);
  } catch (...) {
    return false;
  }
}

auto URI::is_iri_reference(const std::string_view input) noexcept -> bool {
  try {
    std::optional<std::string> scheme;
    std::optional<std::string> userinfo;
    std::optional<std::string> host;
    std::optional<std::string> path;
    std::optional<std::string> query;
    std::optional<std::string> fragment;
    std::optional<std::uint32_t> port;
    bool ip_literal{false};
    do_parse<true, true>(input, scheme, userinfo, host, port, path, query,
                         fragment, ip_literal);
    return true;
  } catch (...) {
    return false;
  }
}

} // namespace sourcemeta::core
