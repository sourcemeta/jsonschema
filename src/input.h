#ifndef SOURCEMETA_JSONSCHEMA_CLI_INPUT_H_
#define SOURCEMETA_JSONSCHEMA_CLI_INPUT_H_

#include <sourcemeta/blaze/configuration.h>
#include <sourcemeta/core/gzip.h>
#include <sourcemeta/core/io.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonl.h>
#include <sourcemeta/core/jsonpointer.h>
#include <sourcemeta/core/options.h>
#include <sourcemeta/core/text.h>
#include <sourcemeta/core/yaml.h>

#include "configuration.h"
#include "logger.h"

#include <algorithm> // std::ranges::any_of, std::ranges::none_of, std::ranges::sort, std::count
#include <cstddef>       // std::size_t
#include <cstdint>       // std::uint8_t, std::uintptr_t
#include <deque>         // std::deque
#include <filesystem>    // std::filesystem
#include <functional>    // std::ref, std::hash
#include <iostream>      // std::cin
#include <memory>        // std::shared_ptr, std::make_shared
#include <optional>      // std::optional
#include <set>           // std::set
#include <sstream>       // std::ostringstream, std::istringstream
#include <string>        // std::string, std::char_traits
#include <string_view>   // std::string_view
#include <unordered_set> // std::unordered_set
#include <vector>        // std::vector

namespace sourcemeta::jsonschema {

enum class InputRequirement : std::uint8_t { Optional, NonEmpty };

// Whether to collect the metadata that YAML input needs to be written back
// out with the formatting it was read with
enum class InputFormatting : std::uint8_t { Discard, Preserve };

struct InputJSON {
  std::string first;
  std::filesystem::path resolution_base;
  sourcemeta::core::JSON second;
  sourcemeta::core::PointerPositionTracker positions;
  std::size_t index{0};
  bool multidocument{false};
  bool yaml{false};
  bool from_stdin{false};
  std::shared_ptr<std::deque<std::string>> property_storage;
  std::optional<sourcemeta::core::YAMLRoundTrip> roundtrip{std::nullopt};

  auto operator<(const InputJSON &other) const noexcept -> bool {
    return this->first < other.first;
  }
};

inline auto parse_extensions(
    const sourcemeta::core::Options &options,
    const std::optional<sourcemeta::blaze::Configuration> &configuration)
    -> const std::set<std::string> & {
  using CacheKey =
      std::pair<std::uintptr_t, std::optional<std::filesystem::path>>;
  static std::map<CacheKey, std::set<std::string>> cache;

  CacheKey cache_key{reinterpret_cast<std::uintptr_t>(&options),
                     configuration.has_value()
                         ? std::optional{configuration.value().absolute_path}
                         : std::nullopt};

  const auto iterator{cache.find(cache_key)};
  if (iterator != cache.end()) {
    return iterator->second;
  }

  std::set<std::string> result;

  if (options.contains("extension")) {
    for (const auto &extension : options.at("extension")) {
      if (extension.empty() || extension.starts_with('.')) {
        result.emplace(extension);
      } else {
        std::ostringstream normalised_extension;
        normalised_extension << '.' << extension;
        result.emplace(normalised_extension.str());
      }
    }
  }

  if (configuration.has_value()) {
    for (const auto &extension : configuration.value().extension) {
      if (extension.empty() || extension.starts_with('.')) {
        result.emplace(extension);
      } else {
        std::ostringstream normalised_extension;
        normalised_extension << '.' << extension;
        result.emplace(normalised_extension.str());
      }
    }
  }

  for (const auto &extension : result) {
    if (extension.empty()) {
      LOG_WARNING() << "Matching files with no extension\n";
    } else {
      LOG_VERBOSE(options) << "Using extension: " << extension << "\n";
    }
  }

  if (result.empty()) {
    result.insert({".json"});
    result.insert({".yaml"});
    result.insert({".yml"});
  }

  return cache.emplace(std::move(cache_key), std::move(result)).first->second;
}

inline auto parse_ignore(const sourcemeta::core::Options &options)
    -> std::set<std::filesystem::path> {
  std::set<std::filesystem::path> result;

  if (options.contains("ignore")) {
    for (const auto &ignore : options.at("ignore")) {
      const auto canonical{std::filesystem::weakly_canonical(ignore)};
      LOG_VERBOSE(options) << "Ignoring path: \"" << canonical.generic_string()
                           << "\"\n";
      result.insert(canonical);
    }
  }

  return result;
}

inline auto
merge_configuration_ignore(const std::filesystem::path &configuration_path,
                           std::set<std::filesystem::path> &blacklist,
                           const sourcemeta::core::Options &options) -> void {
  const auto &configuration{load_configuration(options, configuration_path)};
  assert(configuration.has_value());
  for (const auto &ignore_path : configuration.value().ignore) {
    LOG_VERBOSE(options) << "Ignoring path from configuration: \""
                         << ignore_path.generic_string() << "\"\n";
    blacklist.insert(ignore_path);
  }
}

template <typename Callback>
inline auto
for_each_stdin_jsonl_record(const sourcemeta::core::Options &options,
                            std::size_t &empty_datasets,
                            const Callback &callback) -> void {
  LOG_VERBOSE(options) << "Interpreting standard input as JSONL\n";
  std::size_t index{0};
  try {
    for (const auto &document : sourcemeta::core::JSONL{std::cin}) {
      callback(document, index);
      index += 1;
    }
  } catch (const sourcemeta::core::JSONParseError &error) {
    throw sourcemeta::core::JSONFileParseError(stdin_path(), error);
  }

  if (index == 0) {
    empty_datasets += 1;
  }
}

template <typename Callback>
inline auto for_each_jsonl_record(const std::filesystem::path &canonical,
                                  const sourcemeta::core::Options &options,
                                  std::size_t &empty_datasets,
                                  const Callback &callback) -> void {
  if (canonical == stdin_path()) {
    for_each_stdin_jsonl_record(options, empty_datasets, callback);
    return;
  }

  const auto canonical_string{canonical.generic_string()};
  if (canonical_string.ends_with(".jsonl.gz")) {
    LOG_VERBOSE(options) << "Interpreting input as GZIP-compressed JSONL: "
                         << canonical_string << "\n";
    std::ifstream stream{sourcemeta::core::canonical(canonical),
                         std::ios::binary};
    stream.exceptions(std::ifstream::badbit);
    std::size_t index{0};
    try {
      for (const auto &document : sourcemeta::core::JSONL{
               stream, sourcemeta::core::JSONL::Mode::GZIP}) {
        callback(document, index);
        index += 1;
      }
    } catch (const sourcemeta::core::GZIPError &error) {
      throw sourcemeta::core::FileError<sourcemeta::core::GZIPError>(canonical,
                                                                     error);
    } catch (const sourcemeta::core::JSONParseError &error) {
      throw sourcemeta::core::JSONFileParseError(canonical, error);
    }

    if (index == 0) {
      empty_datasets += 1;
    }
    return;
  }

  LOG_VERBOSE(options) << "Interpreting input as JSONL: " << canonical_string
                       << "\n";
  auto stream{sourcemeta::core::read_file(canonical)};
  std::size_t index{0};
  try {
    for (const auto &document : sourcemeta::core::JSONL{stream}) {
      callback(document, index);
      index += 1;
    }
  } catch (const sourcemeta::core::JSONParseError &error) {
    throw sourcemeta::core::JSONFileParseError(canonical, error);
  }

  if (index == 0) {
    empty_datasets += 1;
  }
}

namespace {

struct ParsedJSON {
  sourcemeta::core::JSON document;
  sourcemeta::core::PointerPositionTracker positions;
  std::shared_ptr<std::deque<std::string>> property_storage;
  bool yaml{false};
  bool multidocument{false};
  std::optional<sourcemeta::core::YAMLRoundTrip> roundtrip{std::nullopt};
};

struct MultiDocEntry {
  sourcemeta::core::JSON document;
  sourcemeta::core::PointerPositionTracker positions;
  std::shared_ptr<std::deque<std::string>> property_storage;
  std::optional<sourcemeta::core::YAMLRoundTrip> roundtrip{std::nullopt};
};

inline auto
make_position_callback(sourcemeta::core::PointerPositionTracker &tracker,
                       std::shared_ptr<std::deque<std::string>> &storage)
    -> sourcemeta::core::JSON::ParseCallback {
  return
      [&tracker, &storage](const sourcemeta::core::JSON::ParsePhase phase,
                           const sourcemeta::core::JSON::Type type,
                           const std::uint64_t line, const std::uint64_t column,
                           const sourcemeta::core::JSON::ParseContext context,
                           const std::size_t index,
                           const sourcemeta::core::JSON::String &property) {
        storage->emplace_back(property);
        tracker(phase, type, line, column, context, index, storage->back());
      };
}

inline auto
make_position_callback(sourcemeta::core::PointerPositionTracker &tracker,
                       std::shared_ptr<std::deque<std::string>> &storage,
                       const std::uint64_t line_offset)
    -> sourcemeta::core::JSON::ParseCallback {
  return [&tracker, &storage,
          line_offset](const sourcemeta::core::JSON::ParsePhase phase,
                       const sourcemeta::core::JSON::Type type,
                       const std::uint64_t line, const std::uint64_t column,
                       const sourcemeta::core::JSON::ParseContext context,
                       const std::size_t index,
                       const sourcemeta::core::JSON::String &property) {
    storage->emplace_back(property);
    tracker(phase, type, line + line_offset, column, context, index,
            storage->back());
  };
}

// RFC 8259 Section 2: "ws = *( %x20 / %x09 / %x0A / %x0D )", which is narrower
// than the ASCII whitespace that sourcemeta::core::trim strips by default
inline auto is_json_whitespace(const char character) noexcept -> bool {
  return character == ' ' || character == '\t' || character == '\n' ||
         character == '\r';
}

// Whether the buffer the stream reads from carries nothing but JSON whitespace
// past the point the parser stopped at
inline auto at_end_of_stream(const std::string &input, std::istream &stream)
    -> bool {
  const auto consumed{stream.tellg()};
  if (consumed < 0) {
    return false;
  }

  const auto offset{static_cast<std::size_t>(consumed)};
  return offset >= input.size() ||
         sourcemeta::core::strip_left(std::string_view{input}.substr(offset),
                                      is_json_whitespace)
             .empty();
}

// The same question of a stream whose input was never kept around, which is
// how a file answers it without being held in memory a second time. Reading
// stops at the first character that counts rather than walking to the end
inline auto at_end_of_stream(std::istream &stream) -> bool {
  if (stream.tellg() < 0) {
    return false;
  }

  for (auto character{stream.get()}; character != std::char_traits<char>::eof();
       character = stream.get()) {
    if (!is_json_whitespace(static_cast<char>(character))) {
      return false;
    }
  }

  return true;
}

// Parse every YAML document the input holds, keeping line numbers running
// across the documents that follow the first
inline auto read_yaml_documents(const std::string &input,
                                const InputFormatting formatting)
    -> std::vector<MultiDocEntry> {
  std::vector<MultiDocEntry> documents;
  std::istringstream stream{input};
  std::uint64_t line_offset{0};
  std::size_t consumed{0};

  while (stream.peek() != std::char_traits<char>::eof()) {
    sourcemeta::core::PointerPositionTracker positions;
    auto property_storage = std::make_shared<std::deque<std::string>>();
    const auto callback{
        make_position_callback(positions, property_storage, line_offset)};
    sourcemeta::core::JSON document{sourcemeta::core::JSON{nullptr}};
    std::optional<sourcemeta::core::YAMLRoundTrip> roundtrip{std::nullopt};

    if (formatting == InputFormatting::Preserve) {
      sourcemeta::core::parse_yaml(stream, roundtrip.emplace(), document,
                                   callback);
    } else {
      sourcemeta::core::parse_yaml(stream, document, callback);
    }

    documents.push_back({.document = std::move(document),
                         .positions = std::move(positions),
                         .property_storage = std::move(property_storage),
                         .roundtrip = std::move(roundtrip)});

    // A document that carries no values reports no lines of its own, so the
    // lines it occupies are counted from the input it consumed
    const auto position{stream.tellg()};
    const auto offset{position < 0 ? input.size()
                                   : static_cast<std::size_t>(position)};
    line_offset += static_cast<std::uint64_t>(
        std::count(input.cbegin() + static_cast<std::ptrdiff_t>(consumed),
                   input.cbegin() + static_cast<std::ptrdiff_t>(offset), '\n'));
    consumed = offset;
  }

  return documents;
}

struct ParsedYAML {
  std::optional<sourcemeta::core::YAMLRoundTrip> roundtrip{std::nullopt};
  bool multidocument{false};
};

// A document read off a stream, keeping what it takes to write the input back
// out unless the caller says it does not need it
inline auto
parse_yaml_stream(const std::filesystem::path &path, std::istream &stream,
                  sourcemeta::core::JSON &output,
                  const sourcemeta::core::JSON::ParseCallback &callback,
                  const InputFormatting formatting)
    -> std::optional<sourcemeta::core::YAMLRoundTrip> {
  try {
    if (formatting == InputFormatting::Discard) {
      sourcemeta::core::parse_yaml(stream, output, callback);
      return std::nullopt;
    }

    sourcemeta::core::YAMLRoundTrip roundtrip;
    sourcemeta::core::parse_yaml(stream, roundtrip, output, callback);
    return roundtrip;
  } catch (const sourcemeta::core::YAMLParseError &error) {
    throw sourcemeta::core::YAMLFileParseError{path, error};
  }
}

inline auto
read_yaml_file(const std::filesystem::path &path,
               sourcemeta::core::JSON &output,
               const sourcemeta::core::JSON::ParseCallback &callback,
               const InputFormatting formatting) -> ParsedYAML {
  // A file that holds more than one document is still valid YAML, so the
  // caller gets to report that rather than a parse error. Reading a document
  // at a time is what leaves the rest of the stream to say so with, as the
  // readers that take the whole input stop at the first document without a
  // word about what follows it
  //
  // Only a regular file can be read back from where the first document ended.
  // Anything else, a named pipe above all, gives up its position the moment it
  // is read, so the input is kept around to ask what follows with
  if (!std::filesystem::is_regular_file(path)) {
    const auto input{sourcemeta::core::read_file_to_string(path)};
    std::istringstream stream{input};
    auto roundtrip{
        parse_yaml_stream(path, stream, output, callback, formatting)};
    return {.roundtrip = std::move(roundtrip),
            .multidocument = !at_end_of_stream(input, stream)};
  }

  auto stream{sourcemeta::core::read_file(path)};
  auto roundtrip{parse_yaml_stream(path, stream, output, callback, formatting)};
  return {.roundtrip = std::move(roundtrip),
          .multidocument = !at_end_of_stream(stream)};
}

inline auto
read_file(const std::filesystem::path &path,
          const InputFormatting formatting = InputFormatting::Discard)
    -> ParsedJSON {
  const auto extension{path.extension()};
  sourcemeta::core::PointerPositionTracker positions;
  auto property_storage = std::make_shared<std::deque<std::string>>();
  sourcemeta::core::JSON document{sourcemeta::core::JSON{nullptr}};

  if (extension == ".yaml" || extension == ".yml") {
    auto callback = make_position_callback(positions, property_storage);
    auto parsed{read_yaml_file(path, document, callback, formatting)};
    return {.document = std::move(document),
            .positions = std::move(positions),
            .property_storage = std::move(property_storage),
            .yaml = true,
            .multidocument = parsed.multidocument,
            .roundtrip = std::move(parsed.roundtrip)};
  }

  if (extension == ".json") {
    auto callback = make_position_callback(positions, property_storage);
    sourcemeta::core::read_json(path, document, callback);
    return {.document = std::move(document),
            .positions = std::move(positions),
            .property_storage = std::move(property_storage)};
  }

  try {
    auto callback = make_position_callback(positions, property_storage);
    sourcemeta::core::read_json(path, document, callback);
    return {.document = std::move(document),
            .positions = std::move(positions),
            .property_storage = std::move(property_storage)};
  } catch (const sourcemeta::core::JSONParseError &) {
    sourcemeta::core::PointerPositionTracker yaml_positions;
    auto yaml_property_storage = std::make_shared<std::deque<std::string>>();
    auto callback =
        make_position_callback(yaml_positions, yaml_property_storage);
    auto parsed{read_yaml_file(path, document, callback, formatting)};
    return {.document = std::move(document),
            .positions = std::move(yaml_positions),
            .property_storage = std::move(yaml_property_storage),
            .yaml = true,
            .multidocument = parsed.multidocument,
            .roundtrip = std::move(parsed.roundtrip)};
  }
}

// Read standard input as the one or more YAML documents it holds, reporting
// the JSON error that sent us here if it cannot be read that way either
inline auto read_stdin_yaml(const std::string &input,
                            const sourcemeta::core::JSONParseError &json_error,
                            const InputFormatting formatting)
    -> std::vector<ParsedJSON> {
  std::vector<MultiDocEntry> documents;

  try {
    documents = read_yaml_documents(input, formatting);
  } catch (...) {
    throw sourcemeta::core::JSONFileParseError(stdin_path(), json_error);
  }

  if (documents.empty()) {
    throw sourcemeta::core::JSONFileParseError(stdin_path(), json_error);
  }

  std::vector<ParsedJSON> result;
  result.reserve(documents.size());
  for (auto &entry : documents) {
    result.push_back({.document = std::move(entry.document),
                      .positions = std::move(entry.positions),
                      .property_storage = std::move(entry.property_storage),
                      .yaml = true,
                      .roundtrip = std::move(entry.roundtrip)});
  }

  return result;
}

// Read every document the given standard input buffer holds, trying JSON
// first, then JSONL for input that carries more than one JSON document, and
// finally YAML
inline auto read_stdin_documents(const std::string &input,
                                 const InputFormatting formatting)
    -> std::vector<ParsedJSON> {
  std::istringstream json_stream{input};
  sourcemeta::core::PointerPositionTracker positions;
  auto property_storage = std::make_shared<std::deque<std::string>>();
  sourcemeta::core::JSON document{sourcemeta::core::JSON{nullptr}};
  auto callback = make_position_callback(positions, property_storage);

  try {
    sourcemeta::core::parse_json(json_stream, document, callback);
  } catch (const sourcemeta::core::JSONParseError &json_error) {
    return read_stdin_yaml(input, json_error, formatting);
  }

  if (at_end_of_stream(input, json_stream)) {
    std::vector<ParsedJSON> result;
    result.push_back({.document = std::move(document),
                      .positions = std::move(positions),
                      .property_storage = std::move(property_storage)});
    return result;
  }

  // Standard input that carries more than one JSON document is JSONL, unless
  // what follows the first document only reads as YAML, as a YAML stream may
  // open with a document that is JSON and separate the rest with markers
  std::vector<ParsedJSON> result;
  std::istringstream jsonl_stream{input};
  try {
    for (const auto &entry : sourcemeta::core::JSONL{jsonl_stream}) {
      // TODO: Get real positions for JSONL
      sourcemeta::core::PointerPositionTracker jsonl_positions;
      result.push_back({.document = entry,
                        .positions = std::move(jsonl_positions),
                        .property_storage = {}});
    }
  } catch (const sourcemeta::core::JSONParseError &error) {
    return read_stdin_yaml(input, error, formatting);
  }

  return result;
}

// Standard input can only be consumed once, so what it held is kept for
// whoever reads it next, as every reader of it has to see what the first of
// them saw
inline auto stdin_contents() -> const std::string & {
  static const std::string CONTENTS{sourcemeta::core::read_stdin()};
  return CONTENTS;
}

// Read the single document standard input is expected to hold
inline auto
read_from_stdin(std::string *raw_input = nullptr,
                const InputFormatting formatting = InputFormatting::Discard)
    -> ParsedJSON {
  const auto &input{stdin_contents()};
  if (raw_input != nullptr) {
    *raw_input = input;
  }

  auto documents{read_stdin_documents(input, formatting)};
  assert(!documents.empty());
  if (documents.size() > 1) {
    throw MultiDocumentInputError{"This command does not support reading "
                                  "multiple documents from standard input",
                                  stdin_path()};
  }

  return std::move(documents.front());
}

inline auto is_jsonl_path(const std::filesystem::path &path) -> bool {
  return path.generic_string().ends_with(".jsonl.gz") ||
         path.extension() == ".jsonl";
}

template <typename Sink>
inline auto stream_jsonl_file(const std::filesystem::path &canonical,
                              const sourcemeta::core::Options &options,
                              std::size_t &empty_datasets, const Sink &sink)
    -> void {
  const auto canonical_string{canonical.generic_string()};
  for_each_jsonl_record(
      canonical, options, empty_datasets,
      [&canonical, &canonical_string,
       &sink](const sourcemeta::core::JSON &document, const std::size_t index) {
        // TODO: Get real positions for JSONL
        sourcemeta::core::PointerPositionTracker positions;
        sink(InputJSON{.first = canonical_string,
                       .resolution_base = canonical,
                       .second = document,
                       .positions = std::move(positions),
                       .index = index,
                       .multidocument = true,
                       .property_storage = {}});
      });
}

inline auto
handle_input_file(const std::filesystem::path &canonical,
                  std::vector<sourcemeta::jsonschema::InputJSON> &result,
                  const sourcemeta::core::Options &options,
                  const InputFormatting formatting, std::size_t &empty_datasets)
    -> void {
  const auto canonical_string{canonical.generic_string()};
  if (is_jsonl_path(canonical)) {
    stream_jsonl_file(
        canonical, options, empty_datasets,
        [&result](InputJSON &&entry) { result.push_back(std::move(entry)); });
  } else if (canonical.extension() == ".yaml" ||
             canonical.extension() == ".yml") {
    if (std::filesystem::is_empty(canonical)) {
      return;
    }
    std::vector<MultiDocEntry> documents;
    try {
      documents = read_yaml_documents(
          sourcemeta::core::read_file_to_string(canonical), formatting);
    } catch (const sourcemeta::core::YAMLParseError &error) {
      throw sourcemeta::core::YAMLFileParseError{canonical, error};
    }

    if (documents.size() > 1) {
      LOG_VERBOSE(options) << "Interpreting input as YAML multi-document: "
                           << canonical_string << "\n";
      std::size_t index{0};
      for (auto &entry : documents) {
        result.push_back({.first = canonical_string,
                          .resolution_base = canonical,
                          .second = std::move(entry.document),
                          .positions = std::move(entry.positions),
                          .index = index,
                          .multidocument = true,
                          .yaml = true,
                          .property_storage = std::move(entry.property_storage),
                          .roundtrip = std::move(entry.roundtrip)});
        index += 1;
      }
    } else if (documents.size() == 1) {
      result.push_back(
          {.first = canonical_string,
           .resolution_base = canonical,
           .second = std::move(documents.front().document),
           .positions = std::move(documents.front().positions),
           .yaml = true,
           .property_storage = std::move(documents.front().property_storage),
           .roundtrip = std::move(documents.front().roundtrip)});
    }
  } else {
    if (std::filesystem::is_regular_file(canonical) &&
        std::filesystem::is_empty(canonical)) {
      return;
    }
    // TODO: Print a verbose message for what is getting parsed
    auto parsed{read_file(canonical, formatting)};
    result.push_back({.first = canonical_string,
                      .resolution_base = canonical,
                      .second = std::move(parsed.document),
                      .positions = std::move(parsed.positions),
                      .multidocument = parsed.multidocument,
                      .yaml = parsed.yaml,
                      .property_storage = std::move(parsed.property_storage),
                      .roundtrip = std::move(parsed.roundtrip)});
  }
}

// Which files an argument names, without reading any of them. Every way of
// taking input settles this the same way, so that what gets taken in cannot
// depend on how it is then read
inline auto collect_json_paths(const std::filesystem::path &entry_path,
                               const std::set<std::filesystem::path> &blacklist,
                               const std::set<std::string> &extensions,
                               std::vector<std::filesystem::path> &result)
    -> void {
  if (std::filesystem::is_directory(entry_path)) {
    for (const auto &entry :
         std::filesystem::recursive_directory_iterator{entry_path}) {
      auto canonical{sourcemeta::core::weakly_canonical(entry.path())};
      if (!std::filesystem::is_directory(entry) &&
          std::ranges::any_of(extensions,
                              [&canonical](const auto &extension) {
                                return extension.empty()
                                           ? !canonical.has_extension()
                                           : canonical.string().ends_with(
                                                 extension);
                              }) &&
          std::ranges::none_of(blacklist, [&canonical](const auto &prefix) {
            return sourcemeta::core::is_under_path(canonical, prefix);
          })) {
        if (std::filesystem::is_empty(canonical)) {
          continue;
        }

        result.push_back(std::move(canonical));
      }
    }

    return;
  }

  auto canonical{sourcemeta::core::weakly_canonical(entry_path)};
  if (std::ranges::none_of(blacklist, [&canonical](const auto &prefix) {
        return sourcemeta::core::is_under_path(canonical, prefix);
      })) {
    result.push_back(std::move(canonical));
  }
}

inline auto
handle_json_entry(const std::filesystem::path &entry_path,
                  const std::set<std::filesystem::path> &blacklist,
                  const std::set<std::string> &extensions,
                  std::vector<sourcemeta::jsonschema::InputJSON> &result,
                  const sourcemeta::core::Options &options,
                  const InputFormatting formatting, std::size_t &empty_datasets)
    -> void {
  if (entry_path == "-") {
    auto documents{read_stdin_documents(stdin_contents(), formatting)};
    assert(!documents.empty());
    const auto path{stdin_path()};
    const auto multidocument{documents.size() > 1};

    if (multidocument) {
      LOG_VERBOSE(options)
          << (documents.front().yaml
                  ? "Interpreting standard input as YAML multi-document\n"
                  : "Interpreting standard input as JSONL\n");
    }

    std::size_t index{0};
    for (auto &document : documents) {
      result.push_back(
          {.first = std::string{STDIN_DEFAULT_ID},
           .resolution_base = path,
           .second = std::move(document.document),
           .positions = std::move(document.positions),
           .index = index,
           .multidocument = multidocument,
           .yaml = document.yaml,
           .from_stdin = true,
           .property_storage = std::move(document.property_storage),
           .roundtrip = std::move(document.roundtrip)});
      index += 1;
    }

    return;
  }

  std::vector<std::filesystem::path> paths;
  collect_json_paths(entry_path, blacklist, extensions, paths);
  for (const auto &path : paths) {
    handle_input_file(path, result, options, formatting, empty_datasets);
  }
}

} // namespace

inline auto
check_no_duplicate_stdin(const std::vector<std::string_view> &arguments)
    -> void {
  if (std::count(arguments.cbegin(), arguments.cend(), "-") > 1) {
    throw StdinError("Cannot read from standard input more than once");
  }
}

// The ignore rules every argument contributes, settled before any of them is
// taken in, as what one argument's configuration ignores holds for all of them
inline auto accumulate_ignore(const std::vector<std::string_view> &arguments,
                              const sourcemeta::core::Options &options)
    -> std::set<std::filesystem::path> {
  auto blacklist{parse_ignore(options)};
  std::unordered_set<std::string> seen_configurations;
  for (const auto &argument : arguments) {
    // Skip stdin when looking for configurations
    if (argument == "-") {
      continue;
    }

    const auto argument_path{
        sourcemeta::core::weakly_canonical(std::filesystem::path{argument})};
    const auto configuration_path{
        find_configuration(options, std::filesystem::is_directory(argument_path)
                                        ? argument_path
                                        : argument_path.parent_path())};
    if (configuration_path.has_value() &&
        seen_configurations.insert(configuration_path.value().string())
            .second) {
      merge_configuration_ignore(configuration_path.value(), blacklist,
                                 options);
    }
  }

  return blacklist;
}

// The extensions in force for one argument, which its own configuration
// settles
inline auto argument_extensions(const std::string_view argument,
                                const sourcemeta::core::Options &options)
    -> const std::set<std::string> & {
  std::optional<std::filesystem::path> configuration_path{std::nullopt};
  if (argument != "-") {
    const auto argument_path{
        sourcemeta::core::weakly_canonical(std::filesystem::path{argument})};
    configuration_path =
        find_configuration(options, std::filesystem::is_directory(argument_path)
                                        ? argument_path
                                        : argument_path.parent_path());
  }

  return parse_extensions(options,
                          load_configuration(options, configuration_path));
}

inline auto for_each_json(const std::vector<std::string_view> &arguments,
                          const sourcemeta::core::Options &options,
                          const InputRequirement requirement,
                          const InputFormatting formatting,
                          std::size_t &empty_datasets)
    -> std::vector<InputJSON> {
  check_no_duplicate_stdin(arguments);

  std::vector<InputJSON> result;

  if (arguments.empty()) {
    auto blacklist{parse_ignore(options)};
    const auto current_path{std::filesystem::current_path()};
    const auto configuration_path{find_configuration(options, current_path)};
    const auto &configuration{read_configuration(options, configuration_path)};

    const auto &scan_path = configuration.has_value()
                                ? configuration.value().absolute_path
                                : current_path;

    if (!configuration_path.has_value()) {
      LOG_WARNING()
          << "Recursively processing every file in "
          << sourcemeta::core::weakly_canonical(current_path).generic_string()
          << " as no input was provided\n";
    } else if (configuration.has_value() &&
               !configuration.value().absolute_path_explicit) {
      LOG_WARNING()
          << "Recursively processing every file in "
          << sourcemeta::core::weakly_canonical(scan_path).generic_string()
          << " as the configuration file does not set an explicit path\n";
    }

    if (configuration_path.has_value()) {
      merge_configuration_ignore(configuration_path.value(), blacklist,
                                 options);
    }

    const auto extensions{parse_extensions(options, configuration)};

    handle_json_entry(scan_path, blacklist, extensions, result, options,
                      formatting, empty_datasets);
    if (result.empty() && requirement == InputRequirement::NonEmpty) {
      throw sourcemeta::core::FileError<NoInputFilesError>(scan_path);
    }

    std::ranges::sort(result, [](const auto &left, const auto &right) {
      return left < right;
    });
  } else {
    const auto blacklist{accumulate_ignore(arguments, options)};
    for (const auto &entry : arguments) {
      const auto &extensions{argument_extensions(entry, options)};
      const auto before{result.size()};
      handle_json_entry(entry, blacklist, extensions, result, options,
                        formatting, empty_datasets);
      std::ranges::sort(
          result.begin() + static_cast<std::ptrdiff_t>(before), result.end(),
          [](const auto &left, const auto &right) { return left < right; });
    }

    if (result.empty() && requirement == InputRequirement::NonEmpty) {
      throw sourcemeta::core::FileError<NoInputFilesError>(
          std::filesystem::path{arguments.front()});
    }
  }

  return result;
}

// An empty dataset is only worth a word of its own when nothing else reports
// it. A caller that requires input already fails with a missing input error
// naming the very same file, while one that does not would otherwise go
// through the motions in silence
inline auto report_empty_datasets(const std::size_t empty_datasets) -> void {
  for (std::size_t index = 0; index < empty_datasets; index++) {
    LOG_WARNING() << "The JSONL file is empty\n";
  }
}

// Take in each input one at a time, so that what is held at once is one
// document rather than every one of them. This is what lets a resolution
// context be built over a large directory without holding all of it, as an
// input that nothing goes on to name is read for what it declares and then let
// go. Standard input is the exception, as there is no reading it back, so
// whoever takes it is the one that keeps it
template <typename Sink>
inline auto
for_each_json_streaming(const std::vector<std::string_view> &arguments,
                        const sourcemeta::core::Options &options,
                        const Sink &sink) -> void {
  check_no_duplicate_stdin(arguments);
  const auto blacklist{accumulate_ignore(arguments, options)};
  std::size_t empty_datasets{0};

  for (const auto &argument : arguments) {
    const auto &extensions{argument_extensions(argument, options)};

    if (argument == "-") {
      std::vector<InputJSON> entries;
      handle_json_entry(argument, blacklist, extensions, entries, options,
                        InputFormatting::Discard, empty_datasets);
      for (auto &entry : entries) {
        sink(std::move(entry));
      }

      continue;
    }

    std::vector<std::filesystem::path> paths;
    collect_json_paths(std::filesystem::path{argument}, blacklist, extensions,
                       paths);
    // The order the whole-vector form settles on, which it reaches by sorting
    // what it has read rather than what it is about to read
    std::ranges::sort(paths, [](const auto &left, const auto &right) {
      return left.generic_string() < right.generic_string();
    });

    for (const auto &path : paths) {
      if (is_jsonl_path(path)) {
        stream_jsonl_file(path, options, empty_datasets, sink);
        continue;
      }

      std::vector<InputJSON> entries;
      handle_input_file(path, entries, options, InputFormatting::Discard,
                        empty_datasets);
      for (auto &entry : entries) {
        sink(std::move(entry));
      }
    }
  }

  report_empty_datasets(empty_datasets);
}

inline auto for_each_json(const std::vector<std::string_view> &arguments,
                          const sourcemeta::core::Options &options,
                          const InputRequirement requirement,
                          const InputFormatting formatting)
    -> std::vector<InputJSON> {
  std::size_t empty_datasets{0};
  auto result{for_each_json(arguments, options, requirement, formatting,
                            empty_datasets)};
  if (!result.empty() || requirement != InputRequirement::NonEmpty) {
    report_empty_datasets(empty_datasets);
  }

  return result;
}

inline auto for_each_json(const std::vector<std::string_view> &arguments,
                          const sourcemeta::core::Options &options,
                          const InputRequirement requirement)
    -> std::vector<InputJSON> {
  return for_each_json(arguments, options, requirement,
                       InputFormatting::Discard);
}

inline auto
for_each_json(const std::vector<std::string_view> &arguments,
              const sourcemeta::core::Options &options,
              const InputFormatting formatting = InputFormatting::Discard)
    -> std::vector<InputJSON> {
  return for_each_json(arguments, options, InputRequirement::Optional,
                       formatting);
}

inline auto for_each_json(const sourcemeta::core::Options &options,
                          const InputRequirement requirement)
    -> std::vector<InputJSON> {
  return for_each_json(options.positional(), options, requirement,
                       InputFormatting::Discard);
}

inline auto
for_each_json(const sourcemeta::core::Options &options,
              const InputFormatting formatting = InputFormatting::Discard)
    -> std::vector<InputJSON> {
  return for_each_json(options.positional(), options,
                       InputRequirement::Optional, formatting);
}

} // namespace sourcemeta::jsonschema

#endif
