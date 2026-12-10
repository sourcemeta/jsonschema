#ifndef SOURCEMETA_CORE_TEST_H_
#define SOURCEMETA_CORE_TEST_H_

#ifndef SOURCEMETA_CORE_TEST_EXPORT
#include <sourcemeta/core/test_export.h>
#endif

#include <sourcemeta/core/numeric_util.h>

#include <array>           // std::to_array
#include <atomic>          // std::atomic, std::memory_order_relaxed
#include <concepts>        // std::convertible_to
#include <cstddef>         // std::size_t
#include <functional>      // std::function
#include <ostream>         // std::ostream
#include <source_location> // std::source_location
#include <sstream>         // std::ostringstream
#include <string>          // std::string
#include <string_view>     // std::string_view
#include <type_traits>     // std::is_integral_v, std::is_same_v,
                           // std::remove_cv_t, std::is_convertible_v,
                           // std::is_pointer_v, std::remove_cvref_t
#include <utility>         // std::cmp_equal, std::cmp_not_equal, std::cmp_less,
                           // std::cmp_greater, std::cmp_less_equal,
                           // std::cmp_greater_equal

/// @defgroup test Test
/// @brief A minimal unit testing framework
///
/// This functionality is included as follows:
///
/// ```cpp
/// #include <sourcemeta/core/test.h>
/// ```

namespace sourcemeta::core {

// Exporting symbols that depends on the standard C++ library is considered
// safe.
// https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-2-c4275?view=msvc-170&redirectedfrom=MSDN
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4251 4275)
#endif

/// @ingroup test
///
/// Thrown to abort the current test on the first failed assertion. It does
/// not derive from the standard exception hierarchy so that a broad catch block
/// in a test does not accidentally swallow it.
struct SOURCEMETA_CORE_TEST_EXPORT TestAbortError {
  /// The message describing the failed assertion.
  std::string message;
};

/// @ingroup test
///
/// Register a test by name with a callable body. Returns a dummy value so it
/// can be used to initialise a namespace-scope variable.
SOURCEMETA_CORE_TEST_EXPORT
auto test_register(std::string_view suite, std::string_view name,
                   std::string_view file, int line, std::function<void()> body)
    -> int;

/// @ingroup test
///
/// Register a test case whose suite and source location are taken from the call
/// site. Intended for suites that discover their cases at runtime.
SOURCEMETA_CORE_TEST_EXPORT
auto test_register(
    std::string_view name, std::function<void()> body,
    std::source_location location = std::source_location::current()) -> int;

/// @ingroup test
///
/// Print a failure at the given location and abort the current test.
[[noreturn]] SOURCEMETA_CORE_TEST_EXPORT auto
test_report_failure(std::string_view file, int line, std::string_view message)
    -> void;

/// @ingroup test
///
/// Derive a suite name from a source file path by taking its stem and stripping
/// a trailing `_test` suffix.
SOURCEMETA_CORE_TEST_EXPORT
auto test_suite_from_path(std::string_view path) -> std::string;

/// @ingroup test
///
/// Run every registered test, optionally filtered, and return a process exit
/// code.
SOURCEMETA_CORE_TEST_EXPORT
auto test_run(int argc, char **argv) -> int;

/// @ingroup test
///
/// The requirements a type must meet to stand as one case of a table, where
/// the name is what the case is reported and filtered by.
template <typename Type>
concept test_table_case = requires(const Type &instance) {
  { instance.name } -> std::convertible_to<std::string_view>;
};

/// @ingroup test
///
/// Register every case of a table against a single recipe, so that a suite
/// whose cases differ only in their data states the cases as data and the
/// steps that exercise them once. Every case is reported under the given
/// group, so that the tables of one suite name their cases independently.
/// Returns a dummy value so it can be used to initialise a namespace-scope
/// variable.
///
/// @see TEST_TABLE
template <typename Cases, test_table_case Case>
auto test_register_table(std::string_view suite, std::string_view group,
                         std::string_view file, int line, const Cases &cases,
                         void (*recipe)(const Case &)) -> int {
  // Each case is copied into its closure rather than referred to, so that the
  // table itself need not outlive registration
  for (const auto &test_case : cases) {
    std::string name{group};
    name += '.';
    name += std::string_view{test_case.name};
    test_register(suite, name, file, line,
                  [test_case, recipe] -> void { recipe(test_case); });
  }

  return 0;
}

template <typename Type>
concept test_comparable_integer =
    std::is_integral_v<Type> && !std::is_same_v<std::remove_cv_t<Type>, bool> &&
    !std::is_same_v<std::remove_cv_t<Type>, char> &&
    !std::is_same_v<std::remove_cv_t<Type>, wchar_t> &&
    !std::is_same_v<std::remove_cv_t<Type>, char8_t> &&
    !std::is_same_v<std::remove_cv_t<Type>, char16_t> &&
    !std::is_same_v<std::remove_cv_t<Type>, char32_t>;

template <typename Left, typename Right>
auto test_compare_equal(const Left &left, const Right &right) -> bool {
  if constexpr (test_comparable_integer<Left> &&
                test_comparable_integer<Right>) {
    return std::cmp_equal(left, right);
  } else {
    // Character types reach this branch, and comparing whatever the caller
    // passed is the whole point of the helper
    // NOLINTNEXTLINE(bugprone-signed-char-misuse)
    return left == right;
  }
}

template <typename Left, typename Right>
auto test_compare_not_equal(const Left &left, const Right &right) -> bool {
  if constexpr (test_comparable_integer<Left> &&
                test_comparable_integer<Right>) {
    return std::cmp_not_equal(left, right);
  } else {
    return left != right;
  }
}

template <typename Left, typename Right>
auto test_compare_less(const Left &left, const Right &right) -> bool {
  if constexpr (test_comparable_integer<Left> &&
                test_comparable_integer<Right>) {
    return std::cmp_less(left, right);
  } else {
    return left < right;
  }
}

template <typename Left, typename Right>
auto test_compare_greater(const Left &left, const Right &right) -> bool {
  if constexpr (test_comparable_integer<Left> &&
                test_comparable_integer<Right>) {
    return std::cmp_greater(left, right);
  } else {
    return left > right;
  }
}

template <typename Left, typename Right>
auto test_compare_less_equal(const Left &left, const Right &right) -> bool {
  if constexpr (test_comparable_integer<Left> &&
                test_comparable_integer<Right>) {
    return std::cmp_less_equal(left, right);
  } else {
    return left <= right;
  }
}

template <typename Left, typename Right>
auto test_compare_greater_equal(const Left &left, const Right &right) -> bool {
  if constexpr (test_comparable_integer<Left> &&
                test_comparable_integer<Right>) {
    return std::cmp_greater_equal(left, right);
  } else {
    return left >= right;
  }
}

template <typename Type>
concept test_streamable =
    requires(std::ostream &stream, const Type &value) { stream << value; };

// A pointer is not taken as text, as it may be null and as comparing two of
// them compares addresses rather than the characters they point to
template <typename Type>
concept test_diffable_string =
    test_streamable<Type> && !std::is_pointer_v<std::remove_cvref_t<Type>> &&
    std::is_convertible_v<const Type &, std::string_view>;

template <typename Type> auto test_stringify(const Type &value) -> std::string {
  if constexpr (test_streamable<Type>) {
    std::ostringstream stream;
    stream << value;
    return stream.str();
  } else {
    return "<unprintable>";
  }
}

/// @ingroup test
///
/// Render the differences between two strings in the unified format, or nothing
/// if showing both values as they are is just as informative.
SOURCEMETA_CORE_TEST_EXPORT
auto test_stringify_difference(std::string_view actual,
                               std::string_view expected) -> std::string;

template <typename Left, typename Right>
auto test_describe_mismatch(std::string_view expression, const Left &left,
                            const Right &right) -> std::string {
  if constexpr (test_diffable_string<Left> && test_diffable_string<Right>) {
    const auto difference{test_stringify_difference(left, right)};
    if (!difference.empty()) {
      return std::string{"expected "} + std::string{expression} + "\n" +
             difference;
    }
  }

  return std::string{"expected "} + std::string{expression} +
         "\n  actual:   " + test_stringify(left) +
         "\n  expected: " + test_stringify(right);
}

inline auto test_c_string_equal(const char *const left, const char *const right)
    -> bool {
  // A null pointer is not a valid string to view, so compare pointers directly
  if (left == nullptr || right == nullptr) {
    return left == right;
  }

  return std::string_view{left} == std::string_view{right};
}

inline auto test_c_string_label(const char *const value) -> std::string_view {
  return value == nullptr ? std::string_view{"(null)"}
                          : std::string_view{value};
}

// References, rather than values, so that the operands bind without copying and
// without rejecting comparisons of non-copyable types. This aggregate only ever
// lives for the duration of a single comparison call, so the usual hazards of
// reference members do not apply here.
/// A pair of operands captured by reference for one comparison.
template <typename Left, typename Right> struct TestOperands {
  /// The left-hand operand.
  const Left &left;
  /// The right-hand operand.
  const Right &right;
};

// A tally rather than a flag, as every assertion pays for this and an
// increment is the cheapest thing that can be observed from the outside. The
// runner reads it either side of a test body to tell a test that checked
// nothing from one that did, and nothing else is meant to look at it.
//
// Tests do check things on threads they spawn, so the increments have to be
// atomic. They are unordered with respect to each other, as nothing reads the
// tally while a body runs: joining the threads a test started is what makes
// their counts visible to the read that follows the body. Only the counting is
// safe there, as a failure throws, and an exception that escapes a spawned
// thread ends the process rather than the test
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
SOURCEMETA_CORE_TEST_EXPORT extern std::atomic<std::size_t> test_assertions;

// Collecting both operands through a single braced initializer keeps their
// temporaries alive for the whole comparison and pins their evaluation to
// left-to-right order. Binding each operand to its own reference inside the
// macro guarantees neither
template <typename Left, typename Right, typename Comparator>
auto test_expect_comparison(std::string_view file, int line,
                            std::string_view expression,
                            const TestOperands<Left, Right> &operands,
                            Comparator comparator) -> void {
  test_assertions.fetch_add(1, std::memory_order_relaxed);
  if (!comparator(operands.left, operands.right)) {
    test_report_failure(
        file, line,
        test_describe_mismatch(expression, operands.left, operands.right));
  }
}

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace sourcemeta::core

// The registration symbol is a namespace-scope object whose initializer runs
// the registry call, which no static initialization check can prove
// non-throwing
// NOLINTBEGIN(cert-err58-cpp,bugprone-throwing-static-initialization)
#define SOURCEMETA_CORE_TEST_REGISTER(name)                                    \
  static auto sourcemeta_test_body_##name() -> void;                           \
  [[maybe_unused]] static const int sourcemeta_test_registration_##name =      \
      ::sourcemeta::core::test_register(                                       \
          ::sourcemeta::core::test_suite_from_path(__FILE__), #name, __FILE__, \
          __LINE__, &sourcemeta_test_body_##name);                             \
  static auto sourcemeta_test_body_##name() -> void

#define TEST(name) SOURCEMETA_CORE_TEST_REGISTER(name)

// The fixture name is used as a base class and in token pasting, neither of
// which can be parenthesized. The registration symbol is keyed on the test name
// alone so that reusing a name within a file is a redefinition error, matching
// the behavior of a plain test.
// NOLINTBEGIN(bugprone-macro-parentheses)
#define SOURCEMETA_CORE_TEST_REGISTER_FIXTURE(fixture, name)                   \
  namespace {                                                                  \
  struct sourcemeta_test_fixture_##fixture##_##name final : public fixture {   \
    auto sourcemeta_test_body() -> void;                                       \
  };                                                                           \
  }                                                                            \
  [[maybe_unused]] static const int sourcemeta_test_registration_##name =      \
      ::sourcemeta::core::test_register(                                       \
          ::sourcemeta::core::test_suite_from_path(__FILE__), #name, __FILE__, \
          __LINE__, [] {                                                       \
            sourcemeta_test_fixture_##fixture##_##name instance;               \
            instance.sourcemeta_test_body();                                   \
          });                                                                  \
  auto sourcemeta_test_fixture_##fixture##_##name::sourcemeta_test_body()      \
      -> void
// NOLINTEND(bugprone-macro-parentheses)

#define TEST_F(fixture, name)                                                  \
  SOURCEMETA_CORE_TEST_REGISTER_FIXTURE(fixture, name)

// The cases are taken as the trailing arguments and built here, so that a
// table is written at the one place that consumes it and cannot be assembled
// out of line. The case type names the table: it keys the generated symbols,
// so a file may hold as many tables as it has case types but states each of
// them once, and it prefixes the cases, so the tables of a file name their
// cases independently of each other. Individual tests may still stand
// alongside a table, for the cases that a uniform recipe cannot express
// NOLINTBEGIN(bugprone-macro-parentheses)
#define SOURCEMETA_CORE_TEST_REGISTER_TABLE(type, ...)                         \
  static auto sourcemeta_test_table_recipe_##type(const type &test_case)       \
      -> void;                                                                 \
  static constexpr auto sourcemeta_test_table_cases_##type{                    \
      ::std::to_array<type>({__VA_ARGS__})};                                   \
  [[maybe_unused]] static const int                                            \
      sourcemeta_test_table_registration_##type =                              \
          ::sourcemeta::core::test_register_table(                             \
              ::sourcemeta::core::test_suite_from_path(__FILE__), #type,       \
              __FILE__, __LINE__, sourcemeta_test_table_cases_##type,          \
              &sourcemeta_test_table_recipe_##type);                           \
  static auto sourcemeta_test_table_recipe_##type(const type &test_case) -> void
// NOLINTEND(bugprone-macro-parentheses)

#define TEST_TABLE(type, ...)                                                  \
  SOURCEMETA_CORE_TEST_REGISTER_TABLE(type, __VA_ARGS__)
// NOLINTEND(cert-err58-cpp,bugprone-throwing-static-initialization)

#define SOURCEMETA_CORE_TEST_COMPARE(actual, expected, comparator, operation)  \
  ::sourcemeta::core::test_expect_comparison(                                  \
      __FILE__, __LINE__, #actual " " operation " " #expected,                 \
      ::sourcemeta::core::TestOperands{(actual), (expected)},                  \
      [](const auto &sourcemeta_test_left,                                     \
         const auto &sourcemeta_test_right) {                                  \
        return ::sourcemeta::core::comparator(sourcemeta_test_left,            \
                                              sourcemeta_test_right);          \
      })

#define EXPECT_EQ(actual, expected)                                            \
  SOURCEMETA_CORE_TEST_COMPARE(actual, expected, test_compare_equal, "==")
#define EXPECT_NE(actual, expected)                                            \
  SOURCEMETA_CORE_TEST_COMPARE(actual, expected, test_compare_not_equal, "!=")
#define EXPECT_LT(actual, expected)                                            \
  SOURCEMETA_CORE_TEST_COMPARE(actual, expected, test_compare_less, "<")
#define EXPECT_GT(actual, expected)                                            \
  SOURCEMETA_CORE_TEST_COMPARE(actual, expected, test_compare_greater, ">")
#define EXPECT_LE(actual, expected)                                            \
  SOURCEMETA_CORE_TEST_COMPARE(actual, expected, test_compare_less_equal, "<=")
#define EXPECT_GE(actual, expected)                                            \
  SOURCEMETA_CORE_TEST_COMPARE(actual, expected, test_compare_greater_equal,   \
                               ">=")

// The assertion macros wrap their body in a loop so that they expand into a
// single statement that still requires a trailing semicolon at the call site
// NOLINTBEGIN(cppcoreguidelines-avoid-do-while)
#define SOURCEMETA_CORE_TEST_COMPARE_FLOATING(actual, expected, type)          \
  do {                                                                         \
    ::sourcemeta::core::test_assertions.fetch_add(1,                           \
                                                  std::memory_order_relaxed);  \
    const type sourcemeta_test_actual{static_cast<type>(actual)};              \
    const type sourcemeta_test_expected{static_cast<type>(expected)};          \
    if (!::sourcemeta::core::real_equal(sourcemeta_test_actual,                \
                                        sourcemeta_test_expected)) {           \
      ::sourcemeta::core::test_report_failure(                                 \
          __FILE__, __LINE__,                                                  \
          ::sourcemeta::core::test_describe_mismatch(                          \
              #actual " ~= " #expected, sourcemeta_test_actual,                \
              sourcemeta_test_expected));                                      \
    }                                                                          \
  } while (false)

#define EXPECT_DOUBLE_EQ(actual, expected)                                     \
  SOURCEMETA_CORE_TEST_COMPARE_FLOATING(actual, expected, double)
#define EXPECT_FLOAT_EQ(actual, expected)                                      \
  SOURCEMETA_CORE_TEST_COMPARE_FLOATING(actual, expected, float)

#define EXPECT_STREQ(actual, expected)                                         \
  do {                                                                         \
    ::sourcemeta::core::test_assertions.fetch_add(1,                           \
                                                  std::memory_order_relaxed);  \
    const char *const sourcemeta_test_actual{(actual)};                        \
    const char *const sourcemeta_test_expected{(expected)};                    \
    if (!::sourcemeta::core::test_c_string_equal(sourcemeta_test_actual,       \
                                                 sourcemeta_test_expected)) {  \
      ::sourcemeta::core::test_report_failure(                                 \
          __FILE__, __LINE__,                                                  \
          ::sourcemeta::core::test_describe_mismatch(                          \
              #actual " == " #expected,                                        \
              ::sourcemeta::core::test_c_string_label(sourcemeta_test_actual), \
              ::sourcemeta::core::test_c_string_label(                         \
                  sourcemeta_test_expected)));                                 \
    }                                                                          \
  } while (false)

#define EXPECT_TRUE(condition)                                                 \
  do {                                                                         \
    ::sourcemeta::core::test_assertions.fetch_add(1,                           \
                                                  std::memory_order_relaxed);  \
    if (!(condition)) {                                                        \
      ::sourcemeta::core::test_report_failure(__FILE__, __LINE__,              \
                                              "expected true: " #condition);   \
    }                                                                          \
  } while (false)

#define EXPECT_FALSE(condition)                                                \
  do {                                                                         \
    ::sourcemeta::core::test_assertions.fetch_add(1,                           \
                                                  std::memory_order_relaxed);  \
    if ((condition)) {                                                         \
      ::sourcemeta::core::test_report_failure(__FILE__, __LINE__,              \
                                              "expected false: " #condition);  \
    }                                                                          \
  } while (false)

// The message is named rather than left out, so that a test states the failure
// it expects instead of accepting any failure of that type. An exception of
// another type is left to escape, so that the runner describes it rather than
// this reporting a mismatch it cannot word as well, which also keeps the abort
// raised by a nested assertion from being read as the operand throwing
#define EXPECT_THROW(expression, type, message)                                \
  do {                                                                         \
    ::sourcemeta::core::test_assertions.fetch_add(1,                           \
                                                  std::memory_order_relaxed);  \
    bool sourcemeta_test_threw{false};                                         \
    try {                                                                      \
      [&]() -> decltype(expression) { return (expression); }();                \
    } catch (const type &sourcemeta_test_raised) {                             \
      sourcemeta_test_threw = true;                                            \
      const char *const sourcemeta_test_actual{sourcemeta_test_raised.what()}; \
      const char *const sourcemeta_test_expected{(message)};                   \
      if (!::sourcemeta::core::test_c_string_equal(                            \
              sourcemeta_test_actual, sourcemeta_test_expected)) {             \
        ::sourcemeta::core::test_report_failure(                               \
            __FILE__, __LINE__,                                                \
            ::sourcemeta::core::test_describe_mismatch(                        \
                "the message of " #type " from: " #expression,                 \
                ::sourcemeta::core::test_c_string_label(                       \
                    sourcemeta_test_actual),                                   \
                ::sourcemeta::core::test_c_string_label(                       \
                    sourcemeta_test_expected)));                               \
      }                                                                        \
    }                                                                          \
    if (!sourcemeta_test_threw) {                                              \
      ::sourcemeta::core::test_report_failure(                                 \
          __FILE__, __LINE__, "expected " #type " from: " #expression);        \
    }                                                                          \
  } while (false)

// NOLINTEND(cppcoreguidelines-avoid-do-while)

// This is not counted as an assertion on purpose. Reaching it always fails
// the test, and a test that never reaches it never checked anything
#define FAIL()                                                                 \
  ::sourcemeta::core::test_report_failure(__FILE__, __LINE__,                  \
                                          "explicit failure")

#endif
