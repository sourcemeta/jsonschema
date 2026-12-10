#include <sourcemeta/blaze/alterschema.h>
#include <sourcemeta/blaze/alterschema_error.h>
#include <sourcemeta/blaze/compiler.h>
#include <sourcemeta/blaze/evaluator.h>
#include <sourcemeta/blaze/output.h>
#include <sourcemeta/core/jsonschema.h>
#include <sourcemeta/core/regex.h>

#include <cassert>     // assert
#include <functional>  // std::ref
#include <sstream>     // std::ostringstream
#include <string>      // std::string
#include <string_view> // std::string_view
#include <utility>     // std::move

namespace sourcemeta::blaze {

static constexpr std::string_view NAME_PATTERN{"^[a-z0-9_/]+$"};

static auto validate_name(const std::string_view name) -> void {
  static const auto PATTERN{sourcemeta::core::to_regex(NAME_PATTERN)};
  assert(PATTERN.has_value());
  if (name.empty()) [[unlikely]] {
    throw SchemaRuleInvalidNameError(name,
                                     "The schema rule name must not be empty");
  }

  const auto match{sourcemeta::core::matches(PATTERN.value(), name)};
  if (match == sourcemeta::core::RegexMatchResult::Exhausted) [[unlikely]] {
    throw SchemaRegexExhaustedError(NAME_PATTERN);
  }

  if (match != sourcemeta::core::RegexMatchResult::Match) [[unlikely]] {
    throw SchemaRuleInvalidNamePatternError(name, NAME_PATTERN);
  }
}

static auto extract_description(const sourcemeta::core::JSON &schema)
    -> std::string {
  if (!schema.defines("description")) {
    return "";
  }

  if (schema.at("description").is_string()) {
    return schema.at("description").to_string();
  }

  std::ostringstream result;
  sourcemeta::core::stringify(schema.at("description"), result);
  return std::move(result).str();
}

static auto extract_title(const sourcemeta::core::JSON &schema) -> std::string {
  if (!schema.defines("title")) [[unlikely]] {
    throw SchemaRuleMissingNameError{};
  }

  if (!schema.at("title").is_string()) [[unlikely]] {
    std::ostringstream result;
    sourcemeta::core::stringify(schema.at("title"), result);
    throw SchemaRuleInvalidNameError(std::move(result).str(),
                                     "The schema rule title is not a string");
  }

  auto title{schema.at("title").to_string()};
  validate_name(title);
  return title;
}

SchemaRule::SchemaRule(const sourcemeta::core::JSON &schema,
                       const sourcemeta::core::SchemaWalker &walker,
                       const sourcemeta::core::SchemaResolver &resolver,
                       const Compiler &compiler,
                       const std::string_view default_dialect,
                       const std::optional<Tweaks> &tweaks, const Scope scope)
    : SchemaTransformRule{extract_title(schema), extract_description(schema)},
      template_{compile(schema, walker, resolver, compiler, Mode::Exhaustive,
                        default_dialect, "", "", tweaks)},
      scope_{scope} {
}

auto SchemaRule::condition(
    const sourcemeta::core::JSON &schema, const sourcemeta::core::JSON &,
    const sourcemeta::core::SchemaVocabularies &,
    const sourcemeta::core::SchemaFrame &,
    const sourcemeta::core::SchemaFrame::Location &location,
    const sourcemeta::core::SchemaWalker &,
    const sourcemeta::core::SchemaResolver &) const
    -> SchemaTransformRule::Result {
  if (this->scope_ == Scope::TopLevel && location.parent.has_value()) {
    return false;
  }

  SimpleOutput output{this->template_, schema};
  Evaluator evaluator;
  const auto result{
      evaluator.validate(this->template_, schema, std::ref(output))};
  if (result) {
    return false;
  }

  if (output.cbegin() != output.cend()) {
    if (output.cbegin()->instance_location.empty()) {
      return {{}, std::string{output.cbegin()->message}};
    }

    return {{sourcemeta::core::to_pointer(output.cbegin()->instance_location)},
            std::string{output.cbegin()->message}};
  }
  return true;
}

} // namespace sourcemeta::blaze
