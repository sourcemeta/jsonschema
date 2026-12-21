#include <sourcemeta/core/json.h>
#include <sourcemeta/core/langtag.h>

#include "jsonld_algorithms.h"
#include "jsonld_keywords.h"

#include <algorithm> // std::ranges::find
#include <cassert>   // assert
#include <optional>  // std::optional

namespace sourcemeta::core {

namespace {

auto container_includes(const TermDefinition *const definition,
                        const JSON::StringView keyword) -> bool {
  if (definition == nullptr) {
    return false;
  }
  return std::ranges::find(definition->container, keyword) !=
         definition->container.cend();
}

} // namespace

auto compact_value(const ActiveContext &active_context,
                   const JSON &inverse_context,
                   const std::optional<JSON::String> &active_property,
                   const JSON &value) -> JSON {
  const TermDefinition *definition{nullptr};
  if (active_property.has_value()) {
    const auto iterator{active_context.terms.find(active_property.value())};
    if (iterator != active_context.terms.cend()) {
      definition = &iterator->second;
    }
  }

  const auto language{effective_language(definition, active_context)};
  const auto direction{effective_direction(definition, active_context)};
  const bool index_ok{!value.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH) ||
                      container_includes(definition, KEYWORD_INDEX)};

  if (value.defines(KEYWORD_ID, KEYWORD_ID_HASH)) {
    // An identifier is a string in expanded form, which the entry point holds
    // the input to
    const auto &identifier{value.at(KEYWORD_ID, KEYWORD_ID_HASH)};
    assert(identifier.is_string());
    // A node carrying anything beyond its name and an index is never handed
    // over, for the reason the caller reads out
    assert(value.object_size() ==
           (value.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH) ? 2U : 1U));
    if (index_ok && definition != nullptr &&
        definition->type_mapping.has_value()) {
      if (definition->type_mapping.value() == KEYWORD_ID) {
        return JSON{compact_iri(active_context, inverse_context,
                                identifier.to_string(), nullptr, false, false)};
      }
      if (definition->type_mapping.value() == KEYWORD_VOCAB) {
        return JSON{compact_iri(active_context, inverse_context,
                                identifier.to_string(), nullptr, true, false)};
      }
    }
  } else {
    // A caller hands this either a value object or a node reference, so an
    // object carrying no identifier carries a value
    assert(value.defines(KEYWORD_VALUE, KEYWORD_VALUE_HASH));
    const auto &contents{value.at(KEYWORD_VALUE, KEYWORD_VALUE_HASH)};
    const bool has_type{value.defines(KEYWORD_TYPE, KEYWORD_TYPE_HASH)};
    const bool type_matches{
        has_type && definition != nullptr &&
        definition->type_mapping.has_value() &&
        definition->type_mapping.value() ==
            value.at(KEYWORD_TYPE, KEYWORD_TYPE_HASH).to_string()};
    // A term may refuse to carry any type at all, which is asked separately
    // from whether the type stated is the one it carries
    const bool type_refused{definition != nullptr &&
                            definition->type_mapping.has_value() &&
                            definition->type_mapping.value() == KEYWORD_NONE};
    const bool type_disabled{type_refused || (has_type && !type_matches)};

    if (type_matches && index_ok) {
      return contents;
    }
    if (type_disabled) {
      // Value compaction is disabled, but the @type IRI is still compacted in
      // the full form below.
    } else if (!contents.is_string()) {
      if (index_ok) {
        return contents;
      }
    } else {
      const bool language_matches{
          value.defines(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH)
              ? (language.has_value() &&
                 langtag_equals(
                     value.at(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH)
                         .to_string(),
                     language.value()))
              : !language.has_value()};
      const bool direction_matches{
          value.defines(KEYWORD_DIRECTION, KEYWORD_DIRECTION_HASH)
              ? (direction.has_value() &&
                 value.at(KEYWORD_DIRECTION, KEYWORD_DIRECTION_HASH)
                         .to_string() == direction.value())
              : !direction.has_value()};
      if (language_matches && direction_matches && index_ok) {
        return contents;
      }
    }
  }

  // Full form: keep the value object but alias its keyword keys and compact the
  // @type and @id IRIs.
  auto result{JSON::make_object()};
  for (const auto &entry : value.as_object()) {
    const auto key{compact_iri(active_context, inverse_context, entry.first,
                               nullptr, true, false)};
    if (entry.first == KEYWORD_TYPE) {
      // A value object names its type as one IRI held in a string, and the
      // only other shape reaching here is a node reference carrying nothing
      // beyond its identifier and an index, which has no type at all, so no
      // type array arrives (JSON-LD 1.1 API Section 6.3.2 step 5)
      assert(entry.second.is_string());
      result.assign_assume_new(
          key,
          JSON{compact_iri(active_context, inverse_context,
                           entry.second.to_string(), nullptr, true, false)});
      // As above, an identifier is a string
    } else if (entry.first == KEYWORD_ID) {
      assert(entry.second.is_string());
      result.assign_assume_new(
          key,
          JSON{compact_iri(active_context, inverse_context,
                           entry.second.to_string(), nullptr, false, false)});
    } else {
      result.assign_assume_new(key, JSON{entry.second});
    }
  }
  return result;
}

} // namespace sourcemeta::core
