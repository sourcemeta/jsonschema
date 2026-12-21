#include <sourcemeta/core/io.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonschema.h>

#include "command.h"
#include "configuration.h"
#include "error.h"
#include "logger.h"
#include "print.h"
#include "resolver.h"

#include <array>       // std::to_array
#include <cassert>     // assert
#include <cstdint>     // std::uint8_t
#include <filesystem>  // std::filesystem
#include <iostream>    // std::cerr, std::cout
#include <optional>    // std::optional
#include <ostream>     // std::ostream
#include <string>      // std::string
#include <string_view> // std::string_view
#include <utility>     // std::move, std::to_underlying

namespace {

using sourcemeta::core::TerminalStyle;

constexpr auto PROGRESS_STYLE{TerminalStyle::Bold | TerminalStyle::Cyan};
constexpr auto SUCCESS_STYLE{TerminalStyle::Bold | TerminalStyle::Green};
constexpr auto WARNING_STYLE{TerminalStyle::Bold | TerminalStyle::Yellow};
constexpr auto FAILURE_STYLE{TerminalStyle::Bold | TerminalStyle::Red};

auto padded_label(const std::string_view label,
                  const sourcemeta::core::TerminalStyle style =
                      sourcemeta::core::TerminalStyle::None) -> std::string {
  assert(label.size() <= 14);
  auto result{sourcemeta::jsonschema::paint(
      label, style, sourcemeta::core::TerminalStream::Stderr)};
  result.append(14 - label.size(), ' ');
  result += " : ";
  return result;
}

auto atomic_write_json(const std::filesystem::path &path,
                       const sourcemeta::core::JSON &document) -> void {
  sourcemeta::core::atomic_write_file(
      path, [&document](std::ostream &stream) -> void {
        sourcemeta::core::prettify(document, stream);
        stream << "\n";
      });
}

auto dependency_fetch(const sourcemeta::core::Options &options,
                      const std::filesystem::path &configuration_path,
                      std::string_view uri) -> sourcemeta::core::JSON {
  auto result{sourcemeta::jsonschema::fetch_schema(options, uri, true, true)};
  if (result.has_value()) {
    return std::move(result).to_owned();
  }

  throw sourcemeta::core::FileError<sourcemeta::core::SchemaResolutionError>(
      configuration_path,
      sourcemeta::core::StaticString{"Could not resolve schema"}, uri);
}

auto dependency_resolve(const sourcemeta::core::Options &options,
                        const sourcemeta::blaze::Configuration &configuration,
                        std::string_view identifier)
    -> sourcemeta::core::SchemaResolverResult {
  const std::string string_identifier{identifier};

  const auto mapped{sourcemeta::jsonschema::resolve_map_uri(configuration,
                                                            string_identifier)};
  if (mapped.has_value()) {
    try {
      auto result{
          sourcemeta::jsonschema::fetch_schema(options, mapped.value())};
      if (result.has_value()) {
        return result;
      }
    } catch (...) {
      sourcemeta::jsonschema::LOG_DEBUG(options)
          << "Falling back after failing to fetch mapped URI: "
          << mapped.value() << "\n";
    }
  }

  for (const auto &[dependency_uri, dependency_path] :
       configuration.dependencies) {
    if (dependency_uri == string_identifier &&
        std::filesystem::exists(dependency_path)) {
      return sourcemeta::core::read_json(dependency_path);
    }
  }

  try {
    return sourcemeta::jsonschema::fetch_schema(options, identifier);
  } catch (...) {
    return std::nullopt;
  }
}

auto emit_debug(const sourcemeta::core::Options &options,
                const sourcemeta::blaze::Configuration::FetchEvent &event)
    -> void {
  if (!options.contains("debug")) {
    return;
  }

  using Type = sourcemeta::blaze::Configuration::FetchEvent::Type;
  static constexpr auto TYPE_NAMES{std::to_array<std::string_view>(
      {"fetch/start", "fetch/end", "bundle/start", "bundle/end", "write/start",
       "write/end", "verify/start", "verify/end", "up-to-date", "file-missing",
       "orphaned", "mismatched", "path-mismatch", "untracked", "error"})};
  static_assert(TYPE_NAMES.size() == std::to_underlying(Type::Error) + 1);
  const auto type_index{std::to_underlying(event.type)};
  std::cerr << "debug: " << TYPE_NAMES[type_index] << ": " << event.uri << " ("
            << (event.index + 1) << "/" << event.total << ")";
  if (!event.path.empty()) {
    std::cerr << " -> " << event.path.generic_string();
  }
  std::cerr << "\n";
}

auto emit_json(sourcemeta::core::JSON &events_array,
               const std::string_view type, const std::string_view key,
               const std::string_view value) -> void {
  auto json_event{sourcemeta::core::JSON::make_object()};
  json_event.assign("type", sourcemeta::core::JSON{type});
  json_event.assign(key, sourcemeta::core::JSON{value});
  events_array.push_back(std::move(json_event));
}

auto output_json(sourcemeta::core::JSON &events_array) -> void {
  auto result{sourcemeta::core::JSON::make_object()};
  result.assign("events", std::move(events_array));
  sourcemeta::core::prettify(result, std::cout);
  std::cout << "\n";
}

auto existing_configuration_path(
    const std::optional<std::filesystem::path> &given)
    -> std::optional<std::filesystem::path> {
  if (!given.has_value()) {
    return sourcemeta::blaze::Configuration::find(
        std::filesystem::current_path());
  }

  if (std::filesystem::is_regular_file(given.value())) {
    return given;
  }

  return std::nullopt;
}

enum class OrphanedBehavior : std::uint8_t { Delete, Error };

auto write_dependency(const std::filesystem::path &path,
                      const sourcemeta::core::JSON &document) -> void {
  std::filesystem::create_directories(path.parent_path());
  atomic_write_json(path, document);
}

auto make_fetcher(const sourcemeta::core::Options &options,
                  const std::filesystem::path &configuration_path)
    -> sourcemeta::blaze::Configuration::FetchCallback {
  return [&options,
          &configuration_path](std::string_view uri) -> sourcemeta::core::JSON {
    return dependency_fetch(options, configuration_path, uri);
  };
}

auto make_resolver(const sourcemeta::core::Options &options,
                   const sourcemeta::blaze::Configuration &configuration)
    -> sourcemeta::core::SchemaResolver {
  return [&options, &configuration](std::string_view identifier)
             -> sourcemeta::core::SchemaResolverResult {
    return dependency_resolve(options, configuration, identifier);
  };
}

auto make_on_event(const sourcemeta::core::Options &options,
                   int &error_exit_code, const bool is_json,
                   sourcemeta::core::JSON &events_array,
                   const OrphanedBehavior orphaned_behavior)
    -> sourcemeta::blaze::Configuration::FetchEvent::Callback {
  return
      [&options, &error_exit_code, is_json, &events_array, orphaned_behavior](
          const sourcemeta::blaze::Configuration::FetchEvent &event) -> bool {
        using Type = sourcemeta::blaze::Configuration::FetchEvent::Type;

        emit_debug(options, event);

        switch (event.type) {
          case Type::FetchStart:
            if (is_json) {
              emit_json(events_array, "fetching", "uri", event.uri);
            } else {
              std::cerr << padded_label("Fetching", PROGRESS_STYLE) << event.uri
                        << "\n";
            }

            break;
          case Type::FetchEnd:
            break;
          case Type::BundleStart: {
            const auto effective_style{is_json ? TerminalStyle::None
                                               : PROGRESS_STYLE};
            sourcemeta::jsonschema::LOG_VERBOSE(options)
                << padded_label("Bundling", effective_style) << event.uri
                << "\n";
            break;
          }
          case Type::BundleEnd:
            break;
          case Type::WriteStart: {
            const auto effective_style{is_json ? TerminalStyle::None
                                               : PROGRESS_STYLE};
            sourcemeta::jsonschema::LOG_VERBOSE(options)
                << padded_label("Writing", effective_style)
                << event.path.generic_string() << "\n";
            break;
          }
          case Type::WriteEnd:
            break;
          case Type::VerifyStart: {
            const auto effective_style{is_json ? TerminalStyle::None
                                               : PROGRESS_STYLE};
            sourcemeta::jsonschema::LOG_VERBOSE(options)
                << padded_label("Verifying", effective_style)
                << event.path.generic_string() << "\n";
            break;
          }
          case Type::VerifyEnd:
            if (is_json) {
              auto json_event{sourcemeta::core::JSON::make_object()};
              json_event.assign("type", sourcemeta::core::JSON{"installed"});
              json_event.assign("uri", sourcemeta::core::JSON{event.uri});
              json_event.assign(
                  "path", sourcemeta::core::JSON{event.path.generic_string()});
              events_array.push_back(std::move(json_event));
            } else {
              std::cerr << padded_label("Installed", SUCCESS_STYLE)
                        << event.path.generic_string() << "\n";
            }

            break;
          case Type::UpToDate:
            if (is_json) {
              emit_json(events_array, "up-to-date", "uri", event.uri);
            } else {
              std::cerr << padded_label("Up to date", SUCCESS_STYLE)
                        << event.uri << "\n";
            }

            break;
          case Type::FileMissing:
            if (is_json) {
              emit_json(events_array, "file-missing", "path",
                        event.path.generic_string());
            } else {
              std::cerr << padded_label("File missing", WARNING_STYLE)
                        << event.path.generic_string() << "\n";
            }

            break;
          case Type::Mismatched:
            if (is_json) {
              emit_json(events_array, "mismatched", "path",
                        event.path.generic_string());
            } else {
              std::cerr << padded_label("Mismatched", WARNING_STYLE)
                        << event.path.generic_string() << "\n";
            }

            break;
          case Type::PathMismatch:
            if (is_json) {
              emit_json(events_array, "path-mismatch", "uri", event.uri);
            } else {
              std::cerr << padded_label("Path mismatch", WARNING_STYLE)
                        << event.uri << "\n";
            }

            break;
          case Type::Untracked:
            error_exit_code = sourcemeta::jsonschema::EXIT_EXPECTED_FAILURE;
            if (is_json) {
              emit_json(events_array, "untracked", "uri", event.uri);
            } else {
              std::cerr << padded_label("Untracked", FAILURE_STYLE) << event.uri
                        << "\n";
            }

            break;
          case Type::Orphaned:
            if (is_json) {
              emit_json(events_array, "orphaned", "uri", event.uri);
            } else {
              const auto style{orphaned_behavior == OrphanedBehavior::Delete
                                   ? WARNING_STYLE
                                   : FAILURE_STYLE};
              std::cerr << padded_label("Orphaned", style) << event.uri << "\n";
            }

            if (orphaned_behavior == OrphanedBehavior::Delete) {
              std::filesystem::remove(event.path);
            } else {
              error_exit_code = sourcemeta::jsonschema::EXIT_EXPECTED_FAILURE;
            }

            break;
          case Type::Error:
            error_exit_code =
                orphaned_behavior == OrphanedBehavior::Error
                    ? sourcemeta::jsonschema::EXIT_EXPECTED_FAILURE
                    : sourcemeta::jsonschema::EXIT_OTHER_INPUT_ERROR;
            if (is_json) {
              auto json_event{sourcemeta::core::JSON::make_object()};
              json_event.assign("type", sourcemeta::core::JSON{"error"});
              json_event.assign("uri", sourcemeta::core::JSON{event.uri});
              json_event.assign("message",
                                sourcemeta::core::JSON{event.details});
              events_array.push_back(std::move(json_event));
            } else {
              sourcemeta::jsonschema::try_catch(options, [&] -> int {
                throw sourcemeta::jsonschema::InstallError{event.details,
                                                           event.uri};
              });
            }

            break;
        }

        return true;
      };
}

} // namespace

auto sourcemeta::jsonschema::install(const sourcemeta::core::Options &options)
    -> void {
  const auto is_json{options.contains("json")};
  const auto is_frozen{options.contains("frozen")};
  auto events_array{sourcemeta::core::JSON::make_array()};

  const auto &positional_arguments{options.positional()};
  if (!positional_arguments.empty() && positional_arguments.size() != 2) {
    throw PositionalArgumentError{
        "The install command takes either zero or two positional arguments",
        "jsonschema install https://example.com/schema ./vendor/schema.json"};
  }

  if (is_frozen && options.contains("force")) {
    throw OptionConflictError{
        "The --frozen and --force options cannot be used together"};
  }

  if (is_frozen && !positional_arguments.empty()) {
    throw PositionalArgumentError{
        "Do not use --frozen when adding a new dependency",
        "jsonschema install https://example.com/schema ./vendor/schema.json"};
  }

  validate_http_headers(options);

  const auto given_configuration_path{
      sourcemeta::jsonschema::configuration_override(options)};
  auto configuration_path{
      existing_configuration_path(given_configuration_path)};

  if (positional_arguments.size() == 2) {
    const std::string dependency_uri{positional_arguments.at(0)};
    const std::filesystem::path input_path{positional_arguments.at(1)};

    sourcemeta::blaze::Configuration add_configuration;
    const bool has_existing_config{configuration_path.has_value()};
    if (has_existing_config) {
      try {
        sourcemeta::core::PointerPositionTracker positions;
        auto property_storage = std::make_shared<std::deque<std::string>>();
        add_configuration =
            read_configuration_file(configuration_path.value(), positions,
                                    property_storage, ResolveTargetCheck::Skip);
      } catch (const sourcemeta::core::JSONParseError &error) {
        throw sourcemeta::core::JSONFileParseError(configuration_path.value(),
                                                   error);
      }
    } else {
      configuration_path = given_configuration_path.value_or(
          std::filesystem::current_path() / "jsonschema.json");
      const auto configuration_base{configuration_path.value().parent_path()};
      add_configuration.absolute_path = configuration_base;
      add_configuration.base_path = configuration_base;
    }

    const auto absolute_target{std::filesystem::weakly_canonical(
        add_configuration.base_path / input_path)};
    try {
      const sourcemeta::core::URI uri{dependency_uri};
      add_configuration.dependencies.erase(
          sourcemeta::core::URI::canonicalize(uri.recompose()));
      add_configuration.add_dependency(uri, absolute_target);
    } catch (const sourcemeta::core::URIParseError &) {
      throw PositionalArgumentError{
          "The given URI is not valid",
          "jsonschema install https://example.com/schema ./vendor/schema.json"};
    } catch (const sourcemeta::blaze::ConfigurationParseError &error) {
      // No position, as what is at fault is the dependency being added rather
      // than anything the file already spells
      throw sourcemeta::core::FileError<
          sourcemeta::blaze::ConfigurationParseError>(
          configuration_path.value(), error.what(), error.location());
    }
    auto config_json{
        has_existing_config
            ? sourcemeta::core::read_json(configuration_path.value())
            : sourcemeta::core::JSON::make_object()};
    config_json.assign("dependencies",
                       add_configuration.to_json().at("dependencies"));
    atomic_write_json(configuration_path.value(), config_json);

    auto relative_target{
        std::filesystem::relative(absolute_target, add_configuration.base_path)
            .generic_string()};
    if (!relative_target.starts_with("..")) {
      relative_target = "./" + relative_target;
    }

    if (is_json) {
      auto json_event{sourcemeta::core::JSON::make_object()};
      json_event.assign("type", sourcemeta::core::JSON{"adding"});
      json_event.assign("uri", sourcemeta::core::JSON{dependency_uri});
      json_event.assign("path", sourcemeta::core::JSON{relative_target});
      events_array.push_back(std::move(json_event));
    } else {
      std::cerr << padded_label("Adding", PROGRESS_STYLE) << dependency_uri
                << " -> " << relative_target << "\n";
    }
  }

  if (!configuration_path.has_value()) {
    if (given_configuration_path.has_value()) {
      throw ConfigurationFileNotFoundError{given_configuration_path.value()};
    }

    throw ConfigurationNotFoundError{std::filesystem::current_path()};
  }

  sourcemeta::blaze::Configuration configuration;
  try {
    sourcemeta::core::PointerPositionTracker positions;
    auto property_storage = std::make_shared<std::deque<std::string>>();
    configuration =
        read_configuration_file(configuration_path.value(), positions,
                                property_storage, ResolveTargetCheck::Skip);
  } catch (const sourcemeta::core::JSONParseError &error) {
    throw sourcemeta::core::JSONFileParseError(configuration_path.value(),
                                               error);
  }

  if (configuration.dependencies.empty()) {
    if (is_json) {
      output_json(events_array);
    } else {
      std::cerr << "No dependencies found\n  at "
                << configuration_path.value().generic_string() << "\n";
    }

    return;
  }

  const auto lock_path{configuration.base_path / "jsonschema.lock.json"};
  sourcemeta::blaze::Configuration::Lock lock;
  if (is_frozen) {
    if (!std::filesystem::exists(lock_path)) {
      throw LockNotFoundError{lock_path};
    }

    try {
      lock = sourcemeta::blaze::Configuration::Lock::from_json(
          sourcemeta::core::read_json(lock_path), configuration.base_path);
    } catch (const sourcemeta::core::JSONParseError &error) {
      throw sourcemeta::core::JSONFileParseError(lock_path, error);
    } catch (...) {
      throw LockParseError{lock_path};
    }
  } else if (std::filesystem::exists(lock_path)) {
    try {
      lock = sourcemeta::blaze::Configuration::Lock::from_json(
          sourcemeta::core::read_json(lock_path), configuration.base_path);
    } catch (...) {
      if (is_json) {
        emit_json(events_array, "warning", "message",
                  "Ignoring corrupted lock file");
      } else {
        std::cerr << "warning: Ignoring corrupted lock file\n  at "
                  << lock_path.generic_string() << "\n";
      }
    }
  }

  const sourcemeta::blaze::Configuration::WriteCallback writer{
      write_dependency};
  const auto fetcher{make_fetcher(options, configuration_path.value())};
  const auto resolver{make_resolver(options, configuration)};

  int error_exit_code{0};
  const auto on_event{make_on_event(
      options, error_exit_code, is_json, events_array,
      is_frozen ? OrphanedBehavior::Error : OrphanedBehavior::Delete)};

  if (is_frozen) {
    configuration.fetch(lock, fetcher, resolver,
                        sourcemeta::core::read_file_to_string<>, writer,
                        on_event);
  } else {
    const auto fetch_mode{
        options.contains("force")
            ? sourcemeta::blaze::Configuration::FetchMode::All
            : sourcemeta::blaze::Configuration::FetchMode::Missing};
    configuration.fetch(lock, fetcher, resolver,
                        sourcemeta::core::read_file_to_string<>, writer,
                        on_event, fetch_mode);
  }

  if (is_json) {
    output_json(events_array);
  }

  if (error_exit_code != 0) {
    throw Fail{error_exit_code};
  }

  if (!is_frozen) {
    atomic_write_json(lock_path, lock.to_json(configuration.base_path));
  }
}
