#include <sourcemeta/core/dns.h>
#include <sourcemeta/core/http.h>
#include <sourcemeta/core/text.h>

#include <chrono>      // std::chrono::seconds
#include <cstddef>     // std::size_t
#include <optional>    // std::optional, std::nullopt
#include <string>      // std::string
#include <string_view> // std::string_view

namespace {

auto is_cookie_octet(const char character) noexcept -> bool {
  // RFC 6265 §4.1.1: cookie-octet = %x21 / %x23-2B / %x2D-3A / %x3C-5B /
  // %x5D-7E, that is US-ASCII excluding CTLs, whitespace, DQUOTE, comma,
  // semicolon, and backslash
  const auto value{static_cast<unsigned char>(character)};
  return value == 0x21 || (value >= 0x23 && value <= 0x2B) ||
         (value >= 0x2D && value <= 0x3A) || (value >= 0x3C && value <= 0x5B) ||
         (value >= 0x5D && value <= 0x7E);
}

auto is_attribute_octet(const char character) noexcept -> bool {
  // RFC 6265bis §4.1.1: path-value and domain-value are made of av-octet =
  // %x20-3A / %x3C-7E, that is printable US-ASCII excluding the ";" delimiter,
  // control characters, DEL, and any non-ASCII byte
  const auto value{static_cast<unsigned char>(character)};
  return value >= 0x20 && value <= 0x7E && character != ';';
}

auto is_cookie_value(const std::string_view value) noexcept -> bool {
  // RFC 6265 §4.1.1: cookie-value is either bare cookie-octets or the same
  // wrapped in a matched pair of double quotes
  for (const auto character : sourcemeta::core::unquote(value, '"')) {
    if (!is_cookie_octet(character)) {
      return false;
    }
  }

  return true;
}

auto is_attribute_value(const std::string_view value) noexcept -> bool {
  for (const auto character : value) {
    if (!is_attribute_octet(character)) {
      return false;
    }
  }

  return true;
}

auto is_cookie_domain(const std::string_view value) -> bool {
  // RFC 6265 §4.1.2.3 lets a domain carry an ignorable leading dot, which is
  // dropped before the remainder is checked as an RFC 1123 host name
  const auto host{value.starts_with('.') ? value.substr(1) : value};
  return sourcemeta::core::is_hostname(host);
}

constexpr std::string_view COOKIE_PAIR_SEPARATOR{"="};
constexpr std::string_view COOKIE_ATTRIBUTE_SEPARATOR{"; "};
constexpr std::string_view COOKIE_DOMAIN{"Domain="};
constexpr std::string_view COOKIE_PATH{"Path="};
constexpr std::string_view COOKIE_MAX_AGE{"Max-Age="};
constexpr std::string_view COOKIE_SECURE{"Secure"};
constexpr std::string_view COOKIE_HTTP_ONLY{"HttpOnly"};
constexpr std::string_view COOKIE_SAME_SITE{"SameSite="};
constexpr std::string_view COOKIE_SAME_SITE_STRICT{"Strict"};
constexpr std::string_view COOKIE_SAME_SITE_LAX{"Lax"};
constexpr std::string_view COOKIE_SAME_SITE_NONE{"None"};

// Clang reads an exhaustive switch as carrying an arm for the value that never
// arrives, which this fold closes by labelling as the default the one arm that
// leaves the switch for the answer below it, so every compiler answers a value
// no enumerator names the same way. The directives sit at file scope, since one
// inside a function takes a region nothing reaches
#if defined(__clang__)
#define SOURCEMETA_CORE_HTTP_LEAVING_CASE(value) default:
#else
#define SOURCEMETA_CORE_HTTP_LEAVING_CASE(value) case value:
#endif

auto same_site_token(const sourcemeta::core::HTTPCookieSameSite value) noexcept
    -> std::string_view {
  switch (value) {
    SOURCEMETA_CORE_HTTP_LEAVING_CASE(
        sourcemeta::core::HTTPCookieSameSite::None)
    break;
    case sourcemeta::core::HTTPCookieSameSite::Strict:
      return COOKIE_SAME_SITE_STRICT;
    case sourcemeta::core::HTTPCookieSameSite::Lax:
      return COOKIE_SAME_SITE_LAX;
  }

  return COOKIE_SAME_SITE_NONE;
}

#undef SOURCEMETA_CORE_HTTP_LEAVING_CASE

auto required_size(const sourcemeta::core::HTTPCookie &cookie,
                   const std::string_view max_age) noexcept -> std::size_t {
  std::size_t size{cookie.name.size() + COOKIE_PAIR_SEPARATOR.size() +
                   cookie.value.size()};
  if (cookie.domain.has_value()) {
    size += COOKIE_ATTRIBUTE_SEPARATOR.size() + COOKIE_DOMAIN.size() +
            cookie.domain->size();
  }
  if (cookie.path.has_value()) {
    size += COOKIE_ATTRIBUTE_SEPARATOR.size() + COOKIE_PATH.size() +
            cookie.path->size();
  }
  if (cookie.max_age.has_value()) {
    size += COOKIE_ATTRIBUTE_SEPARATOR.size() + COOKIE_MAX_AGE.size() +
            max_age.size();
  }
  if (cookie.secure) {
    size += COOKIE_ATTRIBUTE_SEPARATOR.size() + COOKIE_SECURE.size();
  }
  if (cookie.http_only) {
    size += COOKIE_ATTRIBUTE_SEPARATOR.size() + COOKIE_HTTP_ONLY.size();
  }
  if (cookie.same_site.has_value()) {
    size += COOKIE_ATTRIBUTE_SEPARATOR.size() + COOKIE_SAME_SITE.size() +
            same_site_token(*cookie.same_site).size();
  }
  return size;
}

} // namespace

namespace sourcemeta::core {

auto http_expire_cookie(const HTTPCookie &cookie) -> HTTPCookie {
  HTTPCookie result{cookie};
  result.value = {};
  result.max_age = std::chrono::seconds{0};
  return result;
}

auto http_cookie_valid(const HTTPCookie &cookie) -> bool {
  // Every length ceiling is weighed before the scans below, so an oversized
  // input is refused without a pass over it

  // RFC 6265bis §5.7 ignores a cookie whose name and value are together longer
  // than the ceiling, so one that large can never be stored
  if (cookie.name.size() + cookie.value.size() >
      HTTP_COOKIE_MAXIMUM_NAME_VALUE_LENGTH) {
    return false;
  }

  if (!sourcemeta::core::http_is_token(cookie.name) ||
      !is_cookie_value(cookie.value)) {
    return false;
  }

  // RFC 6265bis §5.6 ignores an over-long attribute value while keeping the
  // rest of the cookie, which would silently change the scope the server asked
  // for. The path is the only attribute a caller can make that long, since a
  // host name is already bounded by RFC 1123 §2.1 and a lifetime by the digits
  // of a second count
  if (cookie.path.has_value() &&
      (cookie.path->size() > HTTP_COOKIE_MAXIMUM_ATTRIBUTE_VALUE_LENGTH ||
       !is_attribute_value(*cookie.path))) {
    return false;
  }

  if (cookie.domain.has_value() && !is_cookie_domain(*cookie.domain)) {
    return false;
  }

  // RFC 6265 §4.1.1 grammar is "non-zero-digit *DIGIT", which technically
  // excludes 0, but RFC 6265 §5.2.2 defines the expire-now semantics of a
  // delta-seconds value less than or equal to 0, and Max-Age=0 is the universal
  // idiom every user agent honors to delete a cookie immediately (Max-Age=1 is
  // not equivalent, as it delays expiry by one second). Only a negative expiry
  // is rejected here, since it cannot be serialised
  if (cookie.max_age.has_value() && cookie.max_age->count() < 0) {
    return false;
  }

  // RFC 6265bis §5.7 ignores a cookie whose same-site mode is none unless it is
  // also marked secure. The mode is read through the same mapping that writes
  // it out, so a value standing for none there cannot pass as something else
  // here
  if (cookie.same_site.has_value() &&
      same_site_token(*cookie.same_site) == COOKIE_SAME_SITE_NONE &&
      !cookie.secure) {
    return false;
  }

  // RFC 6265bis §4.1.3.1 requires a cookie whose name carries the secure prefix
  // to be marked secure. The prefix is matched case-insensitively because RFC
  // 6265bis §5.4 has user agents do so, and a mismatched cookie is dropped
  if (starts_with_ignore_case(cookie.name, "__Secure-") && !cookie.secure) {
    return false;
  }

  // RFC 6265bis §4.1.3.2 requires a cookie whose name carries the host prefix
  // to be marked secure, scoped to the root path, and free of a domain, again
  // matched case-insensitively to agree with the user agent
  if (starts_with_ignore_case(cookie.name, "__Host-") &&
      (!cookie.secure || cookie.domain.has_value() ||
       !cookie.path.has_value() || *cookie.path != "/")) {
    return false;
  }

  return true;
}

auto http_serialize_cookie(const HTTPCookie &cookie, std::string &out) -> bool {
  if (!http_cookie_valid(cookie)) {
    return false;
  }

  // Format the max age into a stack buffer, avoiding an intermediate heap
  // allocation
  DigitsBuffer max_age_buffer;
  std::string_view max_age;
  if (cookie.max_age.has_value()) {
    max_age = digits_view(cookie.max_age->count(), max_age_buffer);
  }

  out.reserve(out.size() + required_size(cookie, max_age));
  out.append(cookie.name);
  out.append(COOKIE_PAIR_SEPARATOR);
  out.append(cookie.value);

  if (cookie.domain.has_value()) {
    out.append(COOKIE_ATTRIBUTE_SEPARATOR);
    out.append(COOKIE_DOMAIN);
    out.append(*cookie.domain);
  }

  if (cookie.path.has_value()) {
    out.append(COOKIE_ATTRIBUTE_SEPARATOR);
    out.append(COOKIE_PATH);
    out.append(*cookie.path);
  }

  if (cookie.max_age.has_value()) {
    out.append(COOKIE_ATTRIBUTE_SEPARATOR);
    out.append(COOKIE_MAX_AGE);
    out.append(max_age);
  }

  if (cookie.secure) {
    out.append(COOKIE_ATTRIBUTE_SEPARATOR);
    out.append(COOKIE_SECURE);
  }

  if (cookie.http_only) {
    out.append(COOKIE_ATTRIBUTE_SEPARATOR);
    out.append(COOKIE_HTTP_ONLY);
  }

  if (cookie.same_site.has_value()) {
    out.append(COOKIE_ATTRIBUTE_SEPARATOR);
    out.append(COOKIE_SAME_SITE);
    out.append(same_site_token(*cookie.same_site));
  }

  return true;
}

auto http_serialize_cookie(const HTTPCookie &cookie)
    -> std::optional<std::string> {
  std::string out;
  if (!http_serialize_cookie(cookie, out)) {
    return std::nullopt;
  }

  return out;
}

} // namespace sourcemeta::core
