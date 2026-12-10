#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonld.h>
#include <sourcemeta/core/jsonpointer.h>

#include "jsonld_algorithms.h"
#include "jsonld_keywords.h"

#include <cassert>  // assert
#include <optional> // std::nullopt
#include <utility>  // std::move

namespace sourcemeta::core {

// Run the expansion algorithm on a top-level input document and normalise the
// result into the expanded document form (JSON-LD 1.1 API Section 5.1).
auto run_expansion(ExpansionState &state, ActiveContext &active_context,
                   const JSON &input) -> JSON {
  auto expanded{
      expand(state, active_context, std::nullopt, input, EMPTY_WEAK_POINTER)};

  // A top-level map containing only @graph is replaced by its value.
  if (expanded.is_object() && expanded.object_size() == 1 &&
      expanded.defines(KEYWORD_GRAPH, KEYWORD_GRAPH_HASH)) {
    expanded = expanded.at(KEYWORD_GRAPH, KEYWORD_GRAPH_HASH);
  }

  if (expanded.is_object()) {
    // A map that names nothing but which node it is, or nothing at all, is
    // already dropped where free-floating values are, and the only member
    // that stands in for the whole document carries an array, so whatever
    // arrives here as a map has something left to say
    assert(!expanded.empty() &&
           !(expanded.object_size() == 1 &&
             expanded.defines(KEYWORD_ID, KEYWORD_ID_HASH)));
    auto result{JSON::make_array()};
    result.push_back(std::move(expanded));
    return result;
  }

  if (!expanded.is_array()) {
    return JSON::make_array();
  }

  return expanded;
}

// Set up the shared expansion state and initial active context from the public
// entry-point arguments.
auto initialise_expansion(const JSONLDResolver &resolver,
                          const JSONLDExpandDropCallback *const drop_callback,
                          const JSON::StringView base_iri,
                          const JSONLDVersion version, ExpansionState &state,
                          ActiveContext &active_context) -> void {
  state.resolver = &resolver;
  state.drop_callback = drop_callback;
  state.processing_1_0 = version == JSONLDVersion::V1_0;
  active_context.processing_1_0 = state.processing_1_0;
  if (!base_iri.empty()) {
    active_context.base = JSON::String{base_iri};
    state.document_base = JSON::String{base_iri};
  }
}

// Process the expansion context the caller supplies. It is not part of the
// input document, and the error contract is that a pointer locates a position
// in that document, so what goes wrong in it reports at the document root. An
// empty pointer alone is not enough, as the terms it defines build positions
// of their own from names only this context carries, and so do the scoped
// contexts among them once they are processed after the fact
auto process_expansion_context(ExpansionState &state,
                               ActiveContext &active_context,
                               const JSON &context) -> void {
  const ForeignContextScope origin{state, to_pointer(EMPTY_WEAK_POINTER)};
  try {
    process_context(state, active_context, context, EMPTY_WEAK_POINTER);
  } catch (const JSONLDError &error) {
    throw JSONLDError(error.message(), EMPTY_WEAK_POINTER);
  }
}

} // namespace sourcemeta::core

namespace sourcemeta::core {

auto jsonld_expand(const JSON &input, const JSON::StringView base_iri,
                   const JSONLDResolver &resolver, const JSONLDVersion version,
                   const JSONLDExpandDropCallback &drop_callback) -> JSON {
  ExpansionState state;
  ActiveContext active_context;
  initialise_expansion(resolver, &drop_callback, base_iri, version, state,
                       active_context);
  return run_expansion(state, active_context, input);
}

auto jsonld_expand(const JSON &input, const JSON &expand_context,
                   const JSON::StringView base_iri,
                   const JSONLDResolver &resolver, const JSONLDVersion version,
                   const JSONLDExpandDropCallback &drop_callback) -> JSON {
  ExpansionState state;
  ActiveContext active_context;
  initialise_expansion(resolver, &drop_callback, base_iri, version, state,
                       active_context);
  // A context may arrive as the document that carries it, in which case the
  // entry inside is what gets processed
  const JSON *context{&expand_context};
  if (expand_context.is_object() &&
      expand_context.defines(KEYWORD_CONTEXT, KEYWORD_CONTEXT_HASH)) {
    context = &expand_context.at(KEYWORD_CONTEXT, KEYWORD_CONTEXT_HASH);
  }

  process_expansion_context(state, active_context, *context);
  return run_expansion(state, active_context, input);
}

auto jsonld_compact(const JSON &input, const JSON &context,
                    const JSON::StringView base_iri,
                    const JSONLDResolver &resolver, const JSONLDVersion version,
                    const bool compact_arrays, const bool compact_to_relative)
    -> JSON {
  // Compaction operates on input already in expanded document form. Callers
  // that hold a non-expanded document expand it first.
  assert(jsonld_is_expanded(input));

  ExpansionState state;
  ActiveContext active_context;
  initialise_expansion(resolver, nullptr, base_iri, version, state,
                       active_context);
  active_context.compact_to_relative = compact_to_relative;
  const JSON *local_context{&context};
  if (context.is_object() &&
      context.defines(KEYWORD_CONTEXT, KEYWORD_CONTEXT_HASH)) {
    local_context = &context.at(KEYWORD_CONTEXT, KEYWORD_CONTEXT_HASH);
  }

  process_context(state, active_context, *local_context, EMPTY_WEAK_POINTER);

  const auto inverse_context{create_inverse_context(active_context)};
  auto result{compact(state, active_context, inverse_context, std::nullopt,
                      input, compact_arrays)};

  // A top-level array becomes a node with a single @graph entry.
  if (result.is_array()) {
    if (result.empty()) {
      result = JSON::make_object();
    } else {
      const auto graph_alias{compact_iri(active_context, inverse_context,
                                         JSON::String{KEYWORD_GRAPH}, nullptr,
                                         true, false)};
      auto wrapper{JSON::make_object()};
      wrapper.assign_assume_new(graph_alias, std::move(result));
      result = std::move(wrapper);
    }
  }

  // The compacted document carries the context it was compacted against, unless
  // that context is empty.
  if ((local_context->is_object() && !local_context->empty()) ||
      (local_context->is_array() && !local_context->empty()) ||
      local_context->is_string()) {
    result.assign_assume_new(keyword_context(), JSON{*local_context});
  }

  return result;
}

auto jsonld_flatten(const JSON &input) -> JSON {
  // Flattening operates on input already in expanded document form. Callers
  // that hold a non-expanded document expand it first.
  assert(jsonld_is_expanded(input));

  BlankNodeState state;
  return flatten(state, input);
}

auto jsonld_flatten(const JSON &input, const JSON &context,
                    const JSON::StringView base_iri,
                    const JSONLDResolver &resolver, const JSONLDVersion version,
                    const bool compact_arrays) -> JSON {
  // A null context asks for no compaction, so the flattened expanded output
  // goes back as it stands: the entry point compacts only "if context is not
  // null", and the parameter is documented as keeping the result in expanded
  // form (JSON-LD 1.1 API Section 9.1)
  if (context.is_null()) {
    return jsonld_flatten(input);
  }

  // The flattened expanded output is compacted against the given context.
  return jsonld_compact(jsonld_flatten(input), context, base_iri, resolver,
                        version, compact_arrays);
}

} // namespace sourcemeta::core
