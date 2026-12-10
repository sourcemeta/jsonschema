#ifndef SOURCEMETA_JSONSCHEMA_CLI_ERROR_H_
#define SOURCEMETA_JSONSCHEMA_CLI_ERROR_H_

#include <sourcemeta/blaze/alterschema.h>
#include <sourcemeta/blaze/codegen.h>
#include <sourcemeta/blaze/configuration.h>
#include <sourcemeta/blaze/evaluator.h>
#include <sourcemeta/blaze/test.h>
#include <sourcemeta/core/error.h>
#include <sourcemeta/core/gzip.h>
#include <sourcemeta/core/http.h>
#include <sourcemeta/core/io.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonld.h>
#include <sourcemeta/core/jsonpointer.h>
#include <sourcemeta/core/jsonschema.h>
#include <sourcemeta/core/openapi.h>
#include <sourcemeta/core/options.h>
#include <sourcemeta/core/yaml.h>

#include "exit_code.h"

#include <chrono>           // std::chrono::milliseconds
#include <concepts>         // std::same_as, std::convertible_to
#include <cstddef>          // std::size_t
#include <cstdint>          // std::uint64_t
#include <exception>        // std::exception_ptr, std::rethrow_exception
#include <filesystem>       // std::filesystem
#include <functional>       // std::function
#include <initializer_list> // std::initializer_list
#include <iostream>         // std::cout, std::cerr
#include <optional>         // std::optional
#include <stdexcept>        // std::runtime_error
#include <string>           // std::string
#include <string_view>      // std::string_view
#include <type_traits>      // std::is_base_of_v, std::is_same_v
#include <utility>          // std::forward, std::move
#include <vector>           // std::vector

namespace sourcemeta::jsonschema {

// An error raised while reading a file other than the one a command is
// working on, which is what resolution does whenever something names a schema
// the user supplied separately. It derives from nothing the commands catch, so
// the handlers that decorate a bare error with the file being worked on cannot
// reach it, and what it carries goes on naming the file it came from. Unwrapped
// by `try_catch`, where reporting happens
class ForeignFileError : public sourcemeta::core::Error {
public:
  explicit ForeignFileError(const std::exception_ptr &error)
      : sourcemeta::core::Error{sourcemeta::core::StaticString{
            "An error occurred while reading another file"}},
        error_{error} {
  }

  [[nodiscard]] auto error() const noexcept -> const std::exception_ptr & {
    return this->error_;
  }

private:
  std::exception_ptr error_;
};

template <typename T> class PositionError : public T {
public:
  template <typename... Args>
  PositionError(const std::uint64_t line, const std::uint64_t column,
                Args &&...args)
      : T{std::forward<Args>(args)...}, line_{line}, column_{column} {
  }

  [[nodiscard]] auto line() const noexcept -> std::uint64_t {
    return this->line_;
  }

  [[nodiscard]] auto column() const noexcept -> std::uint64_t {
    return this->column_;
  }

private:
  std::uint64_t line_;
  std::uint64_t column_;
};

// Which document of a multi-document input an error came from. The libraries we
// build on read one document at a time and have no notion of a dataset, so an
// error that travels up from them is decorated here, where the enumeration
// happens, rather than carrying the number itself
template <typename T> class EntryError : public T {
public:
  EntryError(const std::size_t entry, T error)
      : T{std::move(error)}, entry_{entry} {
  }

  [[nodiscard]] auto entry() const noexcept -> std::size_t {
    return this->entry_;
  }

private:
  std::size_t entry_;
};

// Where a document came from, for one that resolution fetched from somewhere
// that is not a place on disk. A file path is what an error names when there
// is a file to name, and spelling such a URL as one would hand the reader an
// absolute path that nothing holds, so the URL is carried as itself instead
template <typename T> class URLError : public T {
public:
  URLError(std::string url, T error)
      : T{std::move(error)}, url_{std::move(url)} {
  }

  [[nodiscard]] auto url() const noexcept -> std::string_view {
    return this->url_;
  }

private:
  std::string url_;
};

class SchemaIdentifierConflictError : public sourcemeta::core::Error {
public:
  SchemaIdentifierConflictError(std::string identifier,
                                sourcemeta::core::Pointer location,
                                std::filesystem::path other_path,
                                sourcemeta::core::Pointer other)
      : sourcemeta::core::Error{"Conflicting schemas for the same identifier"},
        identifier_{std::move(identifier)}, location_{std::move(location)},
        other_path_{std::move(other_path)}, other_{std::move(other)} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto other_path() const noexcept
      -> const std::filesystem::path & {
    return this->other_path_;
  }

  [[nodiscard]] auto other() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->other_;
  }

private:
  std::string identifier_;
  sourcemeta::core::Pointer location_;
  std::filesystem::path other_path_;
  sourcemeta::core::Pointer other_;
};

// An identifier that an imported schema merely embeds is reachable from within
// that schema and from nowhere else, so naming it from the outside finds
// nothing even though the file holding it was imported. Saying that outright
// beats the generic diagnostic, which would advise importing what is already
// imported
class SchemaEmbeddedResourceError : public sourcemeta::core::Error {
public:
  SchemaEmbeddedResourceError(std::string identifier,
                              sourcemeta::core::Pointer location)
      : sourcemeta::core::Error{
            "This identifier is embedded in an imported schema, "
            "so only that schema can reach it"},
        identifier_{std::move(identifier)}, location_{std::move(location)} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

private:
  std::string identifier_;
  sourcemeta::core::Pointer location_;
};

// The counterpart for a description, whose Schema Objects declare their
// identifiers within it in just the same way
class OpenAPIEmbeddedResourceError : public sourcemeta::core::Error {
public:
  OpenAPIEmbeddedResourceError(std::string identifier,
                               sourcemeta::core::Pointer location)
      : sourcemeta::core::Error{
            "This identifier is declared by a Schema Object of "
            "an imported OpenAPI description, so only that "
            "description can reach it"},
        identifier_{std::move(identifier)}, location_{std::move(location)} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

private:
  std::string identifier_;
  sourcemeta::core::Pointer location_;
};

class OpenAPIIdentifierConflictError : public sourcemeta::core::Error {
public:
  OpenAPIIdentifierConflictError(std::string identifier,
                                 std::filesystem::path other_path)
      : sourcemeta::core::Error{"Conflicting OpenAPI descriptions for the same "
                                "identifier"},
        identifier_{std::move(identifier)}, other_path_{std::move(other_path)} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

  [[nodiscard]] auto other_path() const noexcept
      -> const std::filesystem::path & {
    return this->other_path_;
  }

private:
  std::string identifier_;
  std::filesystem::path other_path_;
};

class PositionalArgumentError : public sourcemeta::core::Error {
public:
  PositionalArgumentError(const sourcemeta::core::StaticString message,
                          std::string example)
      : sourcemeta::core::Error{message}, example_{std::move(example)} {
  }

  [[nodiscard]] auto example() const noexcept -> const std::string & {
    return this->example_;
  }

private:
  std::string example_;
};

class InvalidOptionEnumerationValueError : public sourcemeta::core::Error {
public:
  InvalidOptionEnumerationValueError(
      const sourcemeta::core::StaticString message, std::string option,
      std::initializer_list<std::string> values)
      : sourcemeta::core::Error{message}, option_{std::move(option)},
        values_{values} {
  }

  [[nodiscard]] auto option() const noexcept -> const std::string & {
    return this->option_;
  }

  [[nodiscard]] auto values() const noexcept
      -> const std::vector<std::string> & {
    return this->values_;
  }

private:
  std::string option_;
  std::vector<std::string> values_;
};

class InvalidDefaultDialectError : public sourcemeta::core::Error {
public:
  InvalidDefaultDialectError(std::string value)
      : sourcemeta::core::Error{
            "The default dialect is not a valid URI reference"},
        value_{std::move(value)} {
  }

  [[nodiscard]] auto value() const noexcept -> const std::string & {
    return this->value_;
  }

private:
  std::string value_;
};

// A target names the schema under test by URI, and a fragment is part of that
// URI, so a Schema Object under a templated path is named percent-encoded
class InvalidTestTargetError : public sourcemeta::core::Error {
public:
  InvalidTestTargetError(std::string value)
      : sourcemeta::core::Error{
            "The test document `target` property is not a valid "
            "URI"},
        value_{std::move(value)} {
  }

  [[nodiscard]] auto value() const noexcept -> const std::string & {
    return this->value_;
  }

  // Braces are what a path template spells and are legal nowhere in a URI, so
  // one that carries them is the case worth guiding the user through. Saying
  // nothing beats guessing wrong for every other way of not being a URI
  [[nodiscard]] auto templated() const noexcept -> bool {
    return this->value_.contains('{') || this->value_.contains('}');
  }

private:
  std::string value_;
};

// The document that holds what a target names was read, so what went wrong is
// that nothing within it answers to the target rather than anything about
// reaching the document itself
class TestTargetNotSchemaError : public sourcemeta::core::Error {
public:
  TestTargetNotSchemaError(const sourcemeta::core::StaticString message,
                           std::string identifier, const bool description,
                           const bool names_document)
      : sourcemeta::core::Error{message}, identifier_{std::move(identifier)},
        description_{description}, names_document_{names_document} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

  // Whether an OpenAPI description is what holds the place the target names,
  // which is what decides how the user is pointed at a schema within it
  [[nodiscard]] auto description() const noexcept -> bool {
    return this->description_;
  }

  // Whether the target settled for the document itself rather than for a place
  // within it, which is the one case where there is no place to go looking at
  [[nodiscard]] auto names_document() const noexcept -> bool {
    return this->names_document_;
  }

private:
  std::string identifier_;
  bool description_;
  bool names_document_;
};

class NotSchemaError : public sourcemeta::core::Error {
public:
  NotSchemaError(std::filesystem::path path)
      : sourcemeta::core::Error{
            "The schema file you provided does not represent a "
            "valid JSON "
            "Schema"},
        path_{std::move(path)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::filesystem::path path_;
};

class MultiDocumentInputError : public sourcemeta::core::Error {
public:
  MultiDocumentInputError(const sourcemeta::core::StaticString message,
                          std::filesystem::path path)
      : sourcemeta::core::Error{message}, path_{std::move(path)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::filesystem::path path_;
};

class UnsupportedOpenAPIWithoutIdError : public sourcemeta::core::Error {
public:
  UnsupportedOpenAPIWithoutIdError()
      : sourcemeta::core::Error{"The --without-id option is not supported for "
                                "OpenAPI descriptions"} {
  }
};

// What a description holds are Schema Objects rather than one schema with
// subschemas, so an entry point that reaches neither is told apart in those
// terms rather than in the ones a plain schema would be
class OpenAPIEntryPointError : public sourcemeta::core::Error {
public:
  OpenAPIEntryPointError(std::string identifier)
      : sourcemeta::core::Error{
            "The given entry point URI does not name a Schema "
            "Object of the OpenAPI description"},
        identifier_{std::move(identifier)} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

private:
  std::string identifier_;
};

// Upgrading a description means moving every Schema Object it holds and the
// revision it declares, which is a larger piece of work than upgrading a
// schema, so it is turned down outright rather than half done
class UnsupportedOpenAPIUpgradeError : public sourcemeta::core::Error {
public:
  UnsupportedOpenAPIUpgradeError()
      : sourcemeta::core::Error{
            "Upgrading OpenAPI descriptions is not supported "
            "yet"} {
  }
};

// Generating code for a description means a type for every Schema Object it
// holds, and a way to name each one, which is a larger piece of work than
// generating for a schema, so it is turned down outright rather than half done
class UnsupportedOpenAPICodegenError : public sourcemeta::core::Error {
public:
  UnsupportedOpenAPICodegenError()
      : sourcemeta::core::Error{
            "Generating code for OpenAPI descriptions is not "
            "supported yet"} {
  }
};

// What a provider takes is a single schema, and a description holds many and
// none of itself, so which one to send is the caller's to say. Nothing names
// one yet, as naming a Schema Object within a description and getting a schema
// that stands on its own is not something we can do, so this is turned down
// outright rather than half done
class UnsupportedOpenAPILLMError : public sourcemeta::core::Error {
public:
  UnsupportedOpenAPILLMError()
      : sourcemeta::core::Error{
            "Sending OpenAPI descriptions to a model is not "
            "supported yet"} {
  }
};

// A boolean schema answers the same way whatever it is handed: `false` can
// never be satisfied and `true` constrains nothing. Either way what a model
// returns would be judged without reference to it, so there is no conformance
// to find out about, which is the whole of what this command is for
class BooleanSchemaLLMError : public sourcemeta::core::Error {
public:
  BooleanSchemaLLMError()
      : sourcemeta::core::Error{"A boolean schema cannot be sent to a model"} {
  }
};

class UnsupportedOpenAPIVersionError : public sourcemeta::core::Error {
public:
  UnsupportedOpenAPIVersionError(std::string value)
      : sourcemeta::core::Error{"This OpenAPI Specification revision is not "
                                "supported"},
        value_{std::move(value)} {
  }

  [[nodiscard]] auto value() const noexcept -> const std::string & {
    return this->value_;
  }

private:
  std::string value_;
};

// An option this command cannot proceed without. What to pass is not always
// obvious from the name, so one that would have worked travels along
class MissingOptionError : public sourcemeta::core::Error {
public:
  MissingOptionError(const sourcemeta::core::StaticString message,
                     std::string example)
      : sourcemeta::core::Error{message}, example_{std::move(example)} {
  }

  [[nodiscard]] auto example() const noexcept -> const std::string & {
    return this->example_;
  }

private:
  std::string example_;
};

class OptionConflictError : public sourcemeta::core::Error {
public:
  OptionConflictError(const sourcemeta::core::StaticString message)
      : sourcemeta::core::Error{message} {
  }
};

class StdinError : public sourcemeta::core::Error {
public:
  explicit StdinError(const sourcemeta::core::StaticString message)
      : sourcemeta::core::Error{message} {
  }
};

class NoInputFilesError : public sourcemeta::core::Error {
public:
  NoInputFilesError() : sourcemeta::core::Error{"No input files found"} {
  }
};

class InvalidJobsError : public sourcemeta::core::Error {
public:
  InvalidJobsError()
      : sourcemeta::core::Error{
            "The --jobs option must be a positive integer"} {
  }
};

class InvalidIndentationError : public sourcemeta::core::Error {
public:
  InvalidIndentationError()
      : sourcemeta::core::Error{
            "The --indentation option must be a non-negative integer"} {
  }
};

class InvalidTimeoutError : public sourcemeta::core::Error {
public:
  InvalidTimeoutError()
      : sourcemeta::core::Error{
            "The --timeout option must be a positive integer "
            "number of seconds"} {
  }
};

// A parameter that is not shaped like one at all, so what it was meant to say
// cannot be read out of it. This is the only case where showing what one looks
// like helps, as the rest are well formed and refused on their merits
class MalformedParameterError : public sourcemeta::core::Error {
public:
  MalformedParameterError(const sourcemeta::core::StaticString message,
                          std::string value)
      : sourcemeta::core::Error{message}, value_{std::move(value)} {
  }

  [[nodiscard]] auto value() const noexcept -> const std::string & {
    return this->value_;
  }

private:
  std::string value_;
};

// A parameter that reads as one but cannot be carried out, either because of
// what sits along the way to where it writes or because of what it would write
class InvalidParameterError : public sourcemeta::core::Error {
public:
  InvalidParameterError(const sourcemeta::core::StaticString message,
                        std::string value)
      : sourcemeta::core::Error{message}, value_{std::move(value)} {
  }

  [[nodiscard]] auto value() const noexcept -> const std::string & {
    return this->value_;
  }

private:
  std::string value_;
};

class InvalidLintRuleError : public sourcemeta::core::Error {
public:
  InvalidLintRuleError(const sourcemeta::core::StaticString message,
                       std::string rule)
      : sourcemeta::core::Error{message}, rule_{std::move(rule)} {
  }

  [[nodiscard]] auto rule() const noexcept -> const std::string & {
    return this->rule_;
  }

private:
  std::string rule_;
};

class DuplicateLintRuleError : public sourcemeta::core::Error {
public:
  DuplicateLintRuleError(std::string rule)
      : sourcemeta::core::Error{"A lint rule with this name already exists"},
        rule_{std::move(rule)} {
  }

  [[nodiscard]] auto rule() const noexcept -> const std::string & {
    return this->rule_;
  }

private:
  std::string rule_;
};

class InvalidIncludeIdentifier : public sourcemeta::core::Error {
public:
  InvalidIncludeIdentifier(std::string identifier)
      : sourcemeta::core::Error{"The include identifier is not a valid C/C++ "
                                "identifier"},
        identifier_{std::move(identifier)} {
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->identifier_;
  }

private:
  std::string identifier_;
};

class LintAutoFixError : public std::runtime_error {
public:
  LintAutoFixError(const std::string &message, std::filesystem::path path,
                   sourcemeta::core::Pointer location)
      : std::runtime_error{message}, path_{std::move(path)},
        location_{std::move(location)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
};

class InvalidReferenceUpgradeError : public sourcemeta::core::Error {
public:
  InvalidReferenceUpgradeError(std::filesystem::path path,
                               sourcemeta::core::Pointer location,
                               std::string reference)
      : sourcemeta::core::Error{"The reference does not point to a schema"},
        path_{std::move(path)}, location_{std::move(location)},
        reference_{std::move(reference)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->reference_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
  std::string reference_;
};

class BrokenReferenceUpgradeError : public sourcemeta::core::Error {
public:
  BrokenReferenceUpgradeError(std::filesystem::path path,
                              sourcemeta::core::Pointer location,
                              std::string reference)
      : sourcemeta::core::Error{"The reference broke after upgrading"},
        path_{std::move(path)}, location_{std::move(location)},
        reference_{std::move(reference)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->reference_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
  std::string reference_;
};

class MetaschemaUpgradeError : public sourcemeta::core::Error {
public:
  MetaschemaUpgradeError(std::filesystem::path path,
                         sourcemeta::core::Pointer location,
                         std::string dialect)
      : sourcemeta::core::Error{"Cannot upgrade a schema that is itself a "
                                "meta-schema"},
        path_{std::move(path)}, location_{std::move(location)},
        dialect_{std::move(dialect)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->dialect_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
  std::string dialect_;
};

class CustomMetaschemaUpgradeError : public sourcemeta::core::Error {
public:
  CustomMetaschemaUpgradeError(std::filesystem::path path,
                               sourcemeta::core::Pointer location,
                               std::string dialect)
      : sourcemeta::core::Error{"Cannot upgrade a schema that uses a custom "
                                "meta-schema"},
        path_{std::move(path)}, location_{std::move(location)},
        dialect_{std::move(dialect)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->dialect_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
  std::string dialect_;
};

// What a provider supports is a subset that differs between them and moves
// over time, so there is little to say about it with confidence. A meta-schema
// of one's own is the exception: nothing published suggests any of them reads a
// dialect declaration, so a schema written against one is very unlikely to be
// understood as written
class CustomMetaschemaLLMError : public sourcemeta::core::Error {
public:
  CustomMetaschemaLLMError(std::filesystem::path path,
                           sourcemeta::core::Pointer location,
                           std::string dialect)
      : sourcemeta::core::Error{
            "Schemas that declare a custom meta-schema cannot be "
            "sent to a model"},
        path_{std::move(path)}, location_{std::move(location)},
        dialect_{std::move(dialect)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->dialect_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
  std::string dialect_;
};

class RdfResolutionError : public std::runtime_error {
public:
  RdfResolutionError(const std::string &message, std::string facet,
                     sourcemeta::core::Pointer instance_location,
                     std::string schema_location,
                     std::optional<std::string> conflicting_schema_location,
                     std::optional<std::string> inert_override_location,
                     std::filesystem::path path)
      : std::runtime_error{message}, facet_{std::move(facet)},
        instance_location_{std::move(instance_location)},
        schema_location_{std::move(schema_location)},
        conflicting_schema_location_{std::move(conflicting_schema_location)},
        inert_override_location_{std::move(inert_override_location)},
        path_{std::move(path)} {
  }

  [[nodiscard]] auto facet() const noexcept -> const std::string & {
    return this->facet_;
  }

  [[nodiscard]] auto instance_location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->instance_location_;
  }

  [[nodiscard]] auto schema_location() const noexcept -> const std::string & {
    return this->schema_location_;
  }

  [[nodiscard]] auto conflicting_schema_location() const noexcept
      -> const std::optional<std::string> & {
    return this->conflicting_schema_location_;
  }

  [[nodiscard]] auto inert_override_location() const noexcept
      -> const std::optional<std::string> & {
    return this->inert_override_location_;
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::string facet_;
  sourcemeta::core::Pointer instance_location_;
  std::string schema_location_;
  std::optional<std::string> conflicting_schema_location_;
  std::optional<std::string> inert_override_location_;
  std::filesystem::path path_;
};

class UnsupportedDialectCodegenError : public sourcemeta::core::Error {
public:
  UnsupportedDialectCodegenError(std::filesystem::path path,
                                 std::string dialect)
      : sourcemeta::core::Error{
            "This command requires the schema to declare JSON "
            "Schema 2020-12"},
        path_{std::move(path)}, dialect_{std::move(dialect)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->dialect_;
  }

private:
  std::filesystem::path path_;
  std::string dialect_;
};

class UnsupportedDialectRdfError : public sourcemeta::core::Error {
public:
  UnsupportedDialectRdfError(std::filesystem::path path, std::string dialect)
      : sourcemeta::core::Error{
            "This command requires the schema to declare JSON "
            "Schema 2019-09 or newer"},
        path_{std::move(path)}, dialect_{std::move(dialect)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto identifier() const noexcept -> const std::string & {
    return this->dialect_;
  }

private:
  std::filesystem::path path_;
  std::string dialect_;
};

class UnsupportedDialectUpgradeError : public sourcemeta::core::Error {
public:
  UnsupportedDialectUpgradeError(std::filesystem::path path,
                                 sourcemeta::core::Pointer location,
                                 std::string dialect)
      : sourcemeta::core::Error{"Upgrading schemas from this dialect is not "
                                "supported yet"},
        path_{std::move(path)}, location_{std::move(location)},
        dialect_{std::move(dialect)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->dialect_;
  }

private:
  std::filesystem::path path_;
  sourcemeta::core::Pointer location_;
  std::string dialect_;
};

class UnknownCommandError : public sourcemeta::core::Error {
public:
  UnknownCommandError(std::string command)
      : sourcemeta::core::Error{"Unknown command"},
        command_{std::move(command)} {
  }

  [[nodiscard]] auto command() const noexcept -> const std::string & {
    return this->command_;
  }

private:
  std::string command_;
};

class ConfigurationNotFoundError : public sourcemeta::core::Error {
public:
  ConfigurationNotFoundError(std::filesystem::path path)
      : sourcemeta::core::Error{
            "Could not find a jsonschema.json configuration "
            "file"},
        path_{std::move(path)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::filesystem::path path_;
};

class ConfigurationFileNotFoundError : public sourcemeta::core::Error {
public:
  ConfigurationFileNotFoundError(std::filesystem::path path)
      : sourcemeta::core::Error{"The given configuration file does not exist"},
        path_{std::move(path)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::filesystem::path path_;
};

class LockNotFoundError : public sourcemeta::core::Error {
public:
  LockNotFoundError(std::filesystem::path path)
      : sourcemeta::core::Error{"Lock file not found"}, path_{std::move(path)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::filesystem::path path_;
};

class LockParseError : public sourcemeta::core::Error {
public:
  LockParseError(std::filesystem::path path)
      : sourcemeta::core::Error{"Lock file is corrupted"},
        path_{std::move(path)} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->path_;
  }

private:
  std::filesystem::path path_;
};

class InstallError : public std::runtime_error {
public:
  InstallError(const std::string &message, std::string uri)
      : std::runtime_error{message}, uri_{std::move(uri)} {
  }

  [[nodiscard]] auto uri() const noexcept -> const std::string & {
    return this->uri_;
  }

private:
  std::string uri_;
};

class ConfigurationResolveFileNotFoundError : public sourcemeta::core::Error {
public:
  ConfigurationResolveFileNotFoundError(
      std::filesystem::path configuration_path,
      sourcemeta::core::Pointer location, std::filesystem::path resolve_path,
      std::uint64_t line, std::uint64_t column)
      : sourcemeta::core::Error{"The resolve target does not exist on the "
                                "filesystem"},
        configuration_path_{std::move(configuration_path)},
        location_{std::move(location)}, resolve_path_{std::move(resolve_path)},
        line_{line}, column_{column} {
  }

  [[nodiscard]] auto path() const noexcept -> const std::filesystem::path & {
    return this->configuration_path_;
  }

  [[nodiscard]] auto location() const noexcept
      -> const sourcemeta::core::Pointer & {
    return this->location_;
  }

  [[nodiscard]] auto resolve_path() const noexcept
      -> const std::filesystem::path & {
    return this->resolve_path_;
  }

  [[nodiscard]] auto line() const noexcept -> std::uint64_t {
    return this->line_;
  }

  [[nodiscard]] auto column() const noexcept -> std::uint64_t {
    return this->column_;
  }

private:
  std::filesystem::path configuration_path_;
  sourcemeta::core::Pointer location_;
  std::filesystem::path resolve_path_;
  std::uint64_t line_;
  std::uint64_t column_;
};

class Fail : public sourcemeta::core::Error {
public:
  Fail(int exit_code) : sourcemeta::core::Error{"Fail"}, exit_code_{exit_code} {
  }

  [[nodiscard]] auto exit_code() const noexcept -> int {
    return this->exit_code_;
  }

private:
  int exit_code_;
};

// Input read from standard input has no retrieval URI, so JSON Schema 2020-12
// section 9.1.1 and RFC 3986 section 5.1.4 let us pick an implementation
// specific default. We deliberately pick an RFC 4151 tag URI, as it cannot be
// mistaken for a locator the way a file URI can. This doubles as how we refer
// to standard input in output, so that we never print a path that does not
// exist and never differ across platforms
constexpr std::string_view STDIN_DEFAULT_ID{
    "tag:sourcemeta.com,2026:jsonschema/stdin"};

// An OpenAPI description that comes from standard input is not a schema, so we
// give it an identifier of its own, on the same terms as the one above
constexpr std::string_view STDIN_OPENAPI_DEFAULT_ID{
    "tag:sourcemeta.com,2026:openapi/stdin"};

// Input read from standard input never corresponds to a file, so we carry the
// identifier itself where a path would otherwise go. It is never resolved
// against the filesystem, as every such site is guarded on whether the input
// came from standard input
inline auto stdin_path() -> std::filesystem::path {
  return std::filesystem::path{STDIN_DEFAULT_ID};
}

// The same, for an OpenAPI description, which goes by an identifier of its own
inline auto openapi_stdin_path() -> std::filesystem::path {
  return std::filesystem::path{STDIN_OPENAPI_DEFAULT_ID};
}

// A path that stands for standard input names no file, so it prints as itself
// rather than being resolved against the filesystem
inline auto is_stdin_path(const std::filesystem::path &path) -> bool {
  return path == stdin_path() || path == openapi_stdin_path();
}

inline auto stdin_path_string(const std::filesystem::path &path)
    -> std::string {
  if (is_stdin_path(path)) {
    return path.generic_string();
  }

  return sourcemeta::core::weakly_canonical(path).generic_string();
}

// Per instance output names paths relative to the working directory, while
// error output stays absolute through `stdin_path_string`. Both the input and
// the base are canonical, so a path reached through a symlink displays its
// target rather than the argument. That is what keeps a symlinked working
// directory resolving correctly, as `current_path()` is already resolved.
// Requiring a canonical input also keeps this a lexical comparison that we can
// afford once per instance
inline auto relative_path_string(const std::filesystem::path &canonical)
    -> std::string {
  if (is_stdin_path(canonical)) {
    return canonical.generic_string();
  }

  // The working directory cannot change while a command runs
  static const auto WORKING_DIRECTORY{
      sourcemeta::core::weakly_canonical(std::filesystem::current_path())};
  const auto result{canonical.lexically_relative(WORKING_DIRECTORY)};
  if (result.empty()) {
    return canonical.generic_string();
  }

  return result.generic_string();
}

template <typename Exception>
// A dispatch over every error the CLI can print, written as compile-time
// branches of which exactly one stands per instantiation, so what it costs to
// read tracks how many error types there are rather than how much there is to
// follow
// NOLINTNEXTLINE(readability-function-cognitive-complexity)
inline auto print_exception(const bool is_json, const Exception &exception)
    -> void {
  auto error_json{sourcemeta::core::JSON::make_object()};

  if constexpr (std::is_same_v<Exception,
                               sourcemeta::core::IOFileNotFoundError>) {
    if (is_json) {
      error_json.assign("error",
                        sourcemeta::core::JSON{"No such file or directory"});
    } else {
      std::cerr << "error: No such file or directory\n";
    }
  } else if constexpr (std::is_same_v<Exception,
                                      sourcemeta::core::IOIsADirectoryError>) {
    if (is_json) {
      error_json.assign(
          "error",
          sourcemeta::core::JSON{
              "The input was supposed to be a file but it is a directory"});
    } else {
      std::cerr << "error: The input was supposed to be a file but it is a "
                   "directory\n";
    }
  } else {
    if (is_json) {
      error_json.assign("error", sourcemeta::core::JSON{exception.what()});
    } else {
      std::cerr << "error: " << exception.what() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) { current.identifier(); }) {
    if (is_json) {
      error_json.assign("identifier",
                        sourcemeta::core::JSON{exception.identifier()});
    } else {
      std::cerr << "  at identifier " << exception.identifier() << "\n";
    }
  }

  // An identifier names a document whole, so a reference that wanted a place
  // within one only says which place through the fragment that the identifier
  // does not spell
  if constexpr (requires(const Exception &current) { current.fragment(); }) {
    if (exception.fragment().has_value()) {
      if (is_json) {
        error_json.assign("fragment",
                          sourcemeta::core::JSON{exception.fragment().value()});
      } else {
        std::cerr << "  at fragment \"" << exception.fragment().value()
                  << "\"\n";
      }
    }
  }

  if constexpr (requires(const Exception &current) { current.value(); }) {
    if (is_json) {
      error_json.assign("value", sourcemeta::core::JSON{exception.value()});
    } else {
      std::cerr << "  at value " << exception.value() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.keyword()
                  } -> std::convertible_to<std::string_view>;
                }) {
    if (is_json) {
      error_json.assign("keyword", sourcemeta::core::JSON{exception.keyword()});
    } else {
      std::cerr << "  at keyword " << exception.keyword() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.dialect()
                  } -> std::convertible_to<std::string_view>;
                }) {
    if (is_json) {
      error_json.assign("dialect", sourcemeta::core::JSON{exception.dialect()});
    } else {
      std::cerr << "  at dialect " << exception.dialect() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.resolve_path()
                  } -> std::convertible_to<std::filesystem::path>;
                }) {
    const auto &resolve_path_value{exception.resolve_path()};
    if (is_json) {
      error_json.assign(
          "resolvePath",
          sourcemeta::core::JSON{resolve_path_value.generic_string()});
    } else {
      std::cerr << "  at resolve path " << resolve_path_value.generic_string()
                << "\n";
    }
  }

  if constexpr (requires(const Exception &current) { current.line(); }) {
    if (is_json) {
      error_json.assign("line", sourcemeta::core::JSON{static_cast<std::size_t>(
                                    exception.line())});
    } else {
      std::cerr << "  at line " << exception.line() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) { current.column(); }) {
    if (is_json) {
      error_json.assign(
          "column",
          sourcemeta::core::JSON{static_cast<std::size_t>(exception.column())});
    } else {
      std::cerr << "  at column " << exception.column() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) { current.regex(); }) {
    if (is_json) {
      error_json.assign("regex", sourcemeta::core::JSON{exception.regex()});
    } else {
      std::cerr << "  at regex " << exception.regex() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.instance_location()
                  } -> std::convertible_to<const sourcemeta::core::Pointer &>;
                }) {
    if (is_json) {
      error_json.assign("instanceLocation",
                        sourcemeta::core::JSON{sourcemeta::core::to_string(
                            exception.instance_location())});
    } else {
      std::cerr << "  at instance location \""
                << sourcemeta::core::to_string(exception.instance_location())
                << "\"\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.facet()
                  } -> std::convertible_to<const std::string &>;
                }) {
    if (is_json) {
      error_json.assign("facet", sourcemeta::core::JSON{exception.facet()});
    } else {
      std::cerr << "  at facet \"" << exception.facet() << "\"\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.schema_location()
                  } -> std::convertible_to<const std::string &>;
                }) {
    if (is_json) {
      error_json.assign("schemaLocation",
                        sourcemeta::core::JSON{exception.schema_location()});
    } else {
      std::cerr << "  at schema location " << exception.schema_location()
                << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.conflicting_schema_location()
                  } -> std::convertible_to<const std::optional<std::string> &>;
                }) {
    const auto &conflicting_location{exception.conflicting_schema_location()};
    if (conflicting_location.has_value()) {
      if (is_json) {
        error_json.assign("conflictingSchemaLocation",
                          sourcemeta::core::JSON{conflicting_location.value()});
      } else {
        std::cerr << "  at conflicting schema location "
                  << conflicting_location.value() << "\n";
      }
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.inert_override_location()
                  } -> std::convertible_to<const std::optional<std::string> &>;
                }) {
    const auto &override_location{exception.inert_override_location()};
    if (override_location.has_value()) {
      if (is_json) {
        error_json.assign("inertOverrideLocation",
                          sourcemeta::core::JSON{override_location.value()});
      } else {
        std::cerr << "  at inert override location "
                  << override_location.value() << "\n";
      }
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.path()
                  } -> std::convertible_to<std::filesystem::path>;
                }) {
    const auto &error_path{exception.path()};
    const auto error_path_string{stdin_path_string(error_path)};
    if (is_json) {
      error_json.assign("filePath", sourcemeta::core::JSON{error_path_string});
    } else {
      std::cerr << "  at file path " << error_path_string << "\n";
    }
  } else if constexpr (requires(const Exception &current) {
                         {
                           current.path1()
                         } -> std::convertible_to<std::filesystem::path>;
                       }) {
    if (is_json) {
      error_json.assign(
          "filePath", sourcemeta::core::JSON{
                          sourcemeta::core::weakly_canonical(exception.path1())
                              .generic_string()});
    } else {
      std::cerr << "  at file path "
                << sourcemeta::core::weakly_canonical(exception.path1())
                       .generic_string()
                << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  { current.entry() } -> std::convertible_to<std::size_t>;
                }) {
    if (is_json) {
      error_json.assign("entry", sourcemeta::core::JSON{exception.entry()});
    } else {
      std::cerr << "  at entry #" << exception.entry() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) { current.location(); }) {
    // A resolution failure that a reference led to names where that reference
    // sits, while one that a declared dialect led to names no place at all,
    // and an empty location is how it tells us so
    constexpr auto LOCATION_MAY_BE_ABSENT{
        std::is_base_of_v<sourcemeta::core::SchemaResolutionError, Exception>};
    if (!LOCATION_MAY_BE_ABSENT || !exception.location().empty()) {
      if (is_json) {
        error_json.assign(
            "location", sourcemeta::core::JSON{
                            sourcemeta::core::to_string(exception.location())});
      } else {
        std::cerr << "  at location \""
                  << sourcemeta::core::to_string(exception.location())
                  << "\"\n";
      }
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.pointer()
                  } -> std::convertible_to<const sourcemeta::core::Pointer &>;
                }) {
    if (is_json) {
      error_json.assign("location",
                        sourcemeta::core::JSON{
                            sourcemeta::core::to_string(exception.pointer())});
    } else {
      std::cerr << "  at document location \""
                << sourcemeta::core::to_string(exception.pointer()) << "\"\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.other_path()
                  } -> std::convertible_to<std::filesystem::path>;
                }) {
    const auto other_path_string{stdin_path_string(exception.other_path())};
    if (is_json) {
      error_json.assign("otherPath", sourcemeta::core::JSON{other_path_string});
    } else {
      std::cerr << "  at other path " << other_path_string << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.other()
                  } -> std::convertible_to<const sourcemeta::core::Pointer &>;
                }) {
    if (is_json) {
      error_json.assign("otherLocation",
                        sourcemeta::core::JSON{
                            sourcemeta::core::to_string(exception.other())});
    } else {
      std::cerr << "  at other location \""
                << sourcemeta::core::to_string(exception.other()) << "\"\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.status()
                  } -> std::same_as<sourcemeta::core::HTTPStatus>;
                }) {
    const auto status{exception.status()};
    if (is_json) {
      error_json.assign("status", sourcemeta::core::JSON{
                                      static_cast<std::size_t>(status.code)});
    } else {
      std::cerr << "  with status ";
      if (status.wire.empty()) {
        std::cerr << status.code;
      } else {
        std::cerr << status.wire;
      }
      std::cerr << "\n";
    }
  }

  // A backend does not report which of its bounds elapsed, so this is the
  // total that was configured rather than what the request actually took
  if constexpr (requires(const Exception &current) {
                  {
                    current.timeout()
                  } -> std::same_as<std::chrono::milliseconds>;
                }) {
    const auto timeout{exception.timeout()};
    if (is_json) {
      error_json.assign(
          "timeoutMilliseconds",
          sourcemeta::core::JSON{static_cast<std::size_t>(timeout.count())});
    } else {
      std::cerr << "  after " << timeout.count() << " milliseconds\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.method()
                  } -> std::same_as<sourcemeta::core::HTTPMethod>;
                }) {
    if (is_json) {
      error_json.assign(
          "method",
          sourcemeta::core::JSON{std::string{
              sourcemeta::core::http_method_string(exception.method())}});
    } else {
      std::cerr << "  with method "
                << sourcemeta::core::http_method_string(exception.method())
                << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  { current.url() } -> std::convertible_to<std::string_view>;
                }) {
    if (is_json) {
      error_json.assign("url",
                        sourcemeta::core::JSON{std::string{exception.url()}});
    } else {
      std::cerr << "  at url " << exception.url() << "\n";
    }
  }

  // An OpenAPI error names which document of a description is at fault, which
  // is not always the one the command was handed, and it spells that as a URI
  // rather than holding one
  if constexpr (requires(const Exception &current) {
                  { current.base() } -> std::convertible_to<std::string_view>;
                }) {
    if (is_json) {
      error_json.assign("baseURI",
                        sourcemeta::core::JSON{std::string{exception.base()}});
    } else {
      std::cerr << "  at base uri " << exception.base() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  current.base().recompose();
                }) {
    if (is_json) {
      error_json.assign("baseURI",
                        sourcemeta::core::JSON{exception.base().recompose()});
    } else {
      std::cerr << "  at base uri " << exception.base().recompose() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) { current.uri(); }) {
    if (is_json) {
      error_json.assign("uri", sourcemeta::core::JSON{exception.uri()});
    } else {
      std::cerr << "  at uri " << exception.uri() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  { current.rule() } -> std::convertible_to<std::string>;
                }) {
    if (is_json) {
      error_json.assign("rule", sourcemeta::core::JSON{exception.rule()});
    } else {
      std::cerr << "  at rule " << exception.rule() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  { current.command() } -> std::convertible_to<std::string>;
                }) {
    if (is_json) {
      error_json.assign("command", sourcemeta::core::JSON{exception.command()});
    } else {
      std::cerr << "  at command " << exception.command() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  { current.option() } -> std::convertible_to<std::string_view>;
                }) {
    if (is_json) {
      error_json.assign("option", sourcemeta::core::JSON{exception.option()});
    } else {
      std::cerr << "  at option " << exception.option() << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.values()
                  } -> std::convertible_to<const std::vector<std::string> &>;
                }) {
    if (is_json) {
      auto values_array{sourcemeta::core::JSON::make_array()};
      for (const auto &value : exception.values()) {
        values_array.push_back(sourcemeta::core::JSON{value});
      }
      error_json.assign("values", std::move(values_array));
    } else {
      std::cerr << "  with values\n";
      for (const auto &value : exception.values()) {
        std::cerr << "  - " << value << "\n";
      }
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.variable()
                  } -> std::convertible_to<std::string_view>;
                }) {
    if (is_json) {
      error_json.assign("environmentVariable",
                        sourcemeta::core::JSON{exception.variable()});
    } else {
      std::cerr << "  with environment variable " << exception.variable()
                << "\n";
    }
  }

  if constexpr (requires(const Exception &current) {
                  {
                    current.paths()
                  } -> std::convertible_to<const std::vector<std::string> &>;
                }) {
    if (is_json) {
      auto paths_array{sourcemeta::core::JSON::make_array()};
      for (const auto &path : exception.paths()) {
        paths_array.push_back(sourcemeta::core::JSON{path});
      }
      error_json.assign("paths", std::move(paths_array));
    } else {
      std::cerr << "  with paths\n";
      for (const auto &path : exception.paths()) {
        std::cerr << "  - " << path << "\n";
      }
    }
  }

  if (is_json) {
    sourcemeta::core::prettify(error_json, std::cout);
    std::cout << "\n";
  }
}

// A resolution error reaches us plain, positioned, entry-tagged, or both, and
// every one of those needs a handler of its own for the decorated accessors to
// take part in the output
template <typename Error>
inline auto print_rdf_resolution_error(const bool is_json, const Error &error)
    -> int {
  print_exception(is_json, error);
  if (!is_json && error.inert_override_location().has_value()) {
    std::cerr << "\nThe x-jsonld-override mark was ignored because it does "
                 "not enclose the\n";
    std::cerr << "conflicting annotation. Move the conflicting annotation, "
                 "or the reference\n";
    std::cerr << "that brings it in, inside the overriding object for the "
                 "override to\n";
    std::cerr << "take effect\n";
  }

  return EXIT_SCHEMA_INPUT_ERROR;
}

// What an invalid regular expression tells the user to do next, which is the
// same whether or not we could point at where in the file it happened
inline auto print_invalid_regex_guidance() -> void {
  std::cerr << "\nRegular expressions in JSON Schema are expected to follow "
               "ECMA-262,\nexcluding the Annex B extensions that only web "
               "browsers implement\n"
               "Try tools like https://regex101.com to debug further\n";
}

// The same, for a reference that lands on something that is no schema
inline auto
print_reference_target_guidance(const sourcemeta::core::Pointer &location)
    -> void {
  std::cerr << "\n";

  if (!location.empty() && location.back().is_property() &&
      location.back().to_property() == "$defs") {
    std::cerr << "Maybe you meant to use `definitions` instead of `$defs` "
                 "in this dialect?\n";
  } else {
    std::cerr << "Are you sure the reported location is a valid JSON "
                 "Schema keyword in this dialect?\n";
  }
}

// The same, for a schema whose dialect a provider is unlikely to have heard of
inline auto print_custom_metaschema_llm_guidance() -> void {
  std::cerr << "\n";
  std::cerr << "What a provider supports differs between them and changes over "
               "time, but a\n";
  std::cerr << "meta-schema of your own is very unlikely to be part of any of "
               "it. Rewrite the\n";
  std::cerr << "schema against an official dialect and send that instead\n";
}

// What an auto-fix failure tells the user to do next, which is the same
// whether or not we could point at where in the file it happened
inline auto print_lint_autofix_guidance() -> void {
  std::cerr << "\n";
  std::cerr << "This is an unexpected error, as making the auto-fix "
               "functionality work in all\n";
  std::cerr << "cases is tricky. We are working hard to improve the "
               "auto-fixing functionality\n";
  std::cerr << "to handle all possible edge cases, but for now, try again "
               "without `--fix/-f`\n";
  std::cerr << "and apply the suggestions by hand.\n\n";
  std::cerr << "Also consider consider reporting this problematic case to "
               "the issue tracker,\n";
  std::cerr << "so we can add it to the test suite and fix it:\n\n";
  std::cerr << "https://github.com/sourcemeta/jsonschema/issues\n";
}

// Every error the CLI reports maps to its message and its exit code in one
// ordered ladder, where a handler stands only when no earlier one matches, so
// taking it apart would have to rethrow to reach the rest and would lose the
// order that keeps each error on its own handler
// NOLINTNEXTLINE(readability-function-cognitive-complexity)
inline auto report_exceptions(const sourcemeta::core::Options &options,
                              const std::function<int()> &callback) noexcept
    -> int {
  try {
    return callback();
  } catch (const Fail &error) {
    return error.exit_code();
  } catch (const InstallError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const ConfigurationNotFoundError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nLearn more here: "
                   "https://github.com/sourcemeta/jsonschema/blob/main/"
                   "docs/install.markdown\n";
    }

    return EXIT_OTHER_INPUT_ERROR;
  } catch (const ConfigurationFileNotFoundError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const LockNotFoundError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const LockParseError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<NoInputFilesError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const NotSchemaError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const MultiDocumentInputError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (
      const PositionError<
          sourcemeta::core::FileError<UnsupportedOpenAPIVersionError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<UnsupportedOpenAPIVersionError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<UnsupportedOpenAPIUpgradeError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<UnsupportedOpenAPICodegenError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<BooleanSchemaLLMError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<UnsupportedOpenAPILLMError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nA description holds many schemas and none of itself, and "
                   "what a model\n";
      std::cerr << "takes is one schema that stands on its own. Extract the "
                   "Schema Object you\n";
      std::cerr << "mean into a file of its own and pass that instead\n";
    }

    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<UnsupportedOpenAPIWithoutIdError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const UnsupportedDialectCodegenError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nCode generation is only implemented for the 2020-12 "
                   "dialect. Consider\n";
      std::cerr << "running the `upgrade` command to move your schema to it\n";
    }

    return EXIT_NOT_SUPPORTED;
  } catch (const PositionError<UnsupportedDialectUpgradeError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const UnsupportedDialectUpgradeError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const EntryError<PositionError<RdfResolutionError>> &error) {
    return print_rdf_resolution_error(options.contains("json"), error);
  } catch (const PositionError<RdfResolutionError> &error) {
    return print_rdf_resolution_error(options.contains("json"), error);
  } catch (const EntryError<RdfResolutionError> &error) {
    return print_rdf_resolution_error(options.contains("json"), error);
  } catch (const RdfResolutionError &error) {
    return print_rdf_resolution_error(options.contains("json"), error);
  } catch (const UnsupportedDialectRdfError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nThe x-jsonld-* keywords rely on annotation collection, "
                   "which JSON Schema\n";
      std::cerr << "only introduced in the 2019-09 dialect. Consider running "
                   "the `upgrade`\n";
      std::cerr << "command to move your schema to a newer dialect\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const InvalidLintRuleError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const sourcemeta::core::FileError<DuplicateLintRuleError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::SchemaRuleInvalidNameError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::SchemaRuleInvalidNamePatternError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::SchemaRuleMissingNameError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const InvalidIncludeIdentifier &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const PositionError<LintAutoFixError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_lint_autofix_guidance();
    }

    return EXIT_UNEXPECTED_ERROR;
  } catch (const LintAutoFixError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_lint_autofix_guidance();
    }

    return EXIT_UNEXPECTED_ERROR;
  } catch (const PositionError<InvalidReferenceUpgradeError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "An upgrade rewrites the references that a change of "
                   "dialect moves, which it\n";
      std::cerr << "cannot do for one that never pointed at a schema. Fix the "
                   "reported reference\n";
      std::cerr << "and try again\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const InvalidReferenceUpgradeError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "An upgrade rewrites the references that a change of "
                   "dialect moves, which it\n";
      std::cerr << "cannot do for one that never pointed at a schema. Fix the "
                   "reported reference\n";
      std::cerr << "and try again\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<BrokenReferenceUpgradeError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "This is a case we don't know how to upgrade yet. Please "
                   "report it to the\n";
      std::cerr << "issue tracker, so we can add it to the test suite and fix "
                   "it:\n\n";
      std::cerr << "https://github.com/sourcemeta/jsonschema/issues\n";
    }

    return EXIT_NOT_SUPPORTED;
  } catch (const BrokenReferenceUpgradeError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "This is a case we don't know how to upgrade yet. Please "
                   "report it to the\n";
      std::cerr << "issue tracker, so we can add it to the test suite and fix "
                   "it:\n\n";
      std::cerr << "https://github.com/sourcemeta/jsonschema/issues\n";
    }

    return EXIT_NOT_SUPPORTED;
  } catch (const PositionError<MetaschemaUpgradeError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "Meta-schemas name the keywords of their dialect as "
                   "ordinary data, which an\n";
      std::cerr << "upgrade cannot rename alongside the keywords themselves. "
                   "Please upgrade\n";
      std::cerr << "meta-schemas manually.\n";
    }

    return EXIT_NOT_SUPPORTED;
  } catch (const MetaschemaUpgradeError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "Meta-schemas name the keywords of their dialect as "
                   "ordinary data, which an\n";
      std::cerr << "upgrade cannot rename alongside the keywords themselves. "
                   "Please upgrade\n";
      std::cerr << "meta-schemas manually.\n";
    }

    return EXIT_NOT_SUPPORTED;
  } catch (const PositionError<CustomMetaschemaUpgradeError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "Schemas that declare a custom meta-schema cannot be "
                   "upgraded in place\n";
      std::cerr << "by this command. Please upgrade the meta-schema and the "
                   "schema manually.\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const CustomMetaschemaUpgradeError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "Schemas that declare a custom meta-schema cannot be "
                   "upgraded in place\n";
      std::cerr << "by this command. Please upgrade the meta-schema and the "
                   "schema manually.\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<CustomMetaschemaLLMError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_custom_metaschema_llm_guidance();
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const CustomMetaschemaLLMError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_custom_metaschema_llm_guidance();
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<InvalidTestTargetError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json && error.templated()) {
      std::cerr << "\nA path template is spelled with percent-encoded braces, "
                   "as in `%7BpetId%7D`\n";
    }

    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<TestTargetNotSchemaError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      if (error.names_document() && error.description()) {
        std::cerr << "\nAn OpenAPI description holds many schemas and none of "
                     "itself, so name\n";
        std::cerr << "a Schema Object within it, as in "
                     "`#/components/schemas/MySchema`\n";
      } else {
        std::cerr
            << "\nUse the `inspect` command to find valid schema locations\n";
      }
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<sourcemeta::blaze::TestParseError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\n";
      std::cerr << "Learn more here: "
                   "https://github.com/sourcemeta/jsonschema/blob/main/"
                   "docs/test.markdown\n";
    }

    return EXIT_OTHER_INPUT_ERROR;
  } catch (
      const PositionError<sourcemeta::core::FileError<
          sourcemeta::blaze::CompilerReferenceTargetNotSchemaError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_reference_target_guidance(error.location());
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::CompilerReferenceTargetNotSchemaError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_reference_target_guidance(error.location());
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<OpenAPIEntryPointError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr
          << "\nUse the `inspect` command to find valid schema locations\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::CompilerInvalidEntryPoint> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr
          << "\nUse the `inspect` command to find valid schema locations\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::blaze::CompilerInvalidRegexError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_invalid_regex_guidance();
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::CompilerInvalidRegexError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      print_invalid_regex_guidance();
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::blaze::CompilerError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nUse the `metaschema` command to check the schema against "
                   "its meta-schema\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<sourcemeta::blaze::CompilerError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nUse the `metaschema` command to check the schema against "
                   "its meta-schema\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::core::SchemaReferenceError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::SchemaReferenceError>
          &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const URLError<sourcemeta::core::SchemaContainerError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::core::SchemaContainerError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::SchemaContainerError>
          &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const ConfigurationResolveFileNotFoundError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::blaze::ConfigurationParseError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::ConfigurationParseError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const EntryError<
           sourcemeta::core::FileError<sourcemeta::core::JSONLDError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::JSONLDError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::SchemaRelativeMetaschemaResolutionError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<
           sourcemeta::core::FileError<SchemaEmbeddedResourceError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<SchemaEmbeddedResourceError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<
           sourcemeta::core::FileError<OpenAPIEmbeddedResourceError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nName a Schema Object of the description instead, as in "
                   "`#/components/schemas/MySchema`\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<OpenAPIEmbeddedResourceError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nName a Schema Object of the description instead, as in "
                   "`#/components/schemas/MySchema`\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::SchemaResolutionError>
          &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      if (error.identifier().starts_with("file://")) {
        std::cerr << "\nThis is likely because the file does not exist, or "
                     "does not hold a JSON Schema\n";
      } else {
        std::cerr
            << "\nThis is likely because you forgot to import such schema "
               "using `--resolve/-r`\n";
      }
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::SchemaUnknownBaseDialectError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nAre you sure the input is a valid JSON Schema and its "
                   "base dialect is known?\n";
      std::cerr
          << "If the input does not declare the `$schema` keyword, you might "
             "want to\n";
      std::cerr << "explicitly declare a default dialect using "
                   "`--default-dialect/-d`\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::SchemaKeywordError>
          &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nAre you sure the input is a valid JSON Schema and it is "
                   "valid according to its meta-schema?\n";
    }

    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<
           sourcemeta::core::FileError<SchemaIdentifierConflictError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<SchemaIdentifierConflictError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<OpenAPIIdentifierConflictError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::core::SchemaAnchorCollisionError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::SchemaAnchorCollisionError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::core::SchemaDialectImpossibleError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::SchemaDialectImpossibleError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const PositionError<
          sourcemeta::core::FileError<sourcemeta::core::OpenAPIError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<sourcemeta::core::OpenAPIError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::core::OpenAPIResolutionError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::OpenAPIResolutionError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const PositionError<sourcemeta::core::FileError<
               sourcemeta::core::OpenAPIReferenceError>> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::OpenAPIReferenceError>
          &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<sourcemeta::core::SchemaFrameError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::SchemaReferenceObjectResourceError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::SchemaError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::SchemaVocabularyError>
          &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_SCHEMA_INPUT_ERROR;
  } catch (const sourcemeta::core::FileError<sourcemeta::blaze::EvaluationError>
               &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::CodegenUnsupportedKeywordError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::CodegenUnsupportedKeywordValueError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::FileError<
           sourcemeta::blaze::CodegenUnexpectedSchemaError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;
  } catch (const sourcemeta::core::YAMLFileParseError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::JSONFileParseError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::JSONParseError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;

    // Command line parsing handling
  } catch (const StdinError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const MissingOptionError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nFor example: " << error.example() << "\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const OptionConflictError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const InvalidJobsError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const InvalidIndentationError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const InvalidTimeoutError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const MalformedParameterError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nFor example: --param /max_tokens=2048\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const InvalidParameterError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nRun this command without this parameter and with "
                   "--dry-run/-D to see what\n";
      std::cerr << "the request body looks like\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const InvalidOptionEnumerationValueError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nRun the `help` command for usage information\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (
      const sourcemeta::core::FileError<InvalidDefaultDialectError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const InvalidDefaultDialectError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const PositionalArgumentError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nFor example: " << error.example() << "\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const UnknownCommandError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nRun the `help` command for usage information\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const sourcemeta::core::OptionsUnexpectedValueFlagError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nRun the `help` command for usage information\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const sourcemeta::core::OptionsMissingOptionValueError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nRun the `help` command for usage information\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;
  } catch (const sourcemeta::core::OptionsUnknownOptionError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nRun the `help` command for usage information\n";
    }

    return EXIT_INVALID_CLI_ARGUMENTS;

  } catch (
      const sourcemeta::core::FileError<sourcemeta::core::GZIPError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::HTTPTimeoutError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    if (!is_json) {
      std::cerr << "\nPass --timeout/-T with a larger number of seconds to "
                   "wait longer\n";
    }

    return EXIT_UNEXPECTED_ERROR;
  } catch (const sourcemeta::core::HTTPStatusError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_UNEXPECTED_ERROR;
  } catch (const sourcemeta::core::HTTPError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_UNEXPECTED_ERROR;
  } catch (const sourcemeta::core::HTTPSystemBackendError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_NOT_SUPPORTED;

    // Standard library handlers
  } catch (const sourcemeta::core::FileError<
           sourcemeta::core::IOReadOutOfBoundsError> &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::IOFileNotFoundError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::IOIsADirectoryError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::IOFilePermissionError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::IONotADirectoryError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const sourcemeta::core::IOFileAlreadyExistsError &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const std::filesystem::filesystem_error &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_OTHER_INPUT_ERROR;
  } catch (const std::runtime_error &error) {
    const auto is_json{options.contains("json")};
    print_exception(is_json, error);
    return EXIT_UNEXPECTED_ERROR;
  } catch (const std::exception &error) {
    const auto is_json{options.contains("json")};
    if (is_json) {
      auto error_json{sourcemeta::core::JSON::make_object()};
      error_json.assign("error", sourcemeta::core::JSON{error.what()});
      sourcemeta::core::prettify(error_json, std::cout);
      std::cout << "\n";
    } else {
      std::cerr << "unexpected error: " << error.what()
                << "\nPlease report it at "
                << "https://github.com/sourcemeta/jsonschema\n";
    }

    return EXIT_UNEXPECTED_ERROR;
  }
}

// Reading a file that something names is what resolution does, so an error
// raised there is about that file rather than the one a command happens to be
// working on. Every command decorates a bare error with the file it is
// working on, which is right for an error about that file and wrong for one
// that already names another, so such an error travels past those handlers
// wrapped in a ForeignFileError and is unwrapped here, where reporting
// happens and nothing is left to re-attribute it
inline auto try_catch(const sourcemeta::core::Options &options,
                      const std::function<int()> &callback) noexcept -> int {
  return report_exceptions(options, [&callback] -> int {
    try {
      return callback();
    } catch (const ForeignFileError &error) {
      std::rethrow_exception(error.error());
    }
  });
}

} // namespace sourcemeta::jsonschema

#endif
