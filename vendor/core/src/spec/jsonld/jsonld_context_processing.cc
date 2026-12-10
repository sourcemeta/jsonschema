#include <sourcemeta/core/numeric.h>
#include <sourcemeta/core/uri.h>

#include "jsonld_algorithms.h"
#include "jsonld_keywords.h"

#include <cassert>  // assert
#include <memory>   // std::make_shared
#include <optional> // std::optional, std::nullopt
#include <utility>  // std::move, std::pair
#include <vector>   // std::vector

namespace sourcemeta::core {

namespace {

// The absolute IRI a reference names, which is the only form the resolver
// accepts. A reference that is not a URI at all, and one that no base could
// make absolute, both name nothing to load (JSON-LD 1.1 API Section 4.1.2 step
// 5.2.1)
auto absolute_reference(const std::optional<JSON::String> &base,
                        const JSON::String &reference)
    -> std::optional<JSON::String> {
  try {
    auto resolved{reference};
    if (base.has_value()) {
      resolved = URI::from_iri(resolved)
                     .resolve_from(URI::from_iri(base.value()))
                     .recompose();
    }

    if (!URI::from_iri(resolved).is_absolute()) {
      return std::nullopt;
    }

    return resolved;
  } catch (const URIParseError &) {
    return std::nullopt;
  }
}

// What the resolver answers with, where an error of this library's own kind
// coming out of it would otherwise reach the caller carrying a position that
// belongs to another document
auto resolve(const JSONLDResolver &resolver, const JSON::String &reference)
    -> std::optional<JSON> {
  try {
    return resolver(reference);
  } catch (const JSONLDError &) {
    return std::nullopt;
  }
}

// The base IRI a value sets, resolved against the current one when there is
// one. A string the parser rejects, and a relative reference with no base to
// resolve it against, both name no base (JSON-LD 1.1 API Section 4.1.2 steps
// 5.7.3 to 5.7.5)
auto resolved_base(const std::optional<JSON::String> &base,
                   const JSON::String &value) -> std::optional<JSON::String> {
  try {
    if (base.has_value()) {
      return URI::from_iri(value)
          .resolve_from(URI::from_iri(base.value()))
          .recompose();
    }

    if (URI::from_iri(value).is_absolute()) {
      return value;
    }
  } catch (const URIParseError &) {
    return std::nullopt;
  }

  return std::nullopt;
}

// The version number, which the JSON library holds as a real or as an exact
// decimal depending on how the input spells it, and which both representations
// may name (JSON-LD 1.1 API Section 4.1.2 step 5.5.1). Trailing zeros come off
// first, so that every spelling of the value lands on the same exponent, and
// an exponent that does not match then settles the comparison without the
// digits of either side having to be aligned
auto is_version_1_1(const JSON &version) -> bool {
  static const Decimal VERSION_1_1{"1.1"};
  if (version.is_real()) {
    return version.to_real() == 1.1;
  }

  if (!version.is_decimal()) {
    return false;
  }

  const auto reduced{version.to_decimal().reduce()};
  return reduced.same_quantum(VERSION_1_1) && reduced == VERSION_1_1;
}

// A context merged with an imported one (JSON-LD 1.1 API Section 4.1.2 step
// 5.6.8) holds entries from two documents, and only the ones the input spells
// out have a position in it. An error on an entry that came from the imported
// document alone is located at the reference that loaded it instead.
auto is_input_authored(const JSONLDError &error, const JSON &context,
                       const WeakPointer &location) -> bool {
  const auto &pointer{error.pointer()};
  // Everything the merged context is held to account for is one of its
  // entries, so what reports against it reaches past the context itself
  assert(pointer.size() > location.size());
  // The merged context is a map, so the step past its own position names an
  // entry of it rather than an index
  const auto &token{pointer.at(location.size())};
  assert(token.is_property());
  return context.defines(token.to_property());
}

// The origin a context reached from the given location reports against. A
// reference that sits inside content the input does not spell out keeps the
// outermost input location, which is the only one the document has
auto foreign_origin(const ExpansionState &state, const WeakPointer &location)
    -> std::optional<Pointer> {
  if (state.foreign_context_location.has_value()) {
    return state.foreign_context_location;
  }

  return to_pointer(location);
}

// A context named by a string, which is retrieved and processed in place
// of the name (JSON-LD 1.1 API Section 4.1.2)
auto process_remote_context(ExpansionState &state,
                            ActiveContext &active_context, const JSON &context,
                            const WeakPointer &location) -> void {
  const auto resolved{
      absolute_reference(state.context_resolution_base(), context.to_string())};
  if (!resolved.has_value()) {
    throw JSONLDError("Loading document failed", location);
  }

  const auto &reference{resolved.value()};

  bool already_loaded{false};
  for (const auto &loaded : state.remote_context_chain) {
    if (loaded == reference) {
      already_loaded = true;
      break;
    }
  }

  // A scoped context being validated stops at a reference that is already
  // loading rather than treating it as recursion (JSON-LD 1.1 API Section
  // 4.1.2 step 5.2.2)
  if (already_loaded && !state.validate_scoped_context) {
    return;
  }

  if (already_loaded) {
    // A scoped context can be loaded again on purpose, so JSON-LD 1.1
    // withdrew the recursion error and treats meeting a context already
    // in the chain as reaching the limit on how many may be loaded
    // (JSON-LD 1.1 API Section 4.1.2 step 5.2.3)
    if (state.processing_1_0) {
      throw JSONLDError("Recursive context inclusion", location);
    }

    throw JSONLDError("Context overflow", location);
  }
  if (state.remote_context_chain.size() >=
      ExpansionState::MAXIMUM_REMOTE_CONTEXTS) {
    throw JSONLDError("Context overflow", location);
  }
  // Step 5.2.4: "If context was previously dereferenced, then the
  // processor MUST NOT do a further dereference, and context is set to the
  // previously established internal representation", with the note that
  // "Only the @context entry need be retained", which is why the cache
  // holds that entry rather than the document (JSON-LD 1.1 API
  // Section 4.1.2 step 5.2.4)
  const auto dereferenced{state.remote_documents.find(reference)};
  const JSON *context_entry{nullptr};
  if (dereferenced != state.remote_documents.cend()) {
    context_entry = &dereferenced->second;
  } else {
    // Every entry point hands the state the address of a resolver, so
    // what stands to be settled is whether that resolver holds anything
    assert(state.resolver != nullptr);
    if (!*state.resolver) {
      throw JSONLDError("Loading remote context failed", location);
    }
    const auto document{resolve(*state.resolver, reference)};
    if (!document.has_value()) {
      throw JSONLDError("Loading remote context failed", location);
    }
    const auto *loaded{
        document->is_object()
            ? document->try_at(KEYWORD_CONTEXT, KEYWORD_CONTEXT_HASH)
            : nullptr};
    if (loaded == nullptr) {
      throw JSONLDError("Invalid remote context", location);
    }
    context_entry =
        &state.remote_documents.emplace(reference, *loaded).first->second;
  }
  const RemoteContextScope chain{state.remote_context_chain, reference};
  // A scoped context the loaded document defines is processed again when
  // its term comes into use, long after this location is out of reach, so
  // the reference is recorded for it to report against
  const ForeignContextScope origin{state, foreign_origin(state, location)};
  try {
    // A loaded remote context is processed with the default propagation.
    process_context(state, active_context, *context_entry, location);
  } catch (const JSONLDError &error) {
    // The offending entries live in the remote document, whose keys have
    // no position in the input, so the error is located at the reference
    // that loaded it
    throw JSONLDError(error.message(), location);
  }
}

// The @import entry of a context, which names a remote context that the
// local one is merged over (JSON-LD 1.1 API Section 4.1.2)
auto process_import(ExpansionState &state, ActiveContext &active_context,
                    const JSON &context, const WeakPointer &location,
                    const bool propagate, const bool saved_protected) -> bool {
  const auto *import_entry{context.try_at(KEYWORD_IMPORT, KEYWORD_IMPORT_HASH)};
  if (import_entry == nullptr) {
    return false;
  }

  const auto &import{*import_entry};
  if (!import.is_string()) {
    throw JSONLDError("Invalid @import value", location, {KEYWORD_IMPORT});
  }
  // What cannot be dereferenced is a loading failure (JSON-LD 1.1 API
  // Section 4.1.2 step 5.6.5)
  const auto resolved{
      absolute_reference(state.context_resolution_base(), import.to_string())};
  if (!resolved.has_value()) {
    throw JSONLDError("Loading remote context failed", location,
                      {KEYWORD_IMPORT});
  }

  const auto &reference{resolved.value()};
  assert(state.resolver != nullptr);
  if (!*state.resolver) {
    throw JSONLDError("Loading remote context failed", location,
                      {KEYWORD_IMPORT});
  }
  const auto document{resolve(*state.resolver, reference)};
  if (!document.has_value()) {
    throw JSONLDError("Loading remote context failed", location,
                      {KEYWORD_IMPORT});
  }
  const auto *imported_context{
      document->is_object()
          ? document->try_at(KEYWORD_CONTEXT, KEYWORD_CONTEXT_HASH)
          : nullptr};
  if (imported_context == nullptr || !imported_context->is_object()) {
    throw JSONLDError("Invalid remote context", location, {KEYWORD_IMPORT});
  }
  if (imported_context->defines(KEYWORD_IMPORT, KEYWORD_IMPORT_HASH)) {
    throw JSONLDError("Invalid context entry", location, {KEYWORD_IMPORT});
  }
  // Merge the imported entries with the current ones, the current ones
  // overriding, and process the result as a single context.
  auto merged{JSON{*imported_context}};
  for (const auto &entry : context.as_object()) {
    if (!entry.key_equals(KEYWORD_IMPORT, KEYWORD_IMPORT_HASH)) {
      merged.assign(entry.first, entry.second);
    }
  }
  // The merged context holds entries from two documents, so a scoped
  // context defined among the ones only the imported document carries is
  // reported against the entry that merged them in, while the input's own
  // entries keep their position
  auto import_location{foreign_origin(state, location)};
  if (!state.foreign_context_location.has_value()) {
    import_location.value().push_back(JSON::String{KEYWORD_IMPORT});
  }
  const ForeignContextScope origin{state, std::move(import_location), &context};
  // An import reached from inside a term's scoped context can name a
  // reference that is already merging, and the one-level rule above cannot
  // see it, so the chain would recurse without bound. Nothing in the
  // specification bounds it, so the bound here is the processor's own, and
  // overrunning it raises the error the specification gives for the one
  // chain it does bound (JSON-LD 1.1 API Section 4.1.2 step 5.2.3)
  const NestingDepthScope import_scope{state.import_depth};
  if (state.import_depth > ExpansionState::MAXIMUM_IMPORT_DEPTH) {
    throw JSONLDError("Context overflow", location, {KEYWORD_IMPORT});
  }
  try {
    process_context(state, active_context, merged, location, propagate);
  } catch (const JSONLDError &error) {
    if (is_input_authored(error, context, location)) {
      throw;
    }
    throw JSONLDError(error.message(), location, {KEYWORD_IMPORT});
  }
  state.context_protected = saved_protected;

  return true;
}

// A null context, which clears the active context (JSON-LD 1.1 API
// Section 4.1.2)
auto process_null_context(ExpansionState &state, ActiveContext &active_context,
                          const WeakPointer &location,
                          const bool effective_propagate) -> void {
  if (!state.protected_override) {
    for (const auto &entry : active_context.terms) {
      if (entry.second.is_protected) {
        throw JSONLDError("Invalid context nullification", location);
      }
    }
  }
  // Nullifying the context resets to the initial context, whose base is
  // the document base. The relativise option and the processing mode are
  // processing state rather than context state, so they survive the reset.
  const bool relativise{active_context.compact_to_relative};
  // What a scope reverts to outlives the nullification inside it, or the
  // nodes below would never regain the context the scope was entered from
  // (JSON-LD 1.1 API Section 4.1.2 step 5.1.2)
  auto saved_previous{effective_propagate ? nullptr : active_context.previous};
  active_context = ActiveContext{};
  active_context.base = state.document_base;
  active_context.compact_to_relative = relativise;
  active_context.processing_1_0 = state.processing_1_0;
  active_context.previous = std::move(saved_previous);
}

// The @base entry of a context, which a remote context does not carry
// (JSON-LD 1.1 API Section 4.1.2)
auto process_base_entry(ExpansionState &state, ActiveContext &active_context,
                        const JSON &context, const WeakPointer &location)
    -> void {
  const auto *base_entry{state.remote_context_chain.empty()
                             ? context.try_at(KEYWORD_BASE, KEYWORD_BASE_HASH)
                             : nullptr};
  if (base_entry == nullptr) {
    return;
  }

  const auto &base{*base_entry};
  if (base.is_null()) {
    active_context.base = std::nullopt;
  } else if (!base.is_string()) {
    throw JSONLDError("Invalid base IRI", location, {KEYWORD_BASE});
  } else {
    auto resolved{resolved_base(active_context.base, base.to_string())};
    if (!resolved.has_value()) {
      throw JSONLDError("Invalid base IRI", location, {KEYWORD_BASE});
    }

    active_context.base = std::move(resolved);
  }
}

// The @vocab entry of a context (JSON-LD 1.1 API Section 4.1.2)
auto process_vocabulary_entry(ExpansionState &state,
                              ActiveContext &active_context,
                              const JSON &context, const WeakPointer &location)
    -> void {
  const auto *vocabulary_entry{
      context.try_at(KEYWORD_VOCAB, KEYWORD_VOCAB_HASH)};
  if (vocabulary_entry == nullptr) {
    return;
  }

  const auto &vocabulary{*vocabulary_entry};
  if (vocabulary.is_null()) {
    active_context.vocabulary = std::nullopt;
  } else if (!vocabulary.is_string()) {
    throw JSONLDError("Invalid vocab mapping", location, {KEYWORD_VOCAB});
  } else {
    const auto &vocabulary_string{vocabulary.to_string()};
    // In 1.0, @vocab must be an absolute IRI or blank node identifier.
    if (state.processing_1_0 && !vocabulary_string.contains(':')) {
      throw JSONLDError("Invalid vocab mapping", location, {KEYWORD_VOCAB});
    }
    auto mapping{expand_iri(state, active_context, vocabulary_string, true,
                            true, nullptr, nullptr, EMPTY_WEAK_POINTER)};
    // Step 5.8.3: "If it is not an IRI, or a blank node identifier, an
    // invalid vocab mapping error has been detected". The expansion is
    // what has to pass, since a relative reference is admitted here and
    // resolved against the base (JSON-LD 1.1 API Section 4.1.2 step 5.8.3)
    if (!mapping.has_value() ||
        (!URI::is_iri(mapping.value()) && !is_blank_node(mapping.value()))) {
      throw JSONLDError("Invalid vocab mapping", location, {KEYWORD_VOCAB});
    }
    active_context.vocabulary = std::move(mapping);
  }
}

// The @language entry of a context (JSON-LD 1.1 API Section 4.1.2)
auto process_language_entry(ActiveContext &active_context, const JSON &context,
                            const WeakPointer &location) -> void {
  const auto *language_entry{
      context.try_at(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH)};
  if (language_entry == nullptr) {
    return;
  }

  const auto &language{*language_entry};
  if (language.is_null()) {
    active_context.default_language = std::nullopt;
  } else if (!language.is_string()) {
    throw JSONLDError("Invalid default language", location, {KEYWORD_LANGUAGE});
  } else {
    active_context.default_language = language.to_string();
  }
}

// The @direction entry of a context (JSON-LD 1.1 API Section 4.1.2)
auto process_direction_entry(ExpansionState &state,
                             ActiveContext &active_context, const JSON &context,
                             const WeakPointer &location) -> void {
  const auto *direction_entry{
      context.try_at(KEYWORD_DIRECTION, KEYWORD_DIRECTION_HASH)};
  if (direction_entry == nullptr) {
    return;
  }

  if (state.processing_1_0) {
    throw JSONLDError("Invalid context entry", location, {KEYWORD_DIRECTION});
  }

  const auto &direction{*direction_entry};
  if (direction.is_null()) {
    active_context.default_direction = std::nullopt;
  } else if (!direction.is_string()) {
    throw JSONLDError("Invalid base direction", location, {KEYWORD_DIRECTION});
  } else {
    const auto &direction_string{direction.to_string()};
    if (direction_string != "ltr" && direction_string != "rtl") {
      throw JSONLDError("Invalid base direction", location,
                        {KEYWORD_DIRECTION});
    }
    active_context.default_direction = direction_string;
  }
}

// The @propagate entry of a context (JSON-LD 1.1 API Section 4.1.2)
auto process_propagate_entry(ExpansionState &state, const JSON &context,
                             const WeakPointer &location) -> void {
  const auto *propagate_entry{
      context.try_at(KEYWORD_PROPAGATE, KEYWORD_PROPAGATE_HASH)};
  if (propagate_entry == nullptr) {
    return;
  }

  if (state.processing_1_0) {
    throw JSONLDError("Invalid context entry", location, {KEYWORD_PROPAGATE});
  }

  if (!propagate_entry->is_boolean()) {
    throw JSONLDError("Invalid @propagate value", location,
                      {KEYWORD_PROPAGATE});
  }
}
} // namespace

// Context Processing (JSON-LD 1.1 API Section 4.1.2)
auto process_context(ExpansionState &state, ActiveContext &active_context,
                     const JSON &local_context, const WeakPointer &pointer,
                     const bool propagate) -> void {
  std::vector<std::pair<const JSON *, WeakPointer>> contexts;
  if (local_context.is_array()) {
    std::size_t index{0};
    for (const auto &item : local_context.as_array()) {
      contexts.emplace_back(&item, pointer.concat(index));
      index += 1;
    }
  } else {
    contexts.emplace_back(&local_context, pointer);
  }

  // The @propagate flag is read once from a top-level map context, before the
  // contexts are processed (JSON-LD 1.1 API Section 4.1.2 steps 2 and 3). A
  // non-boolean value is reported per entry by the loop below.
  bool effective_propagate{propagate};
  if (local_context.is_object()) {
    if (const auto *propagate_entry{
            local_context.try_at(KEYWORD_PROPAGATE, KEYWORD_PROPAGATE_HASH)};
        propagate_entry != nullptr && propagate_entry->is_boolean()) {
      effective_propagate = propagate_entry->to_boolean();
    }
  }
  if (!effective_propagate && !active_context.previous) {
    auto snapshot{std::make_shared<ActiveContext>(active_context)};
    snapshot->previous = nullptr;
    active_context.previous = snapshot;
  }

  for (const auto &[entry_pointer, location] : contexts) {
    const auto &context{*entry_pointer};
    if (context.is_null()) {
      process_null_context(state, active_context, location,
                           effective_propagate);
      continue;
    }

    if (context.is_string()) {
      process_remote_context(state, active_context, context, location);
      continue;
    }

    if (!context.is_object()) {
      throw JSONLDError("Invalid local context", location);
    }

    if (const auto *version{
            context.try_at(KEYWORD_VERSION, KEYWORD_VERSION_HASH)};
        version != nullptr && !is_version_1_1(*version)) {
      throw JSONLDError("Invalid @version value", location, {KEYWORD_VERSION});
    }
    if (state.processing_1_0 &&
        context.defines(KEYWORD_VERSION, KEYWORD_VERSION_HASH)) {
      throw JSONLDError("Processing mode conflict", location,
                        {KEYWORD_VERSION});
    }
    // The entries 1.1 introduced are refused where the algorithm reaches
    // them, so each names itself and none stands in for an entry judged
    // earlier (JSON-LD 1.1 API Section 4.1.2 step 5.6.1)
    if (state.processing_1_0) {
      if (context.defines(KEYWORD_IMPORT, KEYWORD_IMPORT_HASH)) {
        throw JSONLDError("Invalid context entry", location, {KEYWORD_IMPORT});
      }

      if (context.defines(KEYWORD_PROTECTED, KEYWORD_PROTECTED_HASH)) {
        throw JSONLDError("Invalid context entry", location,
                          {KEYWORD_PROTECTED});
      }
    }

    // @protected applies to imported terms too, so it is set before @import.
    const bool saved_protected{state.context_protected};
    if (const auto *protected_entry{
            context.try_at(KEYWORD_PROTECTED, KEYWORD_PROTECTED_HASH)}) {
      if (!protected_entry->is_boolean()) {
        throw JSONLDError("Invalid @protected value", location,
                          {KEYWORD_PROTECTED});
      }
      state.context_protected = protected_entry->to_boolean();
    }

    if (process_import(state, active_context, context, location, propagate,
                       saved_protected)) {
      continue;
    }

    process_base_entry(state, active_context, context, location);

    process_vocabulary_entry(state, active_context, context, location);

    process_language_entry(active_context, context, location);

    // (JSON-LD 1.1 API Section 4.1.2 step 5.10)
    process_direction_entry(state, active_context, context, location);

    // The flag itself is read before the entries are, so that a context that
    // does not propagate is remembered first, and only what it says is judged
    // here (JSON-LD 1.1 API Section 4.1.2 step 5.11)
    process_propagate_entry(state, context, location);

    DefinedTerms defined;
    // An import entry is consumed where the two documents are merged above,
    // so none stands among the entries terms are made from
    assert(!context.defines(KEYWORD_IMPORT, KEYWORD_IMPORT_HASH));
    for (const auto &entry : context.as_object()) {
      const auto &name{entry.first};
      if (entry.key_equals(KEYWORD_BASE, KEYWORD_BASE_HASH) ||
          entry.key_equals(KEYWORD_VOCAB, KEYWORD_VOCAB_HASH) ||
          entry.key_equals(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH) ||
          entry.key_equals(KEYWORD_VERSION, KEYWORD_VERSION_HASH) ||
          entry.key_equals(KEYWORD_DIRECTION, KEYWORD_DIRECTION_HASH) ||
          entry.key_equals(KEYWORD_PROPAGATE, KEYWORD_PROPAGATE_HASH) ||
          entry.key_equals(KEYWORD_PROTECTED, KEYWORD_PROTECTED_HASH)) {
        continue;
      }
      create_term_definition(state, active_context, context, name, defined,
                             location);
    }

    state.context_protected = saved_protected;
  }
}

} // namespace sourcemeta::core
