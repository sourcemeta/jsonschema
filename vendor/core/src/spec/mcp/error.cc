#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonrpc.h>
#include <sourcemeta/core/mcp.h>
#include <sourcemeta/core/unicode.h>

#include "helpers.h"
#include "validation.h"

#include <span>    // std::span
#include <utility> // std::move

namespace sourcemeta::core {

auto mcp_make_error(const MCPProtocolVersion version, const JSON *identifier,
                    const std::int64_t code, const JSON::StringView message,
                    std::optional<JSON> data, const MCPErrorContext context)
    -> JSON {
  internal::require(version != MCPProtocolVersion::V_2026_07_28 ||
                        (code != MCP_CODE_RESOURCE_NOT_FOUND &&
                         code != MCP_CODE_URL_ELICITATION_REQUIRED),
                    "Retired MCP error code");
  if (version == MCPProtocolVersion::V_2026_07_28) {
    internal::require(code < -32099 || code > -32020 ||
                          code == MCP_CODE_HEADER_MISMATCH ||
                          code == MCP_CODE_MISSING_REQUIRED_CLIENT_CAPABILITY ||
                          code == MCP_CODE_UNSUPPORTED_PROTOCOL_VERSION,
                      "Undefined reserved MCP error code");
    if (code == MCP_CODE_UNSUPPORTED_PROTOCOL_VERSION) {
      internal::require(data.has_value() && data->is_object(),
                        "Protocol version error requires data");
      const auto *requested{
          data->try_at("requested", sourcemeta::core::MCP_HASH_REQUESTED)};
      const auto *supported{
          data->try_at("supported", sourcemeta::core::MCP_HASH_SUPPORTED)};
      internal::require(requested != nullptr && requested->is_string() &&
                            supported != nullptr && supported->is_array(),
                        "Invalid protocol version error data");
      for (const auto &revision : supported->as_array()) {
        internal::require(revision.is_string(),
                          "Supported protocol versions must be strings");
        // The list is what a client picks its next attempt from, so it can
        // only name revisions this library speaks, which is the rule the
        // discovery and initialization builders already apply to the same
        // advertisement
        // https://modelcontextprotocol.io/specification/2026-07-28/basic/versioning
        internal::require(
            mcp_resolve_protocol_version(revision.to_string()).has_value(),
            "Unknown server-supported MCP version");
      }
      // This member is the one that names the version the error refused, and
      // the schema requires both it and the advertised list, so bytes that are
      // not text leave it with nothing to say rather than a member to leave
      // out. The list is asked about first, so a list the call turns down is
      // refused on its own grounds before this is reached
      // https://modelcontextprotocol.io/specification/2026-07-28/basic/transports
      internal::require(is_valid_utf8(requested->to_string()),
                        "The requested protocol version must be text");
    } else if (code == MCP_CODE_MISSING_REQUIRED_CLIENT_CAPABILITY) {
      internal::require(data.has_value() && data->is_object(),
                        "Capability error requires data");
      const auto *required{
          data->try_at("requiredCapabilities",
                       sourcemeta::core::MCP_HASH_REQUIRED_CAPABILITIES)};
      internal::require(required != nullptr && internal::valid_capabilities(
                                                   version, *required, true),
                        "Invalid required client capabilities");
    }
  } else if (version == MCPProtocolVersion::V_2025_11_25 &&
             code == MCP_CODE_URL_ELICITATION_REQUIRED) {
    // The revision that defines this error makes its data mandatory and names
    // what it carries: "The error MUST include a list of elicitations that are
    // required to complete before the original can be retried", and "any
    // elicitations returned in the error MUST be URL mode elicitations and
    // have an elicitationId property". The schema requires the whole set of
    // members an entry carries
    // https://modelcontextprotocol.io/specification/2025-11-25/client/elicitation#url-elicitation-required-error
    // https://modelcontextprotocol.io/specification/2025-11-25/schema#elicitrequesturlparams
    internal::require(data.has_value() && data->is_object(),
                      "URL elicitation error requires data");
    const auto *elicitations{
        data->try_at("elicitations", sourcemeta::core::MCP_HASH_ELICITATIONS)};
    internal::require((elicitations != nullptr) && elicitations->is_array(),
                      "URL elicitation error requires elicitations");
    for (const auto &elicitation : elicitations->as_array()) {
      const auto *mode{internal::validation::field(
          elicitation, "mode", sourcemeta::core::MCP_HASH_MODE)};
      internal::require(
          (mode != nullptr) && mode->is_string() &&
              mode->to_string() == "url" &&
              internal::validation::string_field(
                  elicitation, "elicitationId",
                  sourcemeta::core::MCP_HASH_ELICITATION_ID, true) &&
              internal::validation::string_field(
                  elicitation, "message", sourcemeta::core::MCP_HASH_MESSAGE,
                  true) &&
              internal::validation::uri_field(
                  elicitation, "url", sourcemeta::core::MCP_HASH_URL, true) &&
              internal::valid_meta(version, elicitation),
          "Invalid URL elicitation");
    }
  }
  const auto *valid_identifier{
      (identifier != nullptr) && internal::valid_id(*identifier) ? identifier
                                                                 : nullptr};
  const bool requires_identifier{version == MCPProtocolVersion::V_2025_03_26 ||
                                 version == MCPProtocolVersion::V_2025_06_18};
  internal::require((valid_identifier != nullptr) || !requires_identifier ||
                        context == MCPErrorContext::Transport,
                    "This MCP revision requires a readable error identifier");
  // "JSON-RPC messages MUST be UTF-8 encoded", and an error names its reason
  // in a member every revision requires of it, so bytes that are not text
  // leave no response to build rather than one to leave a member out of. This
  // stands last, so whatever the call turns down earlier is refused on its own
  // grounds first
  // https://modelcontextprotocol.io/specification/2026-07-28/basic/transports
  internal::require(is_valid_utf8(message), "An error message must be text");
  auto result{
      jsonrpc_make_error(valid_identifier, code, message, std::move(data))};
  if ((valid_identifier == nullptr) &&
      (!requires_identifier || identifier == nullptr)) {
    result.erase("id", MCP_HASH_ID);
  }
  return result;
}

auto mcp_make_error_unsupported_protocol_version(
    const MCPProtocolVersion version, const sourcemeta::core::JSON *identifier,
    const JSON::StringView requested,
    const std::span<const JSON::StringView> supported)
    -> sourcemeta::core::JSON {
  internal::require(version == MCPProtocolVersion::V_2026_07_28,
                    "This protocol error is defined for MCP 2026-07-28");
  internal::require(!supported.empty(),
                    "Supported protocol versions must not be empty");
  // The error that turns a version down names the version it refused in a
  // member the schema requires of it, and an implementation "MUST use defined
  // codes only with their specified meanings", so a version whose bytes are
  // not text leaves this error with nothing to say rather than a member to
  // leave out
  // https://modelcontextprotocol.io/specification/2026-07-28/basic/index#error-codes
  internal::require(is_valid_utf8(requested),
                    "The requested protocol version must be text");
  auto data{sourcemeta::core::JSON::make_object()};
  auto supported_array{sourcemeta::core::JSON::make_array()};
  for (const auto version_string : supported) {
    supported_array.push_back(sourcemeta::core::JSON{version_string});
  }
  data.assign_assume_new("supported", std::move(supported_array),
                         MCP_HASH_SUPPORTED);
  data.assign_assume_new("requested", sourcemeta::core::JSON{requested},
                         MCP_HASH_REQUESTED);

  auto envelope{
      mcp_make_error(version, identifier, MCP_CODE_UNSUPPORTED_PROTOCOL_VERSION,
                     "Unsupported protocol version", std::move(data))};
  return envelope;
}

auto mcp_make_error_missing_required_capability(
    const MCPProtocolVersion version, const sourcemeta::core::JSON *identifier,
    sourcemeta::core::JSON required_capabilities,
    const JSON::StringView message) -> sourcemeta::core::JSON {
  internal::require(version == MCPProtocolVersion::V_2026_07_28,
                    "This protocol error is defined for MCP 2026-07-28");
  auto data{sourcemeta::core::JSON::make_object()};
  data.assign_assume_new("requiredCapabilities",
                         std::move(required_capabilities),
                         MCP_HASH_REQUIRED_CAPABILITIES);

  auto envelope{mcp_make_error(version, identifier,
                               MCP_CODE_MISSING_REQUIRED_CLIENT_CAPABILITY,
                               message, std::move(data))};
  return envelope;
}

auto mcp_make_error_header_mismatch(const MCPProtocolVersion version,
                                    const sourcemeta::core::JSON *identifier,
                                    const JSON::StringView message)
    -> sourcemeta::core::JSON {
  internal::require(version == MCPProtocolVersion::V_2026_07_28,
                    "This protocol error is defined for MCP 2026-07-28");
  auto envelope{
      mcp_make_error(version, identifier, MCP_CODE_HEADER_MISMATCH, message)};
  return envelope;
}

auto mcp_make_error_header_mismatch(const MCPProtocolVersion version,
                                    const sourcemeta::core::JSON *identifier,
                                    const JSON::StringView header_name,
                                    const JSON::StringView header_value,
                                    const JSON::StringView body_value)
    -> sourcemeta::core::JSON {
  internal::require(version == MCPProtocolVersion::V_2026_07_28,
                    "This protocol error is defined for MCP 2026-07-28");
  // A header travels as bytes, and neither the name nor the value a field may
  // hold is always text, while "JSON-RPC messages MUST be UTF-8 encoded". The
  // schema for this error states no data of its own, so what cannot be said in
  // a response is left out of it rather than making the whole response
  // unreadable
  // https://modelcontextprotocol.io/specification/2026-07-28/basic/transports
  // https://modelcontextprotocol.io/specification/2026-07-28/schema#headermismatcherror
  auto data{sourcemeta::core::JSON::make_object()};
  if (is_valid_utf8(header_name)) {
    data.assign_assume_new("header", sourcemeta::core::JSON{header_name},
                           MCP_HASH_HEADER);
  }
  if (is_valid_utf8(header_value)) {
    data.assign_assume_new("headerValue", sourcemeta::core::JSON{header_value},
                           MCP_HASH_HEADER_VALUE);
  }
  if (is_valid_utf8(body_value)) {
    data.assign_assume_new("bodyValue", sourcemeta::core::JSON{body_value},
                           MCP_HASH_BODY_VALUE);
  }

  auto envelope{mcp_make_error(version, identifier, MCP_CODE_HEADER_MISMATCH,
                               "Header mismatch", std::move(data))};
  return envelope;
}

auto mcp_make_error_header_mismatch(const MCPProtocolVersion version,
                                    const sourcemeta::core::JSON *identifier,
                                    const JSON::StringView header_name,
                                    const JSON::StringView header_value)
    -> sourcemeta::core::JSON {
  internal::require(version == MCPProtocolVersion::V_2026_07_28,
                    "This protocol error is defined for MCP 2026-07-28");
  // A header travels as bytes, and neither the name nor the value a field may
  // hold is always text, while "JSON-RPC messages MUST be UTF-8 encoded". The
  // schema for this error states no data of its own, so what cannot be said in
  // a response is left out of it rather than making the whole response
  // unreadable
  // https://modelcontextprotocol.io/specification/2026-07-28/basic/transports
  // https://modelcontextprotocol.io/specification/2026-07-28/schema#headermismatcherror
  auto data{sourcemeta::core::JSON::make_object()};
  if (is_valid_utf8(header_name)) {
    data.assign_assume_new("header", sourcemeta::core::JSON{header_name},
                           MCP_HASH_HEADER);
  }
  if (is_valid_utf8(header_value)) {
    data.assign_assume_new("headerValue", sourcemeta::core::JSON{header_value},
                           MCP_HASH_HEADER_VALUE);
  }

  auto envelope{mcp_make_error(version, identifier, MCP_CODE_HEADER_MISMATCH,
                               "Header mismatch: unexpected header provided",
                               std::move(data))};
  return envelope;
}

auto mcp_make_error_resource_not_found(const MCPProtocolVersion version,
                                       const sourcemeta::core::JSON *identifier)
    -> sourcemeta::core::JSON {
  auto envelope{
      version == MCPProtocolVersion::V_2026_07_28
          ? mcp_make_error(version, identifier, JSONRPC_CODE_INVALID_PARAMS,
                           "Resource not found")
          : mcp_make_error(version, identifier, MCP_CODE_RESOURCE_NOT_FOUND,
                           "Resource not found")};
  return envelope;
}

} // namespace sourcemeta::core
