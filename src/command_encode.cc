#include <sourcemeta/blaze/binpack.h>
#include <sourcemeta/core/io.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonl.h>
#include <sourcemeta/core/jsonschema.h>
#include <sourcemeta/core/yaml.h>

#include "command.h"
#include "configuration.h"
#include "error.h"
#include "input.h"
#include "logger.h"
#include "resolver.h"
#include "utils.h"

#include <filesystem> // std::filesystem
#include <fstream>    // std::ofstream
#include <print>      // std::println

auto sourcemeta::jsonschema::encode(const sourcemeta::core::Options &options)
    -> void {
  if (options.positional().size() < 2) {
    throw PositionalArgumentError{
        "This command expects a path to a JSON document and an output path",
        "jsonschema encode path/to/document.json path/to/output.binpack"};
  }

  validate_http_headers(options);

  // TODO: Take a real schema as argument
  auto schema{sourcemeta::core::parse_json(R"JSON({
    "$schema": "https://json-schema.org/draft/2020-12/schema"
  })JSON")};

  const auto configuration_path{
      find_configuration(options, options.positional().front())};
  const auto &configuration{read_configuration(options, configuration_path)};
  const auto dialect{default_dialect(options, configuration)};
  const auto &custom_resolver{
      resolver(options, options.contains("http"), dialect, configuration)};

  sourcemeta::blaze::binpack_compile(schema, sourcemeta::core::schema_walker,
                                     custom_resolver);
  const auto encoding{sourcemeta::blaze::binpack_load(schema)};

  const std::filesystem::path document{options.positional().front()};
  const auto original_size{std::filesystem::file_size(document)};
  std::println(stderr, "original file size: {} bytes", original_size);

  if (document.extension() == ".jsonl") {
    LOG_VERBOSE(options)
        << "Interpreting input as JSONL: "
        << sourcemeta::core::weakly_canonical(document).generic_string()
        << "\n";

    auto stream{sourcemeta::core::read_file(document)};
    std::ofstream output_stream(
        sourcemeta::core::weakly_canonical(options.positional().at(1)),
        std::ios::binary);
    output_stream.exceptions(std::ios_base::badbit);
    sourcemeta::blaze::BinPackEncoder encoder{output_stream};
    std::size_t count{0};
    for (const auto &entry : sourcemeta::core::JSONL{stream}) {
      LOG_VERBOSE(options) << "Encoding entry #" << count << "\n";
      encoder.write(entry, encoding);
      count += 1;
    }

    output_stream.flush();
    const auto total_size{static_cast<std::uint64_t>(output_stream.tellp())};
    output_stream.close();
    std::println(stderr, "encoded file size: {} bytes", total_size);
    if (original_size != 0) {
      std::println(stderr, "compression ratio: {}%",
                   total_size * 100 / original_size);
    } else {
      std::println(stderr, "compression ratio: 0 bytes");
    }
  } else {
    auto parsed{read_file(options.positional().front())};
    if (parsed.multidocument) {
      throw MultiDocumentInputError{
          "This command does not support input with multiple documents",
          options.positional().front()};
    }

    const auto entry{std::move(parsed.document)};
    std::ofstream output_stream(
        sourcemeta::core::weakly_canonical(options.positional().at(1)),
        std::ios::binary);
    output_stream.exceptions(std::ios_base::badbit);
    sourcemeta::blaze::BinPackEncoder encoder{output_stream};
    encoder.write(entry, encoding);
    output_stream.flush();
    const auto total_size{static_cast<std::uint64_t>(output_stream.tellp())};
    output_stream.close();
    std::println(stderr, "encoded file size: {} bytes", total_size);
    if (original_size != 0) {
      std::println(stderr, "compression ratio: {}%",
                   total_size * 100 / original_size);
    } else {
      std::println(stderr, "compression ratio: 0 bytes");
    }
  }
}
