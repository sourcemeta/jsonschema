#include <sourcemeta/core/oauth_error.h>

#include <optional>    // std::optional, std::nullopt
#include <string_view> // std::string_view

namespace sourcemeta::core {

// Clang reads an exhaustive switch as carrying an arm for the value that never
// arrives, which this fold closes by labelling as the default the one arm that
// leaves the switch for the answer below it, so every compiler answers a value
// no enumerator names the same way. The directives sit at file scope, since one
// inside a function takes a region nothing reaches
#if defined(__clang__)
#define SOURCEMETA_CORE_OAUTH_LEAVING_CASE(value) default:
#else
#define SOURCEMETA_CORE_OAUTH_LEAVING_CASE(value) case value:
#endif

auto oauth_error_code(const OAuthAuthorizationError error) noexcept
    -> std::string_view {
  switch (error) {
    SOURCEMETA_CORE_OAUTH_LEAVING_CASE(
        OAuthAuthorizationError::TemporarilyUnavailable)
    break;
    case OAuthAuthorizationError::InvalidRequest:
      return "invalid_request";
    case OAuthAuthorizationError::UnauthorizedClient:
      return "unauthorized_client";
    case OAuthAuthorizationError::AccessDenied:
      return "access_denied";
    case OAuthAuthorizationError::UnsupportedResponseType:
      return "unsupported_response_type";
    case OAuthAuthorizationError::InvalidScope:
      return "invalid_scope";
    case OAuthAuthorizationError::ServerError:
      return "server_error";
  }

  return "temporarily_unavailable";
}

auto oauth_error_code(const OAuthTokenError error) noexcept
    -> std::string_view {
  switch (error) {
    SOURCEMETA_CORE_OAUTH_LEAVING_CASE(OAuthTokenError::UnsupportedTokenType)
    break;
    case OAuthTokenError::InvalidRequest:
      return "invalid_request";
    case OAuthTokenError::InvalidClient:
      return "invalid_client";
    case OAuthTokenError::InvalidGrant:
      return "invalid_grant";
    case OAuthTokenError::UnauthorizedClient:
      return "unauthorized_client";
    case OAuthTokenError::UnsupportedGrantType:
      return "unsupported_grant_type";
    case OAuthTokenError::InvalidScope:
      return "invalid_scope";
    case OAuthTokenError::AuthorizationPending:
      return "authorization_pending";
    case OAuthTokenError::SlowDown:
      return "slow_down";
    case OAuthTokenError::AccessDenied:
      return "access_denied";
    case OAuthTokenError::ExpiredToken:
      return "expired_token";
    case OAuthTokenError::InvalidTarget:
      return "invalid_target";
    case OAuthTokenError::InvalidDPoPProof:
      return "invalid_dpop_proof";
    case OAuthTokenError::UseDPoPNonce:
      return "use_dpop_nonce";
  }

  return "unsupported_token_type";
}

auto oauth_error_code(const OAuthBearerError error) noexcept
    -> std::string_view {
  switch (error) {
    SOURCEMETA_CORE_OAUTH_LEAVING_CASE(OAuthBearerError::UseDPoPNonce)
    break;
    case OAuthBearerError::InvalidRequest:
      return "invalid_request";
    case OAuthBearerError::InvalidToken:
      return "invalid_token";
    case OAuthBearerError::InsufficientScope:
      return "insufficient_scope";
    case OAuthBearerError::InvalidDPoPProof:
      return "invalid_dpop_proof";
  }

  return "use_dpop_nonce";
}

auto oauth_error_code(const OAuthRegistrationError error) noexcept
    -> std::string_view {
  switch (error) {
    SOURCEMETA_CORE_OAUTH_LEAVING_CASE(
        OAuthRegistrationError::UnapprovedSoftwareStatement)
    break;
    case OAuthRegistrationError::InvalidRedirectURI:
      return "invalid_redirect_uri";
    case OAuthRegistrationError::InvalidClientMetadata:
      return "invalid_client_metadata";
    case OAuthRegistrationError::InvalidSoftwareStatement:
      return "invalid_software_statement";
  }

  return "unapproved_software_statement";
}

auto to_oauth_authorization_error(const std::string_view code) noexcept
    -> std::optional<OAuthAuthorizationError> {
  if (code == "invalid_request") {
    return OAuthAuthorizationError::InvalidRequest;
  }
  if (code == "unauthorized_client") {
    return OAuthAuthorizationError::UnauthorizedClient;
  }
  if (code == "access_denied") {
    return OAuthAuthorizationError::AccessDenied;
  }
  if (code == "unsupported_response_type") {
    return OAuthAuthorizationError::UnsupportedResponseType;
  }
  if (code == "invalid_scope") {
    return OAuthAuthorizationError::InvalidScope;
  }
  if (code == "server_error") {
    return OAuthAuthorizationError::ServerError;
  }
  if (code == "temporarily_unavailable") {
    return OAuthAuthorizationError::TemporarilyUnavailable;
  }
  return std::nullopt;
}

auto to_oauth_token_error(const std::string_view code) noexcept
    -> std::optional<OAuthTokenError> {
  if (code == "invalid_request") {
    return OAuthTokenError::InvalidRequest;
  }
  if (code == "invalid_client") {
    return OAuthTokenError::InvalidClient;
  }
  if (code == "invalid_grant") {
    return OAuthTokenError::InvalidGrant;
  }
  if (code == "unauthorized_client") {
    return OAuthTokenError::UnauthorizedClient;
  }
  if (code == "unsupported_grant_type") {
    return OAuthTokenError::UnsupportedGrantType;
  }
  if (code == "invalid_scope") {
    return OAuthTokenError::InvalidScope;
  }
  if (code == "authorization_pending") {
    return OAuthTokenError::AuthorizationPending;
  }
  if (code == "slow_down") {
    return OAuthTokenError::SlowDown;
  }
  if (code == "access_denied") {
    return OAuthTokenError::AccessDenied;
  }
  if (code == "expired_token") {
    return OAuthTokenError::ExpiredToken;
  }
  if (code == "invalid_target") {
    return OAuthTokenError::InvalidTarget;
  }
  if (code == "invalid_dpop_proof") {
    return OAuthTokenError::InvalidDPoPProof;
  }
  if (code == "use_dpop_nonce") {
    return OAuthTokenError::UseDPoPNonce;
  }
  if (code == "unsupported_token_type") {
    return OAuthTokenError::UnsupportedTokenType;
  }
  return std::nullopt;
}

auto to_oauth_bearer_error(const std::string_view code) noexcept
    -> std::optional<OAuthBearerError> {
  if (code == "invalid_request") {
    return OAuthBearerError::InvalidRequest;
  }
  if (code == "invalid_token") {
    return OAuthBearerError::InvalidToken;
  }
  if (code == "insufficient_scope") {
    return OAuthBearerError::InsufficientScope;
  }
  if (code == "invalid_dpop_proof") {
    return OAuthBearerError::InvalidDPoPProof;
  }
  if (code == "use_dpop_nonce") {
    return OAuthBearerError::UseDPoPNonce;
  }
  return std::nullopt;
}

auto to_oauth_registration_error(const std::string_view code) noexcept
    -> std::optional<OAuthRegistrationError> {
  if (code == "invalid_redirect_uri") {
    return OAuthRegistrationError::InvalidRedirectURI;
  }
  if (code == "invalid_client_metadata") {
    return OAuthRegistrationError::InvalidClientMetadata;
  }
  if (code == "invalid_software_statement") {
    return OAuthRegistrationError::InvalidSoftwareStatement;
  }
  if (code == "unapproved_software_statement") {
    return OAuthRegistrationError::UnapprovedSoftwareStatement;
  }
  return std::nullopt;
}

auto oauth_token_error_status(const OAuthTokenError error,
                              const bool authenticated_via_header) noexcept
    -> HTTPStatus {
  // RFC 6749 Section 5.2: "If the client attempted to authenticate via the
  // 'Authorization' request header field, the authorization server MUST respond
  // with an HTTP 401 (Unauthorized) status code and include the
  // WWW-Authenticate response header field"
  if (error == OAuthTokenError::InvalidClient && authenticated_via_header) {
    return HTTP_STATUS_UNAUTHORIZED;
  }

  return HTTP_STATUS_BAD_REQUEST;
}

auto oauth_bearer_error_status(const OAuthBearerError error) noexcept
    -> HTTPStatus {
  // RFC 6750 Section 3.1 SHOULD-level status mapping, with the DPoP resource
  // codes accompanying a 401 (RFC 9449 Section 7)
  switch (error) {
    SOURCEMETA_CORE_OAUTH_LEAVING_CASE(OAuthBearerError::InsufficientScope)
    break;
    case OAuthBearerError::InvalidRequest:
      return HTTP_STATUS_BAD_REQUEST;
    case OAuthBearerError::InvalidToken:
    case OAuthBearerError::InvalidDPoPProof:
    case OAuthBearerError::UseDPoPNonce:
      return HTTP_STATUS_UNAUTHORIZED;
  }

  return HTTP_STATUS_FORBIDDEN;
}

#undef SOURCEMETA_CORE_OAUTH_LEAVING_CASE

} // namespace sourcemeta::core
