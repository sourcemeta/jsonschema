#ifndef SOURCEMETA_CORE_TIME_H_
#define SOURCEMETA_CORE_TIME_H_

#ifndef SOURCEMETA_CORE_TIME_EXPORT
#include <sourcemeta/core/time_export.h>
#endif

#include <array>       // std::array
#include <cassert>     // assert
#include <chrono>      // std::chrono
#include <cstdint>     // std::uint8_t, std::uint16_t
#include <optional>    // std::optional
#include <string>      // std::string
#include <string_view> // std::string_view

/// @defgroup time Time
/// @brief A growing implementation of time-related utilities for standards
/// such as RFC 7231 (GMT) and RFC 3339 (Internet Date/Time Format).
///
/// This functionality is included as follows:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// ```

namespace sourcemeta::core {

/// @ingroup time
/// Format a time point as an RFC 9110 §5.6.7 IMF-fixdate string. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(0)};
/// assert(sourcemeta::core::to_imf_fixdate(point) ==
///   "Thu, 01 Jan 1970 00:00:00 GMT");
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto to_imf_fixdate(const std::chrono::system_clock::time_point time)
    -> std::string;

/// @ingroup time
/// Parse an RFC 9110 §5.6.7 IMF-fixdate string into a time point. The leading
/// day-name is validated as a real weekday name but is not cross-checked
/// against the calendar date, so a syntactically valid string whose day-name
/// disagrees with its date is still accepted. RFC 9110 imposes no recipient
/// requirement to reject such a string, the day-name is redundant with the
/// date, and this matches how browsers and common clients behave. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{
///     sourcemeta::core::from_imf_fixdate("Thu, 01 Jan 1970 00:00:00 GMT")};
/// assert(point.has_value());
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto from_imf_fixdate(const std::string_view value)
    -> std::optional<std::chrono::system_clock::time_point>;

/// @ingroup time
/// Format a time point as an RFC 850 date string. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(0)};
/// assert(sourcemeta::core::to_rfc850_date(point) ==
///   "Thursday, 01-Jan-70 00:00:00 GMT");
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto to_rfc850_date(const std::chrono::system_clock::time_point time)
    -> std::string;

/// @ingroup time
/// Parse an RFC 850 date string into a time point. The two-digit year is
/// interpreted per RFC 9110 §5.6.7. The leading day-name is validated as a real
/// weekday name but is not cross-checked against the calendar date, so a
/// syntactically valid string whose day-name disagrees with its date is still
/// accepted. RFC 9110 imposes no recipient requirement to reject such a string,
/// the day-name is redundant with the date, and this matches how browsers and
/// common clients behave. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{
///     sourcemeta::core::from_rfc850_date("Sunday, 06-Nov-94 08:49:37 GMT")};
/// assert(point.has_value());
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto from_rfc850_date(const std::string_view value)
    -> std::optional<std::chrono::system_clock::time_point>;

/// @ingroup time
/// Format a time point as an RFC 9110 §5.6.7 asctime-date string. The output
/// matches the ANSI C `asctime()` field layout but omits the trailing newline
/// that `asctime()` itself appends. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(0)};
/// assert(sourcemeta::core::to_asctime(point) == "Thu Jan  1 00:00:00 1970");
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto to_asctime(const std::chrono::system_clock::time_point time)
    -> std::string;

/// @ingroup time
/// Parse an RFC 9110 §5.6.7 asctime-date string into a time point. The format
/// has no timezone token and is interpreted as GMT. The leading day-name is
/// validated as a real weekday name but is not cross-checked against the
/// calendar date, so a syntactically valid string whose day-name disagrees with
/// its date is still accepted. RFC 9110 imposes no recipient requirement to
/// reject such a string, the day-name is redundant with the date, and this
/// matches how browsers and common clients behave. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{
///     sourcemeta::core::from_asctime("Sun Nov  6 08:49:37 1994")};
/// assert(point.has_value());
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto from_asctime(const std::string_view value)
    -> std::optional<std::chrono::system_clock::time_point>;

/// @ingroup time
/// Format a time point as an ISO 8601 basic format UTC string
/// (`YYYYMMDDTHHMMSSZ`). For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(0)};
/// assert(sourcemeta::core::to_iso8601_basic(point) == "19700101T000000Z");
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto to_iso8601_basic(const std::chrono::system_clock::time_point time)
    -> std::string;

/// @ingroup time
/// Parse an ISO 8601 basic format UTC string (`YYYYMMDDTHHMMSSZ`) into a time
/// point. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <cassert>
///
/// const auto point{sourcemeta::core::from_iso8601_basic("19700101T000000Z")};
/// assert(point.has_value());
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto from_iso8601_basic(const std::string_view value) noexcept
    -> std::optional<std::chrono::system_clock::time_point>;

/// @ingroup time
/// Convert a POSIX timestamp, the number of seconds since the Unix epoch
/// ignoring leap seconds and possibly fractional, into a time point, returning
/// no value when the timestamp is not representable. Fractional seconds finer
/// than the time point's tick resolution are truncated towards zero. For
/// example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <chrono>
/// #include <cassert>
///
/// const auto point{
///     sourcemeta::core::from_unix_timestamp(std::chrono::duration<double>{0})};
/// assert(point.has_value());
/// assert(point.value() == std::chrono::system_clock::from_time_t(0));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto from_unix_timestamp(const std::chrono::duration<double> seconds) noexcept
    -> std::optional<std::chrono::system_clock::time_point>;

/// @ingroup time
/// Convert a time point into a POSIX timestamp, the number of seconds since
/// the Unix epoch ignoring leap seconds. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <chrono>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(0)};
/// assert(sourcemeta::core::to_unix_timestamp(point) ==
///   std::chrono::duration<double>{0});
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto to_unix_timestamp(
    const std::chrono::system_clock::time_point time) noexcept
    -> std::chrono::duration<double>;

/// @ingroup time
/// Move a time point back by a span of seconds, saturating at the oldest
/// instant the clock can represent instead of overflowing. A negative span is
/// treated as no span at all. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <chrono>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(100)};
/// assert(sourcemeta::core::clock_shift_backward(
///            point, std::chrono::seconds{40}) ==
///        std::chrono::system_clock::from_time_t(60));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto clock_shift_backward(const std::chrono::system_clock::time_point time,
                          const std::chrono::seconds span) noexcept
    -> std::chrono::system_clock::time_point;

/// @ingroup time
/// Move a time point forward by a span of seconds, saturating at the newest
/// instant the clock can represent instead of overflowing. A negative span is
/// treated as no span at all. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
/// #include <chrono>
/// #include <cassert>
///
/// const auto point{std::chrono::system_clock::from_time_t(100)};
/// assert(sourcemeta::core::clock_shift_forward(
///            point, std::chrono::seconds{40}) ==
///        std::chrono::system_clock::from_time_t(140));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto clock_shift_forward(const std::chrono::system_clock::time_point time,
                         const std::chrono::seconds span) noexcept
    -> std::chrono::system_clock::time_point;

/// @ingroup time
/// Check whether the given string is a valid date-time value per RFC 3339
/// Section 5.6 (Internet Date/Time Format). This implements the full
/// `date-time` production rule:
///
/// ```
/// date-time = full-date "T" full-time
/// ```
///
/// where "T" may also be lowercase "t" (per RFC 3339 §5.6 NOTE). For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_rfc3339_datetime("1985-04-12T23:20:50.52Z"));
/// assert(sourcemeta::core::is_rfc3339_datetime("1996-12-19T16:39:57-08:00"));
/// assert(sourcemeta::core::is_rfc3339_datetime("1990-12-31T23:59:60Z"));
/// assert(!sourcemeta::core::is_rfc3339_datetime("2024-01-15T14:30:00"));
/// assert(!sourcemeta::core::is_rfc3339_datetime("2024-01-15 14:30:00Z"));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto is_rfc3339_datetime(const std::string_view value) -> bool;

/// @ingroup time
/// Check whether the given string is a valid full-date value per RFC 3339
/// Section 5.6 (Internet Date/Time Format). This implements the `full-date`
/// production rule:
///
/// ```
/// full-date = date-fullyear "-" date-month "-" date-mday
/// ```
///
/// with the day-of-month and leap year restrictions from RFC 3339 §5.7 and
/// Appendix C. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_rfc3339_fulldate("2024-01-15"));
/// assert(sourcemeta::core::is_rfc3339_fulldate("2000-02-29"));
/// assert(!sourcemeta::core::is_rfc3339_fulldate("2021-02-29"));
/// assert(!sourcemeta::core::is_rfc3339_fulldate("2024-01-15T00:00:00Z"));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto is_rfc3339_fulldate(const std::string_view value) -> bool;

/// @ingroup time
/// Check whether the given string is a valid full-time value per RFC 3339
/// Section 5.6 (Internet Date/Time Format). This implements the `full-time`
/// production rule:
///
/// ```
/// full-time = partial-time time-offset
/// ```
///
/// where "Z" may also be lowercase "z" (per RFC 3339 §5.6 NOTE). When
/// `time-second` is `60` (leap second), only the UTC `23:59` alignment is
/// verified; the §5.7 calendar restriction to June 30 or December 31
/// requires date context and is therefore out of scope. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_rfc3339_fulltime("23:20:50.52Z"));
/// assert(sourcemeta::core::is_rfc3339_fulltime("16:39:57-08:00"));
/// assert(sourcemeta::core::is_rfc3339_fulltime("23:59:60Z"));
/// assert(!sourcemeta::core::is_rfc3339_fulltime("14:30:00"));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto is_rfc3339_fulltime(const std::string_view value) -> bool;

/// @ingroup time
/// Check whether the given string is a valid partial-time value per RFC 3339
/// Section 5.6 (Internet Date/Time Format), excluding the optional
/// fractional seconds component. This implements the `partial-time`
/// production rule without `[time-secfrac]`:
///
/// ```
/// partial-time = time-hour ":" time-minute ":" time-second
/// ```
///
/// This matches the JSON Schema Draft 3 `time` format (`hh:mm:ss`). For
/// example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_rfc3339_partialtime_no_secfrac("08:30:06"));
/// assert(sourcemeta::core::is_rfc3339_partialtime_no_secfrac("23:59:60"));
/// assert(!sourcemeta::core::is_rfc3339_partialtime_no_secfrac("08:30:06.5"));
/// assert(!sourcemeta::core::is_rfc3339_partialtime_no_secfrac("08:30:06Z"));
/// assert(!sourcemeta::core::is_rfc3339_partialtime_no_secfrac("8:30 AM"));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto is_rfc3339_partialtime_no_secfrac(const std::string_view value) -> bool;

/// @ingroup time
/// Check whether the given string is a valid duration value per RFC 3339
/// Appendix A (ISO 8601 Collected ABNF). This implements the `duration`
/// production rule:
///
/// ```
/// duration = "P" (dur-date / dur-time / dur-week)
/// ```
///
/// where `dur-week` is mutually exclusive with the date and time components.
/// Only ASCII digits and uppercase unit letters are accepted; fractional
/// values are not permitted by the RFC 3339 ABNF. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_rfc3339_duration("P4DT12H30M5S"));
/// assert(sourcemeta::core::is_rfc3339_duration("P1Y2M3D"));
/// assert(sourcemeta::core::is_rfc3339_duration("P2W"));
/// assert(!sourcemeta::core::is_rfc3339_duration("PT1D"));
/// ```
SOURCEMETA_CORE_TIME_EXPORT
auto is_rfc3339_duration(const std::string_view value) -> bool;

/// @ingroup time
/// Check whether the given year is a leap year per the Gregorian calendar
/// (RFC 3339 Appendix C). For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::is_leap_year(2020));
/// assert(sourcemeta::core::is_leap_year(2000));
/// assert(!sourcemeta::core::is_leap_year(1900));
/// assert(!sourcemeta::core::is_leap_year(2021));
/// ```
constexpr auto is_leap_year(const std::uint16_t year) -> bool {
  return (year % 4 == 0) && (year % 100 != 0 || year % 400 == 0);
}

/// @ingroup time
/// Compute the maximum day-of-month for the given month and year per the
/// Gregorian calendar. The month must be in the range 1-12. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <cassert>
///
/// assert(sourcemeta::core::max_day_in_month(1, 2024) == 31);
/// assert(sourcemeta::core::max_day_in_month(2, 2020) == 29);
/// assert(sourcemeta::core::max_day_in_month(2, 2021) == 28);
/// assert(sourcemeta::core::max_day_in_month(4, 2024) == 30);
/// ```
constexpr auto max_day_in_month(const std::uint8_t month,
                                const std::uint16_t year) -> std::uint8_t {
  assert(month >= 1 && month <= 12);
  constexpr std::array<std::uint8_t, 13> DAYS{
      {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}};
  if (month == 2 && is_leap_year(year)) {
    return 29;
  }
  return DAYS[month];
}

/// @ingroup time
/// Check whether the system clock can represent a given UTC instant, stated as
/// a calendar date and a count of seconds into that date. The range of the
/// clock is a property of the standard library in use, narrow enough to exclude
/// a four digit year at either end where the clock counts in nanoseconds and
/// wide enough to hold every one of them where it counts in something coarser,
/// so a caller that cares which instants exist has to ask rather than assume.
/// The bounds are the clock's own, rounded inwards, so an instant this admits
/// survives conversion to the resolution the clock counts in. For example:
///
/// ```cpp
/// #include <sourcemeta/core/time.h>
///
/// #include <chrono>
/// #include <cassert>
///
/// assert(sourcemeta::core::clock_holds(
///     std::chrono::year{1970} / std::chrono::January / 1,
///     std::chrono::seconds{0}));
/// ```
constexpr auto clock_holds(const std::chrono::year_month_day date,
                           const std::chrono::seconds time_of_day) -> bool {
  // Every term is widened to seconds before any of them are added. A day count
  // and an hour count share a representation as narrow as the narrower of the
  // two, which is 32 bits wide on some implementations, and a far future
  // instant overflows it at minute precision before the bounds below are
  // tested, turning into a past instant that those bounds then admit
  const auto since_epoch{
      std::chrono::seconds{std::chrono::sys_days{date}.time_since_epoch()} +
      time_of_day};
  using TimePoint = std::chrono::system_clock::time_point;
  // The bounds round inwards so a value cast to the finer duration of the clock
  // stays within range
  constexpr auto MINIMUM{std::chrono::ceil<std::chrono::seconds>(
      TimePoint::min().time_since_epoch())};
  constexpr auto MAXIMUM{std::chrono::floor<std::chrono::seconds>(
      TimePoint::max().time_since_epoch())};
  return since_epoch >= MINIMUM && since_epoch <= MAXIMUM;
}

} // namespace sourcemeta::core

#endif
