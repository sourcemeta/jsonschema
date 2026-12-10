#ifndef SOURCEMETA_BLAZE_EVALUATOR_ERROR_H
#define SOURCEMETA_BLAZE_EVALUATOR_ERROR_H

#ifndef SOURCEMETA_BLAZE_EVALUATOR_EXPORT
#include <sourcemeta/blaze/evaluator_export.h>
#endif

#include <exception>   // std::exception
#include <string>      // std::string
#include <string_view> // std::string_view

namespace sourcemeta::blaze {

// Exporting symbols that depends on the standard C++ library is considered
// safe.
// https://learn.microsoft.com/en-us/cpp/error-messages/compiler-warnings/compiler-warning-level-2-c4275?view=msvc-170&redirectedfrom=MSDN
#if defined(_MSC_VER)
#pragma warning(disable : 4251 4275)
#endif

/// @ingroup evaluator
/// An error that represents a schema evaluation error event
class SOURCEMETA_BLAZE_EVALUATOR_EXPORT EvaluationError
    : public std::exception {
public:
  EvaluationError(const char *message) : message_{message} {
  }

  EvaluationError(std::string message) = delete;
  EvaluationError(std::string &&message) = delete;
  EvaluationError(std::string_view message) = delete;

  [[nodiscard]] auto what() const noexcept -> const char * override {
    return this->message_;
  }

private:
  const char *message_;
};

/// @ingroup evaluator
/// An error that represents a regular expression that ran out of a matching
/// resource before reaching a verdict
class SOURCEMETA_BLAZE_EVALUATOR_EXPORT EvaluationRegexExhaustedError
    : public EvaluationError {
public:
  EvaluationRegexExhaustedError(const std::string_view regex)
      : EvaluationError{"The regular expression exhausted a matching "
                        "resource without reaching a verdict"},
        regex_{regex} {
  }

  /// The regular expression that ran out of a matching resource
  [[nodiscard]] auto regex() const noexcept -> const std::string & {
    return this->regex_;
  }

private:
  std::string regex_;
};

#if defined(_MSC_VER)
#pragma warning(default : 4251 4275)
#endif

} // namespace sourcemeta::blaze

#endif
