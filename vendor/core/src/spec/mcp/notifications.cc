#include <sourcemeta/core/mcp.h>

#include "helpers.h"
#include "validation.h"

#include <algorithm> // std::ranges::find, std::find
#include <cassert>   // assert
#include <utility>   // std::move, std::pair

namespace {
using sourcemeta::core::JSON;

// The acknowledgment reflects only the subset the server agreed to honor, and
// a notification type the server does not support is omitted rather than
// acknowledged as false, so an event survives the intersection only when both
// sides opted into it
// https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/subscriptions
auto opt_in(const std::optional<bool> requested,
            const std::optional<bool> supported) -> std::optional<bool> {
  if (requested.value_or(false) && supported.value_or(false)) {
    return std::optional<bool>{true};
  }

  return std::nullopt;
}

// The level names the threshold, so a member that is not a string, or no
// member at all, names no level to compare against
auto resolve_level(const sourcemeta::core::JSON *level)
    -> std::optional<sourcemeta::core::MCPLogLevel> {
  if (level == nullptr || !level->is_string()) {
    return std::nullopt;
  }

  return sourcemeta::core::mcp_resolve_log_level(level->to_string());
}

// The subscription a caller's own metadata already names, which travels as it
// reads when no explicit identifier replaces it. A reserved key says what the
// revision reserving it says, and the one carrying a subscription identifier
// arrived with subscriptions, so on an earlier revision this key is the
// caller's own and names nothing here
// https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/subscriptions
auto subscription_in_metadata(
    const sourcemeta::core::MCPProtocolVersion version,
    const sourcemeta::core::JSON &parameters)
    -> const sourcemeta::core::JSON * {
  if (!sourcemeta::core::mcp_supports_subscriptions_listen(version)) {
    return nullptr;
  }
  const auto *meta{parameters.try_at("_meta", sourcemeta::core::MCP_HASH_META)};
  // Metadata that is not an object was turned down before reaching here, so
  // what is left to ask is whether it is there at all
  assert((meta == nullptr) || meta->is_object());
  if (meta == nullptr) {
    return nullptr;
  }

  return meta->try_at("io.modelcontextprotocol/subscriptionId",
                      sourcemeta::core::MCP_HASH_META_SUBSCRIPTION_ID);
}
} // namespace

namespace sourcemeta::core {
auto mcp_parse_subscription_filter(const MCPProtocolVersion version,
                                   const JSON &parameters)
    -> std::optional<MCPSubscriptionFilter> {
  if (!mcp_supports_subscriptions_listen(version) ||
      mcp_validate_request_parameters(parameters).first !=
          MCPRequestMetaStatus::Valid) {
    return std::nullopt;
  }
  const auto *filter{parameters.try_at(
      "notifications", sourcemeta::core::MCP_HASH_NOTIFICATIONS)};
  if ((filter == nullptr) || !filter->is_object()) {
    return std::nullopt;
  }
  MCPSubscriptionFilter result;
  for (const auto &[name, hash] :
       {std::pair{JSON::StringView{"toolsListChanged"},
                  sourcemeta::core::MCP_HASH_TOOLS_LIST_CHANGED},
        std::pair{JSON::StringView{"promptsListChanged"},
                  sourcemeta::core::MCP_HASH_PROMPTS_LIST_CHANGED},
        std::pair{JSON::StringView{"resourcesListChanged"},
                  sourcemeta::core::MCP_HASH_RESOURCES_LIST_CHANGED}}) {
    const auto *value{filter->try_at(name, hash)};
    if (value == nullptr) {
      continue;
    }
    if (!value->is_boolean()) {
      return std::nullopt;
    }
    if (JSON::StringView{name} == "toolsListChanged") {
      result.tools_list_changed = value->to_boolean();
    } else if (JSON::StringView{name} == "promptsListChanged") {
      result.prompts_list_changed = value->to_boolean();
    } else {
      result.resources_list_changed = value->to_boolean();
    }
  }
  if (const auto *uris{
          filter->try_at("resourceSubscriptions",
                         sourcemeta::core::MCP_HASH_RESOURCE_SUBSCRIPTIONS)};
      uris) {
    if (!uris->is_array()) {
      return std::nullopt;
    }
    result.resource_subscriptions.emplace();
    for (const auto &uri : uris->as_array()) {
      if (!uri.is_string()) {
        return std::nullopt;
      }
      result.resource_subscriptions->push_back(uri.to_string());
    }
  }
  return result;
}

auto mcp_intersect_subscription_filters(const MCPSubscriptionFilter &requested,
                                        const MCPSubscriptionFilter &supported)
    -> MCPSubscriptionFilter {
  MCPSubscriptionFilter result;
  result.tools_list_changed =
      opt_in(requested.tools_list_changed, supported.tools_list_changed);
  result.prompts_list_changed =
      opt_in(requested.prompts_list_changed, supported.prompts_list_changed);
  result.resources_list_changed = opt_in(requested.resources_list_changed,
                                         supported.resources_list_changed);
  if (requested.resource_subscriptions && supported.resource_subscriptions) {
    result.resource_subscriptions.emplace();
    for (const auto uri : *requested.resource_subscriptions) {
      if (std::find(supported.resource_subscriptions->begin(),
                    supported.resource_subscriptions->end(),
                    uri) != supported.resource_subscriptions->end()) {
        result.resource_subscriptions->push_back(uri);
      }
    }
  }
  return result;
}

auto mcp_result_type(const JSON &result) -> std::optional<JSON::StringView> {
  if (!result.is_object()) {
    return std::nullopt;
  }
  const auto *type{
      result.try_at("resultType", sourcemeta::core::MCP_HASH_RESULT_TYPE)};
  return (type == nullptr) ? std::optional<JSON::StringView>{"complete"}
         : type->is_string()
             ? std::optional<JSON::StringView>{type->to_string()}
             : std::nullopt;
}

auto mcp_resolve_result_type(
    const MCPProtocolVersion version, const JSON &result,
    const std::span<const JSON::StringView> supported_extension_types)
    -> std::optional<JSON::StringView> {
  const auto type{mcp_result_type(result)};
  if (!type) {
    return std::nullopt;
  }
  if (*type == "complete") {
    return type;
  }
  if (version != MCPProtocolVersion::V_2026_07_28) {
    return std::nullopt;
  }
  if (*type == "input_required") {
    return type;
  }
  return std::ranges::find(supported_extension_types,

                           *type) != supported_extension_types.end()
             ? type
             : std::nullopt;
}

auto mcp_make_notification(const MCPProtocolVersion version,
                           const bool from_server,
                           const JSON::StringView method, JSON parameters,
                           std::optional<JSON> subscription_id,
                           const MCPSubscriptionFilter *acknowledged,
                           const MCPRequestMeta *request_context) -> JSON {
  internal::require(from_server
                        ? mcp_is_server_notification_method(version, method)
                        : mcp_is_client_notification_method(version, method),
                    "Notification has an invalid revision or direction");
  internal::require(parameters.is_object() && internal::valid_meta(parameters),
                    "Invalid notification parameters");
  // What the notification goes out naming is the explicit identifier when
  // there is one, and whatever the caller's own metadata already named
  // otherwise, since nothing below replaces it. The rules are about the
  // identifier a client reads off the wire rather than about how it got there
  const auto *carried_subscription{
      subscription_id ? &*subscription_id
                      : subscription_in_metadata(version, parameters)};
  internal::require(internal::valid_meta(version, parameters),
                    "Invalid notification metadata");
  if (version == MCPProtocolVersion::V_2026_07_28 && from_server) {
    if (method == MCP_METHOD_NOTIFICATIONS_MESSAGE) {
      internal::require((request_context != nullptr) &&
                            request_context->protocol_version == version &&
                            request_context->log_level,
                        "Logging requires an explicit per-request opt-in");
      // Logging "is request-scoped: the server MUST NOT deliver it on a
      // subscriptions/listen stream or on any stream other than the one
      // carrying the response to the request that set the log level". The
      // feature is deprecated as of this revision and the requirement stands
      // while it remains in the specification
      // https://modelcontextprotocol.io/specification/2026-07-28/server/utilities/logging#per-request-log-level
      internal::require(carried_subscription == nullptr,
                        "Logging cannot be sent on a subscription stream");
    } else if (method == MCP_METHOD_NOTIFICATIONS_PROGRESS) {
      const auto *token{parameters.try_at(
          "progressToken", sourcemeta::core::MCP_HASH_PROGRESS_TOKEN)};
      internal::require((request_context != nullptr) &&
                            request_context->protocol_version == version &&
                            (request_context->progress_token != nullptr) &&
                            (token != nullptr) &&
                            *token == *request_context->progress_token,
                        "Progress must echo the current request's token");
      // The transport states the same scope for progress that the logging
      // page states for a log message, and names both together:
      // "Request-scoped notifications like notifications/progress and
      // notifications/message are not delivered on the listen stream, they
      // flow only on the response stream of the request they relate to". So a
      // notification naming a subscription names a stream this one is not
      // carried on
      // https://modelcontextprotocol.io/specification/2026-07-28/basic/transports/streamable-http#receiving-messages
      internal::require(carried_subscription == nullptr,
                        "Progress cannot be sent on a subscription stream");
    }
  }
  if (carried_subscription != nullptr) {
    internal::require(version == MCPProtocolVersion::V_2026_07_28 &&
                          from_server &&
                          internal::valid_id(*carried_subscription),
                      "Invalid subscription notification context");
  }
  if (method == MCP_METHOD_NOTIFICATIONS_PROGRESS) {
    // A description whose bytes no message can hold is left out
    internal::validation::drop_unreportable(parameters, "message",
                                            sourcemeta::core::MCP_HASH_MESSAGE);
    const auto *token{parameters.try_at(
        "progressToken", sourcemeta::core::MCP_HASH_PROGRESS_TOKEN)};
    const auto *progress{
        parameters.try_at("progress", sourcemeta::core::MCP_HASH_PROGRESS)};
    const auto *total{
        parameters.try_at("total", sourcemeta::core::MCP_HASH_TOTAL)};
    // "The progress and the total values MAY be floating point", and the
    // specification bounds neither, so any number either field can hold is one
    // it may carry. A JSON number is finite by construction, so asking a second
    // time would only turn a number too wide for a binary64 into an error from
    // the conversion rather than a verdict on the notification
    // https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/progress
    internal::require(
        (token != nullptr) && internal::valid_id(*token) &&
            (progress != nullptr) && progress->is_number() &&
            ((total == nullptr) || total->is_number()) &&
            internal::validation::string_field(
                parameters, "message", sourcemeta::core::MCP_HASH_MESSAGE),
        "Invalid progress notification");
  } else if (method == MCP_METHOD_NOTIFICATIONS_MESSAGE) {
    // A logger whose bytes no message can hold is left unnamed
    internal::validation::drop_unreportable(parameters, "logger",
                                            sourcemeta::core::MCP_HASH_LOGGER);
    const auto *level{
        parameters.try_at("level", sourcemeta::core::MCP_HASH_LEVEL)};
    const auto resolved_level{resolve_level(level)};
    internal::require(
        resolved_level.has_value() &&
            parameters.defines("data", sourcemeta::core::MCP_HASH_DATA) &&
            internal::validation::string_field(
                parameters, "logger", sourcemeta::core::MCP_HASH_LOGGER),
        "Invalid logging notification");
    // No revision lets a client send a logging notification, which the
    // direction test above settles, so what is left to ask is whether this
    // revision carries a per-request threshold
    assert(from_server);
    if (version == MCPProtocolVersion::V_2026_07_28) {
      const auto threshold{mcp_resolve_log_level(*request_context->log_level)};
      internal::require(threshold.has_value() &&
                            mcp_log_level_enabled(*resolved_level, *threshold),
                        "Logging notification is below the request threshold");
    }
  } else if (method == MCP_METHOD_NOTIFICATIONS_CANCELLED) {
    // A reason whose bytes no message can hold is left out
    internal::validation::drop_unreportable(parameters, "reason",
                                            sourcemeta::core::MCP_HASH_REASON);
    const auto *identifier{
        parameters.try_at("requestId", sourcemeta::core::MCP_HASH_REQUEST_ID)};
    internal::require(
        (identifier != nullptr) && internal::valid_id(*identifier) &&
            internal::validation::string_field(
                parameters, "reason", sourcemeta::core::MCP_HASH_REASON),
        "Invalid cancellation notification");
    if (version == MCPProtocolVersion::V_2026_07_28 && from_server) {
      // "A server MUST send notifications/cancelled referencing a
      // subscriptions/listen request ID when it tears down that subscription
      // stream", and "Servers MUST NOT send notifications/cancelled for any
      // other purpose", so the only cancellation a server has to send is the
      // one naming the subscription it is tearing down
      // https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/cancellation
      internal::require(
          (carried_subscription != nullptr) &&
              *carried_subscription == *identifier,
          "Servers may only cancel the originating listen request");
    }
  } else if (method == MCP_METHOD_NOTIFICATIONS_RESOURCES_UPDATED) {
    internal::require(
        internal::validation::uri_field(parameters, "uri",
                                        sourcemeta::core::MCP_HASH_URI, true),
        "Resource update requires a URI");
  } else if (method == MCP_METHOD_NOTIFICATIONS_ELICITATION_COMPLETE) {
    internal::require(internal::validation::string_field(
                          parameters, "elicitationId",
                          sourcemeta::core::MCP_HASH_ELICITATION_ID, true),
                      "Elicitation completion requires an ID");
  } else {
    // Task status and acknowledgment have specialized payloads and must use
    // their owning extension or the acknowledgment builder.
    internal::require(
        method == MCP_METHOD_NOTIFICATIONS_INITIALIZED ||
            method == MCP_METHOD_NOTIFICATIONS_ROOTS_LIST_CHANGED ||
            method == MCP_METHOD_NOTIFICATIONS_TOOLS_LIST_CHANGED ||
            method == MCP_METHOD_NOTIFICATIONS_PROMPTS_LIST_CHANGED ||
            method == MCP_METHOD_NOTIFICATIONS_RESOURCES_LIST_CHANGED,
        "Use the specialized builder for this notification");
  }
  if (version == MCPProtocolVersion::V_2026_07_28 &&
      (method == MCP_METHOD_NOTIFICATIONS_TOOLS_LIST_CHANGED ||
       method == MCP_METHOD_NOTIFICATIONS_PROMPTS_LIST_CHANGED ||
       method == MCP_METHOD_NOTIFICATIONS_RESOURCES_LIST_CHANGED ||
       method == MCP_METHOD_NOTIFICATIONS_RESOURCES_UPDATED)) {
    internal::require((carried_subscription != nullptr) &&
                          (acknowledged != nullptr),
                      "Updates require an acknowledged subscription");
    const bool enabled{
        method == MCP_METHOD_NOTIFICATIONS_TOOLS_LIST_CHANGED
            ? acknowledged->tools_list_changed.value_or(false)
        : method == MCP_METHOD_NOTIFICATIONS_PROMPTS_LIST_CHANGED
            ? acknowledged->prompts_list_changed.value_or(false)
        : method == MCP_METHOD_NOTIFICATIONS_RESOURCES_LIST_CHANGED
            ? acknowledged->resources_list_changed.value_or(false)
            : acknowledged->resource_subscriptions &&
                  std::find(acknowledged->resource_subscriptions->begin(),
                            acknowledged->resource_subscriptions->end(),
                            parameters.at("uri", sourcemeta::core::MCP_HASH_URI)
                                .to_string()) !=
                      acknowledged->resource_subscriptions->end()};
    internal::require(enabled, "Notification was not acknowledged");
  }
  if (subscription_id) {
    auto *meta{parameters.try_at("_meta", sourcemeta::core::MCP_HASH_META)};
    if (meta == nullptr) {
      parameters.assign_assume_new("_meta", JSON::make_object(),
                                   sourcemeta::core::MCP_HASH_META);
      meta = parameters.try_at("_meta", sourcemeta::core::MCP_HASH_META);
    }
    // Caller-supplied metadata may already name a subscription
    meta->assign("io.modelcontextprotocol/subscriptionId",
                 std::move(*subscription_id));
  }
  return jsonrpc_make_notification(method, std::move(parameters));
}

auto mcp_validate_continuation(const MCPProtocolVersion version,
                               const JSON &parameters,
                               const JSON &input_requests) -> bool {
  if (!mcp_supports_mrtr(version) || !input_requests.is_object() ||
      mcp_validate_request_parameters(parameters).first !=
          MCPRequestMetaStatus::Valid) {
    return false;
  }
  const auto *state{parameters.try_at(
      "requestState", sourcemeta::core::MCP_HASH_REQUEST_STATE)};
  const auto *responses{parameters.try_at(
      "inputResponses", sourcemeta::core::MCP_HASH_INPUT_RESPONSES)};
  // A continuation carries state, responses, or both, and each is held to its
  // own shape. Asking of each whether it is absent and then whether it is
  // present puts a condition beside its own negation, which no pair of inputs
  // can tell apart, so the three stand as decisions of their own
  if ((state == nullptr) && (responses == nullptr)) {
    return false;
  }
  if ((state != nullptr) && !state->is_string()) {
    return false;
  }
  if ((responses != nullptr) && !responses->is_object()) {
    return false;
  }
  if (responses == nullptr) {
    return true;
  }
  for (const auto &entry : responses->as_object()) {
    const auto *prior{input_requests.try_at(entry.first)};
    // MRTR permits unrecognized response information to be ignored.
    if (prior == nullptr) {
      continue;
    }
    if (!prior->is_object()) {
      return false;
    }
    const auto *method{
        prior->try_at("method", sourcemeta::core::MCP_HASH_METHOD)};
    if ((method == nullptr) || !method->is_string() ||
        !internal::valid_input_response(method->to_string(), *prior,
                                        entry.second)) {
      return false;
    }
  }
  return true;
}

auto mcp_validate_continuation(
    const MCPProtocolVersion version, const JSON &parameters,
    const JSON &input_requests,
    const std::optional<JSON::StringView> expected_state) -> bool {
  const auto *state{
      parameters.is_object()
          ? parameters.try_at("requestState", MCP_HASH_REQUEST_STATE)
          : nullptr};
  // A client that was given no state token must not invent one, so a server
  // that sent none can require its absence
  // https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/mrtr#client-requirements-basic-workflow
  if (!expected_state.has_value()) {
    return (state == nullptr) &&
           mcp_validate_continuation(version, parameters, input_requests);
  }
  return state != nullptr && state->is_string() &&
         state->to_string() == *expected_state &&
         mcp_validate_continuation(version, parameters, input_requests);
}

} // namespace sourcemeta::core
