#include <sourcemeta/core/jsonschema.h>

#include "helpers.h"

#include <algorithm>     // std::ranges::all_of, std::ranges::any_of
#include <cassert>       // assert
#include <cstdint>       // std::uint64_t
#include <deque>         // std::deque
#include <exception>     // std::rethrow_exception
#include <functional>    // std::equal_to
#include <memory>        // std::unique_ptr, std::make_unique
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <unordered_set> // std::unordered_set
#include <utility>       // std::move
#include <vector>        // std::vector

namespace sourcemeta::core {

namespace {

auto is_skippable_metaschema_reference(const WeakPointer &pointer,
                                       const std::string &destination) -> bool {
  assert(!pointer.empty());
  assert(pointer.back().is_property());
  if (pointer.back().to_property() != "$schema") {
    return false;
  }

  return schema_is_official(destination);
}

using URISet = std::unordered_set<JSON::String, URIHash, std::equal_to<>>;

// A document that the walk read, beside the URI it asked for. A document also
// answers to whatever identifier it declares, but what the walk asked for is
// what the caller has to fetch, so that is what an edge reports
struct Fetched {
  SchemaResolverResult document;
  JSON::String identifier;
};

// A reference that nothing answers for yet, which owns what reporting it takes
// for as long as the walk may still come to settle it
struct Deferred {
  JSON::String origin;
  Pointer pointer;
  JSON::String destination;
  // The fragment of the URI the reference resolves to, as whether it names a
  // place within what the caller holds is a question the document part alone
  // cannot answer
  std::optional<JSON::String> fragment;
};

// What the walk carries from one document to the next
struct Walk {
  const SchemaWalker &walker;
  const SchemaResolver &resolver;
  const SchemaDependencyCallback &callback;
  std::string_view default_dialect;
  std::uint64_t limit;
  std::uint64_t remaining;
  URISet accounted;
  const SchemaDependenciesOptions::AccountedPredicate &accounted_predicate;
  const SchemaDependenciesOptions::AccountedCallback &accounted_callback;
  std::vector<Deferred> deferred;
  std::deque<Fetched> pending;
};

// Whatever the caller holds counts here too, and whatever this comes to
// account for is handed back, which is how several walks of one span agree on
// what has been read and what a reference still needs. Whatever the walk read
// answers for itself, as what it holds is a schema document whole, so only the
// caller is told the fragment, it being the one that may hold something a
// reference can name a place within and not the whole of
auto is_accounted(const Walk &walk, const JSON::StringView identifier,
                  const std::optional<JSON::StringView> fragment) -> bool {
  return walk.accounted.contains(identifier) ||
         (walk.accounted_predicate &&
          walk.accounted_predicate(identifier, fragment));
}

// What a deferral owns is a string of its own, which every reader of it takes
// a view of
auto fragment_of(const Deferred &deferred) -> std::optional<JSON::StringView> {
  if (!deferred.fragment.has_value()) {
    return std::nullopt;
  }

  return JSON::StringView{deferred.fragment.value()};
}

auto account(Walk &walk, const JSON::StringView identifier) -> void {
  if (walk.accounted.emplace(identifier).second && walk.accounted_callback) {
    walk.accounted_callback(identifier);
  }
}

// An official schema is never read, but the identifier it declares at its top
// still answers for it, whichever spelling a reference used to get here. What
// a document declares is a URI reference that, per JSON Schema 2020-12
// Section 8.2.1, "MUST resolve to an absolute-URI", and what it resolves
// against for a fetched document is the URI the walk asked for, per RFC 3986
// Section 5.1.3: "if a URI was used to retrieve the representation, that URI
// shall be considered the base URI"
auto declared_identifier(const Walk &walk, const JSON &document,
                         const SchemaBaseDialect base_dialect,
                         const std::string_view requested) -> JSON::String {
  const auto identifier{identify(document, base_dialect)};
  // A keyword the dialect in force does not define names no resource, whatever
  // the base dialect happens to call it, so what one holds answers for
  // nothing. This is what framing reads of such a document and what
  // sourcemeta::core::schema_reidentify refuses to write into one. Reading the
  // identifier first keeps the lookup off the path that declares nothing
  if (identifier.empty() ||
      !dialect_defines_identifier(
          walk.walker,
          vocabularies_with_embedded(document, walk.resolver, base_dialect,
                                     dialect(document, walk.default_dialect)),
          base_dialect)) {
    return {};
  }

  // Reading an official schema is the one thing the walk does not do, so an
  // identifier it could make nothing of leaves the answer standing under the
  // spelling that reached it rather than raising where nothing raises today
  if (!URI::is_uri_reference(identifier)) {
    return {};
  }

  URI declared{JSON::String{identifier}};
  declared.resolve_from(URI{JSON::String{requested}}).canonicalize();
  return declared.recompose();
}

// Every frame that the walk constructs spends from the same allowance, as how
// many of them it ends up needing is a function of what the resolver hands
// back rather than of the schema the caller passed in. A frame that ran past
// what was left of the allowance threw rather than returned, so what it holds
// is always within it
//
// Only framing is held to that allowance. The caller set it for this
// operation, so the frame that ran out reports it rather than whatever was
// left by then, while a limit error raised by the caller's own resolver or
// callback carries an allowance of theirs and travels untouched
auto frame_within(Walk &walk, const JSON &schema,
                  const std::string_view default_id,
                  const SchemaFrame::Paths &paths,
                  const std::string_view default_base)
    -> std::unique_ptr<SchemaFrame> {
  try {
    auto frame{std::make_unique<SchemaFrame>(
        SchemaFrame::Mode::References, schema, walk.walker, walk.resolver,
        walk.default_dialect, default_id,
        SchemaFrame::IdentifierMode::Additional, paths, default_base,
        walk.remaining)};
    assert(frame->location_count() <= walk.remaining);
    walk.remaining -= frame->location_count();
    return frame;
  } catch (const SchemaFrameLimitError &) {
    throw SchemaFrameLimitError{walk.limit};
  }
}

// Reading a document takes knowing which dialect it is written against, so one
// that answers with nothing, or whose answer names a meta-schema that nothing
// can produce, is not one the walk can go on from. Only failures the lookup
// itself produces land in these handlers, as whatever the caller's own
// resolver throws travels marked as foreign and passes them by, unchanged
//
// A meta-schema that a document carries within itself counts here, as reading
// consults the document before the resolver. One that another document carries
// does not, and deliberately so. Such a meta-schema is a resource of the
// document holding it, and reaching it from elsewhere would take keeping an
// index of every resource of every document the walk has read, which is the
// one thing it goes out of its way not to do, as it lets each document go as
// soon as it is done with it. To have it reached, answer for that meta-schema
// from the resolver passed in
auto dialect_in_force(const JSON &document, const SchemaResolver &resolver,
                      const std::string_view default_dialect)
    -> std::optional<SchemaBaseDialect> {
  try {
    return base_dialect(document, resolver, default_dialect);
  } catch (const SchemaUnknownBaseDialectError &) {
    return std::nullopt;
  } catch (const SchemaResolutionError &) {
    return std::nullopt;
  } catch (const SchemaKeywordError &) {
    // A dialect declaration that is not a string, or one that is no URI at
    // all, leaves the document carrying it with nothing to be read against,
    // wherever along the chain the lookup met it
    return std::nullopt;
  }
}

// A document is examined against whatever it answers to that framing files as
// a place within it rather than as a resource of it, which is the URI the
// caller said the document came from and nothing at all for one the walk read,
// as framing takes the whole of those
auto examine(Walk &walk, const SchemaFrame &frame,
             const std::string_view origin, const std::string_view base,
             const SchemaFrame::Paths *entry_paths = nullptr,
             const std::string_view caller_name = {},
             const JSON *entry_document = nullptr) -> void {
  // Every URI that a document the walk holds answers to is one the caller
  // never has to fetch of its own, whether the document declares it at the top
  // or carries it within itself
  frame.for_each_resource_uri(
      [&walk](const auto &uri) -> void { account(walk, uri); });

  frame.for_each_unresolved_reference([&walk, &frame, origin, base, entry_paths,
                                       caller_name, entry_document](
                                          const auto &pointer,
                                          const auto &reference) -> void {
    // We don't want to report official schemas, as we can expect
    // virtually all implementations to understand them out of the box
    if (is_skippable_metaschema_reference(pointer, reference.destination)) {
      return;
    }

    if (reference.base.empty()) {
      throw SchemaReferenceError("Could not resolve schema reference",
                                 reference.destination, to_pointer(pointer));
    }

    // If we can't find the destination but there is a base and we can
    // find the base, then we are facing an unresolved fragment. This comes
    // before the check below, as a document that the walk already accounts
    // for is still the one that has to hold what a reference into it names
    if (frame.traverse(reference.base).has_value()) {
      throw SchemaReferenceError("Could not resolve schema reference",
                                 reference.destination, to_pointer(pointer));
    }

    // A fragment through the entry's retrieval base is only exempt where it
    // names a part of the entry document that the caller's paths left out.
    // One whose pointer falls within a selected path would be framed had the
    // document held what it names, so it lands nowhere within the document
    // making it
    if (entry_paths != nullptr && reference.base == base) {
      const auto landing{
          fragment_to_pointer(URI{JSON::String{reference.destination}})};
      if (landing.has_value()) {
        const auto landing_weak{to_weak_pointer(landing.value())};
        if (std::ranges::any_of(*entry_paths,
                                [&landing_weak](const auto &path) -> bool {
                                  return falls_within(landing_weak, path);
                                })) {
          throw SchemaReferenceError("Could not resolve schema reference",
                                     reference.destination,
                                     to_pointer(pointer));
        }
      }
    }

    // The name the caller gave the entry document names the document making
    // this reference, so a fragment through it lands where the raw document
    // holds what it names and nowhere otherwise, however little of the
    // document the framing registered beside its top. Without a fragment the
    // name names the whole of the document, which is right here
    if (!caller_name.empty() && reference.base == caller_name) {
      assert(entry_document != nullptr);
      const URI destination{JSON::String{reference.destination}};
      if (!destination.fragment().has_value()) {
        return;
      }

      const auto landing{fragment_to_pointer(destination)};
      if (!landing.has_value() ||
          try_get(*entry_document, landing.value()) == nullptr) {
        throw SchemaReferenceError("Could not resolve schema reference",
                                   reference.destination, to_pointer(pointer));
      }

      return;
    }

    // Whatever the walk accounts for travels with the document it came from,
    // so a reference into it reaches nothing the caller has to fetch of its
    // own. Where the reference sits is reported all the same, as that is a
    // dependency of this document on another however the far end got here.
    // Reading no further is also what keeps a cycle from going round for ever
    if (is_accounted(walk, reference.base, reference.fragment)) {
      // A document that names itself by the URI it came from reaches no
      // further than the part of it that analysis was pointed at, which is out
      // of scope rather than a dependency on anything
      if (reference.base != base) {
        walk.callback({.origin = origin,
                       .pointer = pointer,
                       .destination = reference.base,
                       .fragment = reference.fragment,
                       .document = nullptr});
      }

      return;
    }

    auto remote{walk.resolver(reference.base)};
    if (!remote.has_value()) {
      // A document that the walk has not read yet may carry the resource
      // that this names, as a resource embedded in one document is reached
      // the same way as one linked from another. Whether this leads anywhere
      // is settled once there is nothing left to read rather than here, so
      // what reporting it takes is kept until then
      walk.deferred.emplace_back(
          Deferred{.origin = JSON::String{origin},
                   .pointer = to_pointer(pointer),
                   .destination = JSON::String{reference.base},
                   .fragment = reference.fragment.has_value()
                                   ? std::optional<JSON::String>{JSON::String{
                                         reference.fragment.value()}}
                                   : std::nullopt});
      return;
    }

    if (!remote.value().is_object() && !remote.value().is_boolean()) {
      throw SchemaReferenceError("The JSON document is not a valid JSON Schema",
                                 reference.base, to_pointer(pointer));
    }

    // A boolean schema has nowhere to hold a reference, so it needs no dialect
    // to be read against and nothing comes of reading it. Which dialect is in
    // force still settles whether a boolean reads as a schema at all, where
    // there is one to be had, as every dialect before Draft 6 says a schema is
    // an object. A document that answers to no dialect leaves that unsettled,
    // and what a boolean means is then the caller's to say
    const auto standalone{remote.value().is_boolean()};
    const auto dialect{
        dialect_in_force(remote.value(), walk.resolver, walk.default_dialect)};
    const auto unreadable{!standalone && !dialect.has_value()};
    const auto no_schema_at_all{standalone && dialect.has_value() &&
                                !supports_boolean_schemas(dialect.value())};
    if (unreadable || no_schema_at_all) {
      throw SchemaReferenceError("The JSON document is not a valid JSON Schema",
                                 reference.base, to_pointer(pointer));
    }

    // The identifier an official answer declares answers for it too, so a
    // reference through a second spelling of one the walk already accounted
    // for reaches nothing the caller has to fetch of its own, in whichever
    // order the two spellings came. The caller was asked about this spelling
    // right above, and that one answer settles the report, so only an
    // identifier the document declares beyond it can bring an earlier report
    // into play
    const auto official{!standalone && schema_is_official(reference.base)};
    JSON::String declared;
    if (official) {
      declared = declared_identifier(walk, remote.value(), dialect.value(),
                                     reference.base);
      if (!declared.empty() && declared != reference.base &&
          is_accounted(walk, declared, reference.fragment)) {
        walk.callback({.origin = origin,
                       .pointer = pointer,
                       .destination = reference.base,
                       .fragment = reference.fragment,
                       .document = nullptr});
        account(walk, reference.base);
        return;
      }
    }

    walk.callback({.origin = origin,
                   .pointer = pointer,
                   .destination = reference.base,
                   .fragment = reference.fragment,
                   .document = &remote.value()});
    account(walk, reference.base);

    // Official schemas can only reference other official schemas, so reading
    // them can never surface further dependencies
    if (standalone || official) {
      if (!declared.empty()) {
        account(walk, declared);
      }

      return;
    }

    // The cache keeps the answer, as framing may yet name this document as the
    // dialect of one the walk has not read, and the queue borrows it from
    // there rather than taking it out and leaving the resolver to answer twice
    walk.pending.emplace_back(std::move(remote), JSON::String{reference.base});
  });
}

} // namespace

auto schema_dependencies(const JSON &schema, const SchemaWalker &walker,
                         const SchemaResolver &resolver,
                         const SchemaDependencyCallback &callback,
                         const SchemaDependenciesOptions &options)
    -> std::uint64_t {
  assert(callback);
  // Framing and the dialect lookups it takes reach for the resolver and the
  // walker of their own accord, inside handlers that translate failures of the
  // library's own making, so whatever the caller's own components throw is
  // marked on the way out and rethrown untouched at the boundary below
  SchemaResolverCache cache;
  const SchemaResolver foreign{guard_foreign(resolver)};
  const SchemaResolver cached{resolver_with_cache(foreign, cache)};
  const SchemaWalker guarded{guard_foreign(walker)};
  // Framing states these as preconditions rather than checking them, and a
  // path that names nothing otherwise fails deep inside the document rather
  // than at the call that got it wrong
  assert(
      std::ranges::all_of(options.paths, [&schema](const auto &path) -> bool {
        const auto *target{try_get(schema, path)};
        return target != nullptr &&
               (target->is_object() || target->is_boolean());
      }));

  Walk walk{.walker = guarded,
            .resolver = cached,
            .callback = callback,
            .default_dialect = options.default_dialect,
            .limit = options.max_locations,
            .remaining = options.max_locations,
            .accounted = {},
            .accounted_predicate = options.accounted,
            .accounted_callback = options.accounted_callback,
            .deferred = {},
            .pending = {}};

  try {
    {
      const auto frame{frame_within(walk, schema, options.default_id,
                                    options.paths, options.default_base)};

      // A document that declares no identifier of its own still answers to
      // wherever it was retrieved from, which framing files as a place within
      // the document rather than as a resource of it. Framing above has
      // already made a URI of this one, so there is no second way for it to
      // fail here
      const auto base{
          options.default_base.empty()
              ? JSON::String{}
              : sourcemeta::core::URI::canonicalize(options.default_base)};
      if (!base.empty()) {
        account(walk, base);
      }

      // The name the caller gave the entry document stands however little of
      // the document framing registered: JSON Schema 2020-12 Section 9.1.2
      // has implementations "associate arbitrary URIs with an arbitrary
      // schema", and that association is the caller's rather than a keyword
      // of the document's. A Draft 7 entry that is a reference object
      // registers no resource at all, as "All other properties in a "$ref"
      // object MUST be ignored" (JSON Schema Draft 7 Section 8.3), yet it
      // still answers to the name the caller associated with it. The name
      // belongs to the top of the document, so a walk whose paths leave the
      // top out never holds the document under it
      const auto frames_the_top{
          std::ranges::any_of(options.paths, [](const auto &path) -> bool {
            return path.empty();
          })};
      JSON::String caller_name;
      if (frames_the_top && !options.default_id.empty()) {
        URI caller_identifier{JSON::String{options.default_id}};
        if (!options.default_base.empty()) {
          caller_identifier.resolve_from(
              URI{JSON::String{options.default_base}});
        }

        caller_identifier.canonicalize();
        caller_name = caller_identifier.recompose();
        // Where framing holds the document under that name as a resource of
        // its own, examining the frame accounts for it below
        const auto held{frame->traverse(caller_name)};
        if (!held.has_value() ||
            held.value().get().type != SchemaFrame::LocationType::Resource) {
          account(walk, caller_name);
        }
      }

      examine(walk, *frame, frame->root(), base, &options.paths, caller_name,
              &schema);
    }

    // Reading a document can only ever add to what the walk accounts for, so
    // nothing that was put aside can come good until there is nothing left to
    // read, and once there is nothing left the answer cannot change again
    // Framing a document that the walk read from somewhere takes no paths, as
    // the whole of it is the schema
    static const SchemaFrame::Paths WHOLE_DOCUMENT{EMPTY_WEAK_POINTER};
    while (!walk.pending.empty()) {
      const auto fetched{std::move(walk.pending.front())};
      walk.pending.pop_front();
      // The URI the walk asked for is where the document was retrieved from,
      // RFC 3986 Section 5.1.3 context rather than a name anyone declared for
      // it, so it travels as the retrieval base alone. Handing it over as a
      // caller identifier as well would declare the document known by it, and
      // identifiers below its top would then answer to spellings resolved
      // against it, which is what the retrieval base deliberately does not do
      const auto frame{frame_within(walk, fetched.document.value(), {},
                                    WHOLE_DOCUMENT, fetched.identifier)};
      examine(walk, *frame, fetched.identifier, {});
    }

    // A reference that nothing answered for when it was read leads somewhere
    // once something answers to the name, which is so of it whether or not
    // another such reference goes on to end analysis below. Reporting it takes
    // until here rather than where it sits, as nothing before this settles it
    for (const auto &deferred : walk.deferred) {
      if (is_accounted(walk, deferred.destination, fragment_of(deferred))) {
        walk.callback({.origin = deferred.origin,
                       .pointer = to_weak_pointer(deferred.pointer),
                       .destination = deferred.destination,
                       .fragment = fragment_of(deferred),
                       .document = nullptr});
      }
    }

    // A reference that nothing ever answered for is where analysis ends, and
    // the error that ends it names one of them. The caller hears of every one
    // of them first, as analysis lets go of the rest as it unwinds and a
    // caller stitching several documents into one span may still come to hold
    // what they name
    const Deferred *unresolved{nullptr};
    for (const auto &deferred : walk.deferred) {
      if (is_accounted(walk, deferred.destination, fragment_of(deferred))) {
        continue;
      }

      if (unresolved == nullptr) {
        unresolved = &deferred;
      }

      if (options.unresolved) {
        options.unresolved({.origin = deferred.origin,
                            .pointer = to_weak_pointer(deferred.pointer),
                            .destination = deferred.destination,
                            .fragment = fragment_of(deferred),
                            .document = nullptr});
      }
    }

    if (unresolved != nullptr) {
      throw SchemaResolutionError(
          "Could not resolve the reference to an external schema",
          unresolved->destination, unresolved->pointer,
          fragment_of(*unresolved));
    }
  } catch (const ForeignError &caller) {
    std::rethrow_exception(caller.error);
  }

  return options.max_locations - walk.remaining;
}

} // namespace sourcemeta::core
