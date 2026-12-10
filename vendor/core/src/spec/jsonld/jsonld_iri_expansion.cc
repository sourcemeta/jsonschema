#include <sourcemeta/core/uri.h>

#include "jsonld_algorithms.h"
#include "jsonld_keywords.h"

#include <cassert>  // assert
#include <optional> // std::optional, std::nullopt

namespace sourcemeta::core {

// IRI Expansion (JSON-LD 1.1 API Section 5.2)
auto expand_iri(ExpansionState &state, ActiveContext &active_context,
                const JSON::String &value, const bool document_relative,
                const bool vocabulary, const JSON *const local_context,
                DefinedTerms *const defined, const WeakPointer &context_pointer)
    -> std::optional<JSON::String> {
  // A caller either supplies the local context together with the terms it has
  // already defined or supplies neither, and a context whose terms are being
  // defined has already been read as a map
  assert((local_context == nullptr) == (defined == nullptr));
  assert(local_context == nullptr || local_context->is_object());

  if (is_keyword(value)) {
    return value;
  }

  if (has_keyword_form(value)) {
    return std::nullopt;
  }

  if (local_context != nullptr && local_context->defines(value)) {
    const auto iterator{defined->find(value)};
    if (iterator == defined->cend() || !iterator->second) {
      create_term_definition(state, active_context, *local_context, value,
                             *defined, context_pointer);
    }
  }

  const auto term{active_context.terms.find(value)};
  if (term != active_context.terms.cend() && term->second.iri.has_value() &&
      is_keyword(term->second.iri.value())) {
    return term->second.iri;
  }

  if (vocabulary && term != active_context.terms.cend()) {
    return term->second.iri;
  }

  if (value.find(':', 1) != JSON::String::npos) {
    // The term has the form of a compact IRI, so split at the first colon.
    const auto colon{value.find(':')};
    const auto prefix{value.substr(0, colon)};
    const auto suffix{value.substr(colon + 1)};
    if (prefix == "_" || suffix.starts_with("//")) {
      return value;
    }

    if (local_context != nullptr && local_context->defines(prefix)) {
      const auto iterator{defined->find(prefix)};
      if (iterator == defined->cend() || !iterator->second) {
        create_term_definition(state, active_context, *local_context, prefix,
                               *defined, context_pointer);
      }
    }

    const auto definition{active_context.terms.find(prefix)};
    if (definition != active_context.terms.cend() &&
        definition->second.iri.has_value() && definition->second.prefix) {
      return definition->second.iri.value() + suffix;
    }

    // The value is only already an IRI when its prefix is a valid scheme.
    // Otherwise it is resolved against the vocabulary or document base below.
    if (URI::is_scheme(prefix)) {
      return value;
    }
  }

  if (vocabulary && active_context.vocabulary.has_value()) {
    return active_context.vocabulary.value() + value;
  }

  if (document_relative && active_context.base.has_value()) {
    // The base is read outside what follows, as a caller that supplies one the
    // parser cannot read is answered with that rather than with an identifier
    // left unresolved
    const auto base{URI::from_iri(active_context.base.value())};
    // Expansion builds identifiers without validating them, so a value the
    // parser cannot read is carried through as it stands rather than
    // surfacing as an exception of another module's kind (JSON-LD 1.1 API
    // Section 5.2 step 5)
    try {
      return URI::from_iri(value).resolve_from(base).recompose();
    } catch (const URIParseError &) {
      return value;
    }
  }

  return value;
}

} // namespace sourcemeta::core
