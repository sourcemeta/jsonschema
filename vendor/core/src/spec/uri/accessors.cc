#include <sourcemeta/core/ip.h>
#include <sourcemeta/core/text.h>
#include <sourcemeta/core/uri.h>

#include <cstdint>     // std::uint32_t
#include <optional>    // std::optional, std::nullopt
#include <string_view> // std::string_view

namespace sourcemeta::core {

auto URI::is_relative() const -> bool {
  return !this->scheme().has_value();
}

auto URI::is_absolute() const noexcept -> bool {
  return this->scheme_.has_value();
}

auto URI::is_internationalized() const noexcept -> bool {
  return this->iri_;
}

auto URI::is_urn() const -> bool {
  const auto scheme{this->scheme()};
  return scheme.has_value() && scheme.value() == "urn";
}

auto URI::is_tag() const -> bool {
  const auto scheme{this->scheme()};
  return scheme.has_value() && scheme.value() == "tag";
}

auto URI::is_mailto() const -> bool {
  const auto scheme{this->scheme()};
  return scheme.has_value() && scheme.value() == "mailto";
}

auto URI::is_file() const -> bool {
  const auto scheme{this->scheme()};
  return scheme.has_value() && scheme.value() == "file";
}

// RFC 3986 Section 3.1: "an implementation should accept uppercase letters as
// equivalent to lowercase in scheme names"

auto URI::is_http() const -> bool {
  const auto scheme{this->scheme()};
  return scheme.has_value() && equals_ignore_case(scheme.value(), "http");
}

auto URI::is_https() const -> bool {
  const auto scheme{this->scheme()};
  return scheme.has_value() && equals_ignore_case(scheme.value(), "https");
}

auto URI::is_ipv4() const -> bool {
  return this->host_.has_value() &&
         sourcemeta::core::is_ipv4(this->host_.value());
}

auto URI::is_ipv6() const -> bool {
  return this->host_.has_value() &&
         sourcemeta::core::is_ipv6(this->host_.value());
}

auto URI::is_loopback() const -> bool {
  if (!this->host_.has_value()) {
    return false;
  }

  return ipv4_classify(this->host_.value()) == IPAddressClass::Loopback ||
         ipv6_classify(this->host_.value()) == IPAddressClass::Loopback;
}

auto URI::is_localhost() const -> bool {
  // RFC 3986 Section 3.2.2 separates an IP literal from a registered name, and
  // only the latter can be a domain name, so a bracketed host such as an
  // IPvFuture ending in the reserved labels does not qualify
  if (!this->host_.has_value() || this->ip_literal_) {
    return false;
  }

  // RFC 6761 Section 6.3 reserves "The domain 'localhost.' and any names
  // falling within '.localhost.'", where the trailing dot marks the absolute
  // form of a name that compares case-insensitively (RFC 4343 Section 2)
  std::string_view host{this->host_.value()};
  if (host.ends_with('.')) {
    host.remove_suffix(1);
  }

  constexpr std::string_view NAME{"localhost"};
  if (host.size() < NAME.size()) {
    return false;
  }

  if (host.size() > NAME.size() && host[host.size() - NAME.size() - 1] != '.') {
    return false;
  }

  return equals_ignore_case(host.substr(host.size() - NAME.size()), NAME);
}

// RFC 3986 Section 3.2 writes `authority = [ userinfo "@" ] host [ ":" port
// ]`, so a userinfo names an authority on its own and has to be asked about.
// A port is only ever read inside an authority, whose host is always recorded
// even when it is empty, so the host answers for the port as well

auto URI::is_fragment_only() const -> bool {
  return !this->scheme().has_value() && !this->userinfo().has_value() &&
         !this->host().has_value() && !this->path().has_value() &&
         !this->query().has_value() && this->fragment().has_value();
}

auto URI::empty() const -> bool {
  return !this->path_.has_value() && !this->userinfo_.has_value() &&
         !this->host_.has_value() && !this->scheme_.has_value() &&
         !this->fragment_.has_value() && !this->query_.has_value();
}

auto URI::scheme() const -> std::optional<std::string_view> {
  return this->scheme_;
}

auto URI::host() const -> std::optional<std::string_view> {
  return this->host_;
}

auto URI::port() const -> std::optional<std::uint32_t> {
  return this->port_;
}

auto URI::path() const -> std::optional<std::string_view> {
  if (this->path_.has_value()) {
    return this->path_.value();
  }

  return std::nullopt;
}

auto URI::fragment() const -> std::optional<std::string_view> {
  return this->fragment_;
}

auto URI::userinfo() const -> std::optional<std::string_view> {
  return this->userinfo_;
}

auto URI::has_same_authority(const URI &other) const noexcept -> bool {
  // RFC 3986 Section 3.2.2 wraps an IP literal in brackets and writes every
  // other host bare, so a host that reads the same either way still names a
  // different authority depending on which form it takes
  return this->userinfo_ == other.userinfo_ && this->host_ == other.host_ &&
         this->port_ == other.port_ && this->ip_literal_ == other.ip_literal_;
}

} // namespace sourcemeta::core
