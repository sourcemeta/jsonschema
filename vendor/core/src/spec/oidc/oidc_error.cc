#include <sourcemeta/core/oidc_error.h>

#include <optional>    // std::optional, std::nullopt
#include <string_view> // std::string_view

namespace sourcemeta::core {

// Clang reads an exhaustive switch as carrying an arm for the value that never
// arrives, which this fold closes by labelling an arm as the default there,
// while the compilers that read case labels keep holding the switch to naming
// every enumerator. The arm it lands on is the one that leaves the switch for
// the answer below it, so a value that is not an enumerator, which the fixed
// underlying type admits, is answered the same way whichever compiler read
// this. The directives sit out here rather than in the switch, as a directive
// inside a function takes a region of its own that nothing reaches
#if defined(__clang__)
#define SOURCEMETA_CORE_OIDC_ERROR_REGISTRATION_NOT_SUPPORTED default:
#else
#define SOURCEMETA_CORE_OIDC_ERROR_REGISTRATION_NOT_SUPPORTED                  \
  case OIDCAuthenticationError::RegistrationNotSupported:
#endif

auto oidc_error_code(const OIDCAuthenticationError error) noexcept
    -> std::string_view {
  switch (error) {
    // The arm that leaves the switch for the answer below it opens the switch,
    // as that is where the fold reads as the case label it stands for
    SOURCEMETA_CORE_OIDC_ERROR_REGISTRATION_NOT_SUPPORTED
    break;
    case OIDCAuthenticationError::InteractionRequired:
      return "interaction_required";
    case OIDCAuthenticationError::LoginRequired:
      return "login_required";
    case OIDCAuthenticationError::AccountSelectionRequired:
      return "account_selection_required";
    case OIDCAuthenticationError::ConsentRequired:
      return "consent_required";
    case OIDCAuthenticationError::InvalidRequestURI:
      return "invalid_request_uri";
    case OIDCAuthenticationError::InvalidRequestObject:
      return "invalid_request_object";
    case OIDCAuthenticationError::RequestNotSupported:
      return "request_not_supported";
    case OIDCAuthenticationError::RequestURINotSupported:
      return "request_uri_not_supported";
  }

  return "registration_not_supported";
}

#undef SOURCEMETA_CORE_OIDC_ERROR_REGISTRATION_NOT_SUPPORTED

auto to_oidc_authentication_error(const std::string_view code) noexcept
    -> std::optional<OIDCAuthenticationError> {
  if (code == "interaction_required") {
    return OIDCAuthenticationError::InteractionRequired;
  }
  if (code == "login_required") {
    return OIDCAuthenticationError::LoginRequired;
  }
  if (code == "account_selection_required") {
    return OIDCAuthenticationError::AccountSelectionRequired;
  }
  if (code == "consent_required") {
    return OIDCAuthenticationError::ConsentRequired;
  }
  if (code == "invalid_request_uri") {
    return OIDCAuthenticationError::InvalidRequestURI;
  }
  if (code == "invalid_request_object") {
    return OIDCAuthenticationError::InvalidRequestObject;
  }
  if (code == "request_not_supported") {
    return OIDCAuthenticationError::RequestNotSupported;
  }
  if (code == "request_uri_not_supported") {
    return OIDCAuthenticationError::RequestURINotSupported;
  }
  if (code == "registration_not_supported") {
    return OIDCAuthenticationError::RegistrationNotSupported;
  }
  return std::nullopt;
}

} // namespace sourcemeta::core
