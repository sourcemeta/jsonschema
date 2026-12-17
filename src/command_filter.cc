#include <sourcemeta/blaze/compiler.h>
#include <sourcemeta/blaze/evaluator.h>
#include <sourcemeta/core/io.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonschema.h>

#include "command.h"
#include "configuration.h"
#include "error.h"
#include "input.h"
#include "resolver.h"
#include "utils.h"

#include <algorithm>   // std::ranges::any_of
#include <cstddef>     // std::size_t
#include <filesystem>  // std::filesystem
#include <iostream>    // std::cout
#include <stdexcept>   // std::runtime_error
#include <string>      // std::string
#include <string_view> // std::string_view

namespace {

auto compile_plain_schema(
    const sourcemeta::core::JSON &schema,
    const sourcemeta::core::Options &options,
    const sourcemeta::core::SchemaResolver &resolver,
    const std::string &dialect, const std::string &default_id,
    const std::filesystem::path &display_path,
    const sourcemeta::core::PointerPositionTracker &positions)
    -> sourcemeta::blaze::Template {
  const auto bundled{sourcemeta::jsonschema::bundle_for_evaluation(
      schema, resolver, dialect, default_id, display_path, positions)};

  const auto frame{sourcemeta::jsonschema::frame_for_evaluation(
      bundled, resolver, dialect, default_id, display_path, positions)};

  std::string entrypoint_uri{frame.root()};
  if (options.contains("entrypoint") && !options.at("entrypoint").empty()) {
    try {
      entrypoint_uri = sourcemeta::jsonschema::resolve_entrypoint(
          frame, options.at("entrypoint").front());
    } catch (const sourcemeta::blaze::CompilerInvalidEntryPoint &error) {
      throw sourcemeta::core::FileError<
          sourcemeta::blaze::CompilerInvalidEntryPoint>(display_path, error);
    }
  }

  return sourcemeta::jsonschema::compile_for_evaluation(
      bundled, resolver, frame, entrypoint_uri,
      sourcemeta::blaze::Mode::FastValidation,
      sourcemeta::jsonschema::format_assertion_tweaks(options), display_path,
      positions);
}

auto compile_openapi_schema(
    sourcemeta::core::JSON &document, const sourcemeta::core::Options &options,
    const sourcemeta::core::SchemaResolver &resolver,
    const std::optional<sourcemeta::blaze::Configuration> &configuration,
    const std::string &dialect, const std::string &openapi_base,
    const std::filesystem::path &display_path,
    const sourcemeta::core::PointerPositionTracker &positions)
    -> sourcemeta::blaze::Template {
  return sourcemeta::jsonschema::with_openapi_entrypoint(
      document, options, resolver,
      sourcemeta::jsonschema::openapi_resolver(
          options, options.contains("http"), dialect, configuration),
      openapi_base, display_path, positions,
      [&](const sourcemeta::core::SchemaFrame &frame,
          const std::string &entrypoint_uri) {
        return sourcemeta::jsonschema::compile_for_evaluation(
            document, resolver, frame, entrypoint_uri,
            sourcemeta::blaze::Mode::FastValidation,
            sourcemeta::jsonschema::format_assertion_tweaks(options),
            display_path, positions);
      });
}

} // namespace

auto sourcemeta::jsonschema::filter(const sourcemeta::core::Options &options)
    -> void {
  if (options.positional().size() != 2) {
    throw PositionalArgumentError{
        "This command expects a path to a schema and a path to a JSONL "
        "dataset",
        "jsonschema filter path/to/schema.json path/to/dataset.jsonl"};
  }

  validate_http_headers(options);

  const auto &schema_path{options.positional().at(0)};
  const auto &dataset_path_view{options.positional().at(1)};
  const std::filesystem::path dataset_path{dataset_path_view};
  const bool schema_from_stdin{schema_path == "-"};
  const bool dataset_from_stdin{dataset_path_view == "-"};

  check_no_duplicate_stdin(options.positional());

  if ((schema_from_stdin || dataset_from_stdin) &&
      options.contains("resolve") &&
      std::ranges::any_of(options.at("resolve"),
                          [](const auto &value) { return value == "-"; })) {
    throw StdinError("Cannot read from standard input more than once");
  }

  if (!schema_from_stdin && std::filesystem::is_directory(schema_path)) {
    throw sourcemeta::core::IOIsADirectoryError{schema_path};
  }

  if (!dataset_from_stdin) {
    if (std::filesystem::is_directory(dataset_path)) {
      throw sourcemeta::core::IOIsADirectoryError{dataset_path};
    }

    const auto canonical_dataset{
        sourcemeta::core::weakly_canonical(dataset_path)};
    if (!canonical_dataset.generic_string().ends_with(".jsonl.gz") &&
        canonical_dataset.extension() != ".jsonl") {
      throw PositionalArgumentError{
          "The dataset must be a .jsonl or .jsonl.gz file, or '-' for "
          "standard input",
          "jsonschema filter path/to/schema.json path/to/dataset.jsonl"};
    }
  }

  const auto schema_config_base{schema_from_stdin
                                    ? std::filesystem::current_path()
                                    : std::filesystem::path(schema_path)};
  const auto schema_resolution_base{
      schema_from_stdin ? stdin_path() : std::filesystem::path(schema_path)};

  const auto configuration_path{
      find_configuration(options, schema_config_base)};
  const auto &configuration{
      read_configuration(options, configuration_path, schema_config_base)};
  const auto dialect{default_dialect(options, configuration)};

  auto parsed_schema{schema_from_stdin ? read_from_stdin()
                                       : read_file(schema_path)};

  const auto is_openapi{is_openapi_document(parsed_schema.document)};
  const auto display_path{
      schema_from_stdin ? (is_openapi ? openapi_stdin_path() : stdin_path())
                        : schema_resolution_base};

  if (parsed_schema.multidocument) {
    throw MultiDocumentInputError{
        "This command does not support input with multiple documents",
        display_path};
  }

  reject_unsupported_openapi(parsed_schema.document, display_path);

  if (!is_openapi && !parsed_schema.document.is_object() &&
      !parsed_schema.document.is_boolean()) {
    throw NotSchemaError{display_path};
  }

  const auto &custom_resolver{
      resolver(options, options.contains("http"), dialect, configuration)};
  const auto schema_default_id{sourcemeta::jsonschema::default_id(
      schema_resolution_base, schema_from_stdin)};

  const auto schema_template{
      is_openapi
          ? compile_openapi_schema(
                parsed_schema.document, options, custom_resolver, configuration,
                dialect,
                sourcemeta::jsonschema::openapi_default_id(
                    schema_resolution_base, schema_from_stdin),
                display_path, parsed_schema.positions)
          : compile_plain_schema(parsed_schema.document, options,
                                 custom_resolver, dialect, schema_default_id,
                                 display_path, parsed_schema.positions)};

  sourcemeta::blaze::Evaluator evaluator;
  std::size_t empty_datasets{0};

  const auto filter_record = [&](const sourcemeta::core::JSON &document,
                                 const std::size_t) -> void {
    if (evaluator.validate(schema_template, document)) {
      sourcemeta::core::stringify(document, std::cout);
      std::cout << '\n';
      if (dataset_from_stdin) {
        std::cout.flush();
      }
      if (!std::cout) {
        throw std::runtime_error{"Failed to write to standard output"};
      }
    }
  };

  if (dataset_from_stdin) {
    for_each_stdin_jsonl_record(options, empty_datasets, filter_record);
  } else {
    const auto canonical_dataset{
        sourcemeta::core::weakly_canonical(dataset_path)};
    for_each_jsonl_record(canonical_dataset, options, empty_datasets,
                          filter_record);
  }

  report_empty_datasets(empty_datasets);
  std::cout.flush();
  if (!std::cout) {
    throw std::runtime_error{"Failed to write to standard output"};
  }
}
