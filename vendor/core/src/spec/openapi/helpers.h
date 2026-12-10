#ifndef SOURCEMETA_CORE_OPENAPI_HELPERS_H_
#define SOURCEMETA_CORE_OPENAPI_HELPERS_H_

#include <sourcemeta/core/openapi.h>
#include <sourcemeta/core/text.h>
#include <sourcemeta/core/uri.h>

#include <algorithm>        // std::ranges::find
#include <array>            // std::array
#include <cassert>          // assert
#include <cstddef>          // std::size_t
#include <cstdint>          // std::uint8_t, std::uint64_t
#include <functional>       // std::less
#include <initializer_list> // std::initializer_list
#include <limits>           // std::numeric_limits
#include <map>              // std::map
#include <optional>         // std::optional, std::nullopt
#include <set>              // std::set
#include <span>             // std::span
#include <string_view>      // std::string_view, std::string_view_literals
#include <utility>          // std::pair, std::move, std::unreachable
#include <vector>           // std::vector

namespace sourcemeta::core {

using namespace std::string_view_literals;

// The walk builds what the frame will hand out, so each of these is one type
// with the frame's own. They are spelled unqualified here because the walk
// machinery is written against them throughout
using OpenAPILocation = OpenAPIFrame::Location;
using OpenAPIObjectKind = OpenAPIFrame::ObjectKind;
using OpenAPIOperationKind = OpenAPIFrame::OperationKind;
using OpenAPIReference = OpenAPIFrame::Reference;
using OpenAPIOperation = OpenAPIFrame::Operation;
using OpenAPIDiscriminator = OpenAPIFrame::Discriminator;

// OpenAPI Specification 3.1.1, Section 4.9: "The field name MUST begin with
// `x-`, for example, `x-internal-id`"
constexpr auto OPENAPI_EXTENSION_PREFIX{"x-"sv};
constexpr auto OPENAPI_HASH_DEPRECATED{JSON::Object::hash("deprecated"sv)};

constexpr auto OPENAPI_HASH_DESCRIPTION{JSON::Object::hash("description"sv)};
constexpr auto OPENAPI_HASH_SUMMARY{JSON::Object::hash("summary"sv)};
constexpr auto OPENAPI_HASH_URL{JSON::Object::hash("url"sv)};
constexpr auto OPENAPI_HASH_NAME{JSON::Object::hash("name"sv)};
constexpr auto OPENAPI_HASH_IN{JSON::Object::hash("in"sv)};
constexpr auto OPENAPI_HASH_TAGS{JSON::Object::hash("tags"sv)};
constexpr auto OPENAPI_HASH_SERVERS{JSON::Object::hash("servers"sv)};

/// A fixed field name paired with the hash of that name, so that looking one
/// up does not have to hash it again on every Object read
struct OpenAPIField {
  JSON::StringView name;
  JSON::Object::hash_type hash;
};

// OpenAPI Specification 3.1.1, Section 4.6: "Unless specified otherwise, all
// fields that are URIs MAY be relative references as defined by RFC3986", and
// one of those is resolved "using the referring document's base URI". So an
// Object that moves to another document carries fields that would otherwise
// go on resolving against a base that is no longer theirs.
//
// Which fields those are is what the row of each one says rather than what it
// is named. Section 4.6: "Note that some URI fields are named `url` for
// historical reasons, but the descriptive text for those fields uses the
// correct \"URI\" terminology". So a row reading URI belongs here and a row
// reading URL does not, as Section 4.7 resolves those "using the URLs defined
// in the Server Object as a Base URL" rather than against any document. The
// endpoints of a Security Scheme Object and of an OAuth Flow Object are that
// second kind, every row of them reading URL: an authorization endpoint is
// "The authorization URL to be used for this flow. This MUST be in the form of
// a URL", and the rest say as much.
//
// Those are left alone because nothing here can settle them, not because
// moving settles nothing. The Server Objects such a field reads against are
// the ones of whichever description holds it, and no part of this carries a
// remote's own along, so moving an Object of that kind does change which URLs
// it answers to. Writing it back against the base of a document would be
// resolving it against the one thing Section 4.7 says it is not relative to,
// which is worse than leaving it. Carrying server context is what it would
// take, and nothing here does.
//
// A `$ref` and an `operationRef` are left out, as the frame records those as
// references of their own. A Server Object `url` is left out too, as Section
// 4.8.5 makes it a URL template rather than a URI reference, and resolving one
// through a URI would mangle the variables it is written with, which is why it
// has a resolution of its own.
//
// Sitting at the root of a document is no reason to be left out, as what this
// answers for is spelled out wherever it sits rather than only where it moved.
// The `url` of a Contact Object and of a License Object, and the
// `termsOfService` of an Info Object, are left out for the reason above
// instead: Section 4.6 of 3.0.4 reads each of them "A URL [...] This MUST be
// in the form of a URL", which answers to the Server Object. From 3.1.1 every
// one of them reads URI, which would bring them in, and telling those two
// apart is a question of the revision that nothing here answers yet
constexpr std::array<JSON::StringView, 1> OPENAPI_URI_FIELDS_EXTERNAL_DOCS{
    {"url"sv}};
constexpr std::array<JSON::StringView, 1> OPENAPI_URI_FIELDS_EXAMPLE{
    {"externalValue"sv}};

// Every kind is named rather than left to a fallback, so that one added later
// has to be answered for rather than silently reading as carrying no URI
inline auto openapi_embedded_uri_fields(const OpenAPIObjectKind kind) noexcept
    -> std::span<const JSON::StringView> {
  switch (kind) {
    case OpenAPIObjectKind::ExternalDocumentation:
      return OPENAPI_URI_FIELDS_EXTERNAL_DOCS;
    case OpenAPIObjectKind::Example:
      return OPENAPI_URI_FIELDS_EXAMPLE;

    // Whose URI fields are URLs, and so answer to the Server Objects of
    // whichever description holds them rather than to any document
    case OpenAPIObjectKind::SecurityScheme:
    case OpenAPIObjectKind::OAuthFlow:
    case OpenAPIObjectKind::Server:
    case OpenAPIObjectKind::ServerVariable:

    // Whose only URI is one the frame records as a reference of its own, and
    // which the rebasing of references settles rather than this
    case OpenAPIObjectKind::Reference:
    case OpenAPIObjectKind::Link:
    case OpenAPIObjectKind::Schema:

    // Whose one URI is the identity of the document itself, which establishing
    // a base is what reads rather than anything that writes
    case OpenAPIObjectKind::Document:

    // Whose URI fields read as URLs in 3.0 and as URIs from 3.1.1, which the
    // comment above leaves open
    case OpenAPIObjectKind::Info:
    case OpenAPIObjectKind::Contact:
    case OpenAPIObjectKind::License:

    // Which carry no URI field of their own at all
    case OpenAPIObjectKind::PathItem:
    case OpenAPIObjectKind::Parameter:
    case OpenAPIObjectKind::RequestBody:
    case OpenAPIObjectKind::Response:
    case OpenAPIObjectKind::Header:
    case OpenAPIObjectKind::Callbacks:
    case OpenAPIObjectKind::MediaType:
    case OpenAPIObjectKind::Components:
    case OpenAPIObjectKind::Paths:
    case OpenAPIObjectKind::Operation:
    case OpenAPIObjectKind::Encoding:
    case OpenAPIObjectKind::Responses:
    case OpenAPIObjectKind::Tag:
    case OpenAPIObjectKind::OAuthFlows:
      // Clang keeps an arm for the value that never arrives and counts it as
      // one that nothing took, so the last enumerator is written as the default
      // there, while the compilers reading a case label are the ones holding
      // this switch to naming them all
#if defined(__clang__)
    default:
#else
    case OpenAPIObjectKind::SecurityRequirement:
#endif
      return {};
#if !defined(__clang__)
    default:
      std::unreachable();
#endif
  }
}

/// What a Path Item Object declares that the endpoints reaching it need. Two
/// endpoints may reach one Path Item, and following a reference reads its
/// target once, so this is kept rather than read again
struct OpenAPIPathItemRecord {
  /// The methods it declares, in the order this specification lists them, each
  /// against the location of the Operation Object it holds
  /// The method owns its string, as 3.2 lets a Path Item name one that the
  /// document spells out rather than one this module names itself
  std::vector<std::pair<JSON::String, JSON::String>> operations;
  /// Where the Server Objects it declares sit
  std::vector<JSON::String> servers;
  /// Where the Parameter Objects it declares sit, in the order it writes them.
  /// A position may hold a Reference Object rather than a Parameter Object
  std::vector<JSON::String> parameters;
};

/// What an Operation Object declares that the endpoint reaching it needs
struct OpenAPIOperationRecord {
  /// Where the Server Objects it declares sit
  std::vector<JSON::String> servers;
  /// Where the Security Requirement Objects it declares sit. Declaring none
  /// and declaring an empty array differ, as Section 4.8.10 makes the latter
  /// the way "to remove a top-level security declaration"
  std::optional<std::vector<JSON::String>> security;
  /// Where each Callback Object it declares sits, which is a Reference Object
  /// rather than a Callback Object when the description wrote one there
  std::vector<JSON::String> callbacks;
  /// Where the Parameter Objects it declares sit, in the order it writes them
  std::vector<JSON::String> parameters;
  /// The tags it names, in the order it writes them
  std::vector<JSON::String> tags;
};

/// A Path Item Object that the entry document exposes, and what it is exposed
/// as: a path template, a webhook name, or a runtime expression
struct OpenAPIEndpoint {
  OpenAPIOperationKind kind;
  JSON::String path;
  JSON::String path_item;
  /// Where the Operation Object that a Callback Object hangs off sits, which
  /// only an expression of such an Object is exposed by. Section 4.8.10 makes
  /// that Object the one a callback is "related to", so two of them reaching
  /// one Callback Object expose it twice rather than once
  std::optional<JSON::String> parent{std::nullopt};
};

// What every check needs to reach beyond the Object in front of it: the
// document it is reading, so an error can name it, and everything the checks
// that only run once the walk is over will want. OpenAPI Specification 3.1.1,
// Section 4.8.10 makes operation identifiers unique "among all operations
// described in the API", which is wider than the one document read here, so a
// clash is only ever caught within it
struct OpenAPIWalk {
  JSON::String base;
  // Where the document was retrieved from, which `$self` may take the place of
  // as the base every URI it holds resolves against. OpenAPI Specification
  // 3.2.1, Section 4.5.2 keeps the addresses of the API itself out of that:
  // "Because the API is a distinct entity from the OpenAPI document, RFC3986's
  // base URI rules for the OpenAPI document do not apply", and 3.2.1
  // Section 4.5.2.1 says which base does apply instead: "For API URLs the
  // `$self` field, which identifies the OpenAPI document, is ignored and the
  // retrieval URI is used instead". So this is kept apart from the base above
  // rather than replaced by it
  JSON::String retrieval;
  // The document the checks are reading, which a reference that stays inside
  // it resolves its fragment against
  const JSON *document{nullptr};
  // Kept against where each identifier was read, so that reaching one Operation
  // Object twice, which following a reference into the document being read
  // does, is told apart from two Operation Objects claiming one identifier.
  std::map<JSON::String, JSON::String> operation_ids;
  // A reference may name a place another one already reached, or lead back
  // round to itself, so where the walk has been is remembered. It is keyed by
  // the kind expected as well as by the place, because one place reached as
  // two kinds is a conflict, and reading it once as whichever reference was
  // walked first would let the order the description is written in decide what
  // it is. Appendix G of OAS 3.2 names this hazard and says the behaviour
  // "MAY be treated as an error if detected", so reading it as each kind in
  // turn surfaces the conflict rather than hiding it
  std::set<std::pair<JSON::String, OpenAPIObjectKind>> visited;

  /// Keyed the way a schema frame keys its own, by the base with the pointer
  /// as a fragment, or by the pointer alone when no base was established. The
  /// document an Object sits in is that key up to its fragment, so nothing
  /// records it a second time
  OpenAPIFrame::Locations locations;
  /// Every reference the description makes, whether or not it was followed,
  /// keyed by the location of the Object that makes it. Kept apart from the
  /// locations themselves only because reading one Object twice records it
  /// twice, and what it stands in for must survive that
  OpenAPIFrame::References references;
  /// Every Path Item Object and Operation Object read, along with the Callback
  /// Objects that hold more of them, all keyed by where they sit. The
  /// projection that turns these into operations runs once the walk is over,
  /// as a Path Item may be reached before the endpoint that exposes it
  ///
  /// What every Parameter Object read is called and where it goes, keyed by
  /// where it sits. Section 4.8.9 identifies a parameter "by a combination of a
  /// name and location", which is what tells an override from an addition
  std::map<JSON::String, std::pair<JSON::String, JSON::String>> parameters;
  /// Every Path Item Object read, keyed by where it sits
  std::map<JSON::String, OpenAPIPathItemRecord> path_items;
  /// Every Operation Object read, keyed by where it sits
  std::map<JSON::String, OpenAPIOperationRecord> operation_records;
  /// Every Callback Object read, keyed by where it sits, holding the
  /// expression each of its entries is named by and the Path Item it carries
  std::map<JSON::String, std::vector<std::pair<JSON::String, JSON::String>>>
      callbacks;
  /// What the entry document exposes, in the order it writes it
  std::vector<OpenAPIEndpoint> endpoints;
  /// Where the entry document's own Server Objects and Security Requirement
  /// Objects sit, which is what an operation declaring neither falls back on
  std::vector<JSON::String> servers;
  std::optional<std::vector<JSON::String>> security;
  /// The names the entry document declares as security schemes, which is what
  /// a Security Requirement Object anywhere in the description may name
  JSONPropertySet security_schemes;
  /// Of those, the ones whose declared type is neither `oauth2` nor
  /// `openIdConnect`, which 3.0 allows no scope names against. A scheme
  /// written as a Reference Object says nothing here, its type being somewhere
  /// this has not been yet, and a rule cannot be applied to what is not known
  JSONPropertySet security_schemes_without_scopes;
  /// Where a Security Requirement Object names a Security Scheme Object by the
  /// URI of one rather than by the name of a component, and what each of those
  /// names leads to. OpenAPI Specification 3.2.1 admits both spellings. This
  /// is kept apart from the references above because a single one of those
  /// Objects may name several schemes, which is more than one entry keyed by
  /// the Object that makes it, so each is keyed by the member that spells it
  /// instead. Reading one Object twice, which following a reference into the
  /// document being read does, must still record it once
  OpenAPIFrame::References security_references;
  /// Whether an entry document is what the names above came from, which is
  /// what makes this a document the description reaches rather than the one
  /// that describes the API
  bool referenced{false};
  /// Where the entry document declares each Tag Object, by the name it gave
  /// it, which is the name an Operation Object's tags resolve against
  std::map<JSON::String, JSON::String> tags;
  /// What each Tag Object that declares a parent is called and which tag it
  /// names, keyed by where that Tag Object sits. 3.2.1 Section 4.22 has the
  /// named tag exist and forbids a cycle, neither of which can be settled until
  /// every tag has been read
  std::map<JSON::String, std::pair<JSON::String, JSON::String>> tag_parents;
  /// Every name any document declares a Tag Object under. 3.2.1 Section 4.22
  /// has a parent name "The `name` of a tag that this tag is nested under",
  /// and of what it names, "The named tag MUST exist in the API description".
  /// A description is the whole of what it spans rather than the entry
  /// document alone, so this is a wider set than the one above it
  std::set<JSON::String> tag_names;
  /// The operation each Link Object names, keyed by where that Link Object
  /// sits. Section 4.3.3 has resolving one of these require "parsing all
  /// referenced documents prior to determining an `operationId` to be
  /// unresolvable", so nothing is decided about them until the walk is over
  std::map<JSON::String, JSON::String> operation_id_links;
  /// The revision the document declares, which is what settles which field
  /// table each of its Objects is held to
  OpenAPIVersion version{OpenAPIVersion::OPENAPI_3_1};
  /// The default `$schema` in force for the document being read, which every
  /// Schema Object position in it hands on
  JSON::String dialect;
  /// What the entry document says about the API, kept so that reading it once
  /// serves both the walk and the caller
  OpenAPIInfo info;
  /// What recording a location may still spend, and what the caller allowed in
  /// the first place, which is what running out reports rather than whatever
  /// was left of it by then
  std::uint64_t remaining{std::numeric_limits<std::uint64_t>::max()};
  std::uint64_t limit{std::numeric_limits<std::uint64_t>::max()};
};

// Whether a Schema Object of this revision may carry the keywords that name the
// dialect it is written against and the identity it answers to. OpenAPI
// Specification 3.0.4, Schema Object, lists the twenty-seven keywords it takes
// from JSON Schema, tables eight of its own, and closes the set: "Additional
// keywords defined by the JSON Schema specification that are not mentioned here
// are strictly unsupported". Neither keyword is among them, so a Schema Object
// of that revision can say neither what it is written against nor what it
// answers to, and writing either leaves a declaration that reading the result
// back refuses
inline auto
openapi_schema_object_is_self_describing(const OpenAPIVersion version) noexcept
    -> bool {
  return version >= OpenAPIVersion::OPENAPI_3_1;
}

// Whether a Schema Object of this revision may be a boolean. OpenAPI
// Specification 3.1.1, Section 4.8.24: "The empty schema (which allows any
// instance to validate) MAY be represented by the boolean value `true` and a
// schema which allows no instance to validate MAY be represented by the
// boolean value `false`". 3.0.4, Schema Object, instead has one be "an
// extended subset of the JSON Schema Specification Draft Wright-00", whose
// Section 4.4 reads "A JSON schema MUST be an object", so the boolean form is
// one the later revision brings and the earlier one has no room for
inline auto
openapi_schema_object_is_boolean(const OpenAPIVersion version) noexcept
    -> bool {
  return version >= OpenAPIVersion::OPENAPI_3_1;
}

// Whether the Components Object of this revision holds a Path Item Object.
// OpenAPI Specification 3.1.1, Section 4.8.7 adds `pathItems`, there being no
// Path Item Object to hold until that revision lets `webhooks` and a reference
// reach one. 3.0.4, Components Object, tables nine containers without it and
// closes the Object to everything but a `^x-` field
inline auto
openapi_components_hold_path_items(const OpenAPIVersion version) noexcept
    -> bool {
  return version >= OpenAPIVersion::OPENAPI_3_1;
}

// Where a position that stands in for another leads, following as far as the
// chain goes. A Reference Object may name another one, so this is a walk
// rather than a lookup, and a position that stands in for nothing is itself
inline auto openapi_resolve_position(const OpenAPIWalk &walk,
                                     JSON::String position) -> JSON::String;

// What the Parameter Object at a position is called and where it goes, or
// nothing when a reference the walk never followed stands in the way
inline auto openapi_parameter_identity(const OpenAPIWalk &walk,
                                       const JSON::String &position)
    -> const std::pair<JSON::String, JSON::String> *;

// Record a reference and read whatever it lands on. Defined alongside the
// document-level checks, as what it lands on has to be read as whichever
// Object the reference position expects, and declared here because a Reference
// Object is the thing that triggers it
inline auto openapi_follow_reference(JSON::StringView reference,
                                     const Pointer &origin,
                                     OpenAPIObjectKind expected,
                                     OpenAPIWalk &walk) -> void;

// The same two halves of that, for a position that names another one without
// writing a `$ref` member, and so has nothing for the frame to record
inline auto openapi_reference_target(JSON::StringView reference,
                                     const OpenAPIWalk &walk)
    -> std::optional<URI>;

inline auto openapi_follow_target(const URI &target, const Pointer &origin,
                                  OpenAPIObjectKind expected, OpenAPIWalk &walk)
    -> void;

inline auto openapi_resolve_position(const OpenAPIWalk &walk,
                                     JSON::String position) -> JSON::String {
  std::set<JSON::String> seen;
  while (seen.insert(position).second) {
    const auto alias{walk.references.find(position)};
    if (alias == walk.references.cend()) {
      break;
    }

    position = alias->second.destination;
  }

  return position;
}

inline auto openapi_parameter_identity(const OpenAPIWalk &walk,
                                       const JSON::String &position)
    -> const std::pair<JSON::String, JSON::String> * {
  const auto match{
      walk.parameters.find(openapi_resolve_position(walk, position))};
  return match == walk.parameters.cend() ? nullptr : &match->second;
}

inline auto openapi_child(const Pointer &base, const JSON::StringView field)
    -> Pointer {
  return base.concat(JSON::String{field});
}

inline auto openapi_child(const Pointer &base, const std::size_t index)
    -> Pointer {
  return base.concat(index);
}

// OpenAPI Specification 3.1.1, Section 4.2: "The schema exposes two types of
// fields: fixed fields, which have a declared name, and patterned fields,
// which have a declared pattern for the field name". These objects declare
// `^x-` as their only pattern, so a member that is neither is not a field that
// this specification defines. That sentence only tells the two apart, and what
// turns the leftover into a refusal is Section 4.9, which holds an extension
// to "MUST begin with `x-`, for example, `x-internal-id`"
template <std::size_t Size>
auto openapi_reject_unknown_fields(
    const JSON &object, const std::array<JSON::StringView, Size> &fields,
    const Pointer &base, const StaticString message) -> void {
  for (const auto &entry : object.as_object()) {
    if (entry.first.starts_with(OPENAPI_EXTENSION_PREFIX) ||
        std::ranges::find(fields, entry.first) != fields.cend()) {
      continue;
    }

    throw OpenAPIError{message, openapi_child(base, entry.first)};
  }
}

// A field table may hold a field whose Description cell then restricts where
// it applies, which is a field the Object defines rather than one it does not.
// The two are turned down alike, so which of them a member is has to be said
// here for the reason given to be a true one
template <std::size_t Size, std::size_t Restricted>
auto openapi_reject_unknown_fields(
    const JSON &object, const std::array<JSON::StringView, Size> &fields,
    const Pointer &base, const StaticString message,
    const std::array<JSON::StringView, Restricted> &restricted,
    const StaticString restricted_message) -> void {
  for (const auto &entry : object.as_object()) {
    if (entry.first.starts_with(OPENAPI_EXTENSION_PREFIX) ||
        std::ranges::find(fields, entry.first) != fields.cend()) {
      continue;
    }

    throw OpenAPIError{std::ranges::find(restricted, entry.first) !=
                               restricted.cend()
                           ? restricted_message
                           : message,
                       openapi_child(base, entry.first)};
  }
}

// A field that a revision introduces is one the revisions before it do not
// define, and their own field tables are closed to anything but an extension,
// which OpenAPI Specification 3.0.4, Specification Extensions, holds to a
// "field name [that] MUST begin with `x-`". So such a field is turned down
// under the earlier revision. Naming the arrivals beside the table that holds
// them says what the specification says when it gives the revision a field
// arrived in, and costs one array of the few names rather than a second table
// of all of them
template <std::size_t Size>
auto openapi_reject_fields_of_a_later_revision(
    const JSON &object, const std::array<JSON::StringView, Size> &arrivals,
    const OpenAPIVersion arrival, const Pointer &base,
    const StaticString message, const OpenAPIWalk &walk) -> void {
  if (walk.version >= arrival) {
    return;
  }

  for (const auto &entry : object.as_object()) {
    if (std::ranges::find(arrivals, entry.first) != arrivals.cend()) {
      throw OpenAPIError{message, openapi_child(base, entry.first)};
    }
  }
}

// Whether every name an arrivals array holds is one the table it was taken
// from holds too, which is what the assertions beside those arrays check so
// that a name misspelled in one of them is a build failure rather than a field
// silently admitted everywhere
template <std::size_t Size, std::size_t Table>
consteval auto
openapi_every_field_is_tabled(const std::array<JSON::StringView, Size> &fields,
                              const std::array<JSON::StringView, Table> &table)
    -> bool {
  for (const auto field : fields) {
    if (std::ranges::find(table, field) == table.cend()) {
      return false;
    }
  }

  return true;
}

// A field table is a property of the revision a document declares, so an
// Object whose table grew between revisions has one array per revision and
// which of them applies is asked here rather than at every call site
template <std::size_t Size, std::size_t Later>
auto openapi_reject_unknown_fields(
    const JSON &object, const std::array<JSON::StringView, Size> &fields,
    const std::array<JSON::StringView, Later> &later, const Pointer &base,
    const StaticString message, const OpenAPIWalk &walk) -> void {
  if (walk.version >= OpenAPIVersion::OPENAPI_3_2) {
    openapi_reject_unknown_fields(object, later, base, message);
  } else {
    openapi_reject_unknown_fields(object, fields, base, message);
  }
}

template <std::size_t Size, std::size_t Later, std::size_t Restricted>
auto openapi_reject_unknown_fields(
    const JSON &object, const std::array<JSON::StringView, Size> &fields,
    const std::array<JSON::StringView, Later> &later, const Pointer &base,
    const StaticString message, const OpenAPIWalk &walk,
    const std::array<JSON::StringView, Restricted> &restricted,
    const StaticString restricted_message) -> void {
  if (walk.version >= OpenAPIVersion::OPENAPI_3_2) {
    openapi_reject_unknown_fields(object, later, base, message, restricted,
                                  restricted_message);
  } else {
    openapi_reject_unknown_fields(object, fields, base, message, restricted,
                                  restricted_message);
  }
}

// A location is keyed the way a schema frame keys its own: the document base
// with the pointer hung off it as a fragment, or the pointer alone when no
// base was established, and the base by itself for the root of a document.
//
// RFC 6901 Section 6: "A JSON Pointer can be represented in a URI fragment
// identifier by encoding it into octets using UTF-8 [RFC3629], while
// percent-encoding
// those characters not allowed by the fragment rule in [RFC3986]". A path
// template holds braces and a callback expression holds a `#`, neither of
// which a fragment admits, so writing the pointer out as it stands would give
// a key that is no URI and that a reference to the same place could never
// match
inline auto openapi_location_uri(const JSON::String &base,
                                 const Pointer &pointer) -> JSON::String {
  if (pointer.empty()) {
    return base;
  }

  // RFC 3986 Section 5.2.2 resolves a fragment-only reference by keeping every
  // other component of the base as it stands, and a base here carries no
  // fragment of its own, so appending is that resolution without parsing the
  // base again for every Object recorded. The suite asserts that this agrees
  // with resolving the two through a URI, wherever a location reports the
  // base it was built from
  JSON::String result{base};
  result.append(to_uri(pointer).recompose());
  return result;
}

// Resolve a URI reference against a base and canonicalise what it comes to,
// which is what makes two spellings of one place one place, both to the set
// that remembers where a walk has been and to a caller comparing a destination
// against a location. Without a base there is nothing to resolve against,
// though what comes back is canonicalised either way
inline auto openapi_resolve_uri(const JSON::StringView reference,
                                const JSON::String &base)
    -> std::optional<URI> {
  try {
    URI target{JSON::String{reference}};
    if (!base.empty()) {
      target.resolve_from(URI{base});
    }

    target.canonicalize();
    return target;
  } catch (const URIParseError &) {
    return std::nullopt;
  }
}

// What a relative reference spelled against a base comes to, for a field that
// a description writes and bundling writes back rather than compares. Nothing
// comes back where the spelling already names its target on its own, as a URI
// that needs no base cannot be made to name somewhere else by moving, so
// resolving it would only spend what the description wrote.
//
// Unlike the resolution a reference goes through, this one does not
// canonicalise. RFC 3986, section 6.2.3 holds that "two URIs that differ only
// by the suffix \"#\" are considered different regardless of the scheme", and
// the normalisation that drops such a fragment answers to JSON Schema
// 2020-12, section 8.2.1, which asks it of an identifier rather than of every
// URI a description writes. Resolution alone is enough and takes nothing away:
// section 5.2.2 removes dot segments as part of resolving rather than as
// normalisation.
//
// One base serves every revision, though they do not agree. Section 4.6 of
// 3.0.3 resolves every relative URL "using the URLs defined in the Server
// Object as a Base URI" and carves out nothing but a reference, and 3.1.0 says
// as much of a URL, while 3.0.4 reopens the field by leaving it
// "implementation_defined" between that and the process a reference goes
// through and naming the latter RECOMMENDED "For compatibility with future
// versions of this specification", which 3.1.1 then settles by calling the
// field a URI. Telling those apart would mean telling patch releases apart,
// which this module does not do anywhere. It would also only be half a
// telling, as what sits inside a Schema Object is resolved by JSON Schema
// bundling against a base of its own whatever revision is in force, so a
// description would answer to two readings at once. And the earlier reading is
// underdetermined where it would matter most, a description being free to
// declare several Server Objects
//
// What that costs is worth writing down: under the earlier reading a relative
// URL answers to Server Objects, and no part of bundling carries a document's
// own along, so for those revisions a bundled description does not read quite
// as the one it came from
inline auto openapi_restated_uri(const JSON::StringView reference,
                                 const JSON::String &base)
    -> std::optional<URI> {
  if (base.empty()) {
    return std::nullopt;
  }

  try {
    URI target{JSON::String{reference}};
    if (!target.is_relative()) {
      return std::nullopt;
    }

    target.resolve_from(URI{base});
    return target;
  } catch (const URIParseError &) {
    return std::nullopt;
  }
}

// Whether what is spelled names its target without a base, which is what
// decides between carrying it over as written and resolving it. What cannot be
// read as a URI reference at all is no such spelling
inline auto openapi_names_its_own_target(const JSON::StringView reference)
    -> bool {
  try {
    return !URI{JSON::String{reference}}.is_relative();
  } catch (const URIParseError &) {
    return false;
  }
}

// The document a location key names, which is that key up to its fragment,
// which is why nothing repeats it on the entry a key leads to
inline auto openapi_document_uri(const JSON::String &uri) -> JSON::String {
  return JSON::String{take_until(uri, '#')};
}

// Whether a location key names a place in a given document. A pointer into a
// document already in hand that leads nowhere leads nowhere for good, while
// one naming another document says only that the document has gone unread, so
// telling the two apart is what several checks abstain on. They abstain on one
// answer rather than each asking in its own words
inline auto openapi_within_document(const JSON::String &uri,
                                    const JSON::String &base) -> bool {
  return take_until(uri, '#') == base;
}

// Where a problem found once the walk is over belongs. A location says which
// base it is keyed by and where under it the Object sits, and a field hangs
// off that when the problem is with one rather than with the Object holding it
inline auto openapi_error_at(const OpenAPIFrame::Locations &locations,
                             const JSON::String &location,
                             const StaticString message,
                             const JSON::StringView field = {})
    -> OpenAPIError {
  const auto match{locations.find(location)};
  assert(match != locations.cend());
  auto pointer{match->second.pointer};
  if (!field.empty()) {
    pointer = pointer.concat(JSON::String{field});
  }

  return {message, openapi_document_uri(location), std::move(pointer)};
}

// OpenAPI Specification 3.1.1, Section 4.6 determines a document's base URI
// "in accordance with RFC3986 Section 5.1.2 - 5.1.4", a range that starts at
// 5.1.2 and so leaves out 5.1.1, "Base URI Embedded in Content". A 3.1
// document therefore has no way of declaring its own base, and what remains is
// 5.1.3, "Base URI from the Retrieval URI", which only the caller can supply.
// 3.2.1 Section 4.1.2.2.1 says as much, and 3.1 leaves it unsaid rather than
// otherwise: implementations "SHOULD allow users to provide documents with
// their intended retrieval URIs"
inline auto openapi_canonical_base(const std::string_view input)
    -> JSON::String {
  if (input.empty()) {
    return {};
  }

  std::optional<URI> base;
  try {
    base.emplace(input);
  } catch (const URIParseError &) {
    base.reset();
  }

  // RFC 3986 Section 5.2.1: "only the scheme component is required to be
  // present in a base URI". Anything without one cannot resolve a reference
  // RFC 3986 Section 5.2.2 resolves a reference against a base's scheme,
  // authority, path and query, and never against its fragment, so a fragment
  // is no part of what a base is. Keeping one would also put two of them in
  // every location this frame reports
  if (base.has_value() && base.value().scheme().has_value()) {
    base.value().canonicalize();
    // A URI that names a scheme writes out as at least that scheme, so what
    // comes back of it is never nothing
    const auto result{base.value().recompose_without_fragment()};
    assert(result.has_value());
    return result.value();
  }

  throw OpenAPIError{"The OpenAPI Description base must be a URI with a "
                     "scheme",
                     EMPTY_POINTER};
}

// Every Object gets one of these. The nearest recorded ancestor is the parent,
// which holds because an Object is always recorded before anything inside it
//
// Appendix G of OAS 3.2, and Section 4.3.2 of 3.1, say of one place read as
// two
// kinds of Object:
//
//   the resulting behavior is implementation defined, and MAY be treated as
//   an error if detected. An example would be referencing an empty Schema
//   Object under `#/components/schemas` where a Path Item Object is expected,
//   as an empty object is valid for both types
//
// Detecting it is exactly what recording every Object by where it sits comes
// to, and letting the last read win would have the order the description
// happens to be written in decide what a place is, which is worse than saying
// so. What a reference reaches twice as the same kind is no conflict
inline auto openapi_record(OpenAPIWalk &walk, const Pointer &pointer,
                           const OpenAPIObjectKind kind,
                           JSON::String default_dialect = {},
                           JSON::String base = {}) -> void {
  auto uri{openapi_location_uri(walk.base, pointer)};
  const auto known{walk.locations.find(uri)};
  // Reading one place twice records it once, so what an allowance is spent on
  // is the places a description holds rather than the times it is read
  if (known == walk.locations.cend()) {
    if (walk.remaining == 0) {
      throw OpenAPIFrameLimitError{walk.limit};
    }

    walk.remaining -= 1;
  }

  if (known != walk.locations.cend() && known->second.type != kind) {
    throw OpenAPIError{"This place is read as more than one kind of Object",
                       walk.base, pointer};
  }

  walk.locations.insert_or_assign(
      std::move(uri),
      OpenAPILocation{.type = kind,
                      .pointer = pointer,
                      .default_dialect = std::move(default_dialect),
                      .base = std::move(base)});
}

inline auto openapi_expect_object(const JSON &value, const Pointer &location,
                                  const StaticString message) -> void {
  if (!value.is_object()) {
    throw OpenAPIError{message, location};
  }
}

inline auto openapi_expect_array(const JSON &value, const Pointer &location,
                                 const StaticString message) -> void {
  if (!value.is_array()) {
    throw OpenAPIError{message, location};
  }
}

inline auto openapi_expect_boolean(const JSON &value, const Pointer &base,
                                   const JSON::StringView field,
                                   const StaticString message) -> void {
  if (!value.is_boolean()) {
    throw OpenAPIError{message, openapi_child(base, field)};
  }
}

// A Schema Object is where framing stops, and Section 4.8.24 permits it to be
// "the boolean value `true`" or "the boolean value `false`" as well as an
// object, which is all the meta-schema asserts of one it leaves unvalidated.
// Its location is the handoff: a pointer, the base its key carries, and the
// dialect in force, which is everything a JSON Schema implementation needs to
// take it from here
inline auto openapi_expect_schema(const JSON &value, const Pointer &location,
                                  OpenAPIWalk &walk) -> void {
  // OpenAPI Specification 3.1.1, Section 4.8.24: "The empty schema (which
  // allows any instance to validate) MAY be represented by the boolean value
  // `true` and a schema which allows no instance to validate MAY be
  // represented by the boolean value `false`".
  //
  // No release of 3.0 says anything of the kind. What it says instead is that
  // a Schema Object "is an extended subset of JSON Schema Specification Draft
  // Wright-00", and Section 4.4 of that draft reads "A JSON schema MUST be an
  // object", so the boolean form is one the later revision brings and the
  // earlier one has no room for
  if (walk.version >= OpenAPIVersion::OPENAPI_3_1) {
    if (!value.is_object() && !value.is_boolean()) {
      throw OpenAPIError{"A Schema Object must be an object or a boolean",
                         location};
    }
  } else if (!value.is_object()) {
    throw OpenAPIError{"A Schema Object must be an object", location};
  }

  // A Schema Object is a handoff rather than something this module reads, so
  // its position carries both of the things whatever reads inside it needs:
  // the dialect in force and the base to resolve against
  openapi_record(walk, location, OpenAPIObjectKind::Schema, walk.dialect,
                 walk.base);
}

inline auto openapi_check_map_of_strings(const JSON &value,
                                         const Pointer &location,
                                         const StaticString type_message,
                                         const StaticString entry_message)
    -> void {
  openapi_expect_object(value, location, type_message);
  for (const auto &entry : value.as_object()) {
    if (!entry.second.is_string()) {
      throw OpenAPIError{entry_message, openapi_child(location, entry.first)};
    }
  }
}

inline auto openapi_check_array_of_strings(const JSON &value,
                                           const Pointer &location,
                                           const StaticString type_message,
                                           const StaticString entry_message)
    -> void {
  openapi_expect_array(value, location, type_message);
  std::size_t index{0};
  for (const auto &entry : value.as_array()) {
    if (!entry.is_string()) {
      throw OpenAPIError{entry_message, openapi_child(location, index)};
    }

    index += 1;
  }
}

// Where an expression a template declares sits, as the offsets of the braces
// delimiting it. No opening offset means none begins, and an opening without a
// closing one means a run that never closes
struct OpenAPIBraceExpression {
  JSON::StringView::size_type opening{JSON::StringView::npos};
  JSON::StringView::size_type closing{JSON::StringView::npos};
};

// The next expression a template declares at or after a position. OpenAPI
// Specification 3.1.1, Section 3.5: "Path templating refers to the usage of
// template expressions, delimited by curly braces (`{}`), to mark a section of
// a URL path as replaceable using path parameters", and Section 4.8.5 names
// server variables the same way. Nothing there says what an unbalanced brace
// means, so a run that never closes is no expression, and what each reader
// makes of one is left to it
inline auto
openapi_next_brace_expression(const JSON::StringView value,
                              const JSON::StringView::size_type cursor)
    -> OpenAPIBraceExpression {
  const auto opening{value.find('{', cursor)};
  if (opening == JSON::StringView::npos) {
    return {};
  }

  return {.opening = opening, .closing = value.find('}', opening)};
}

// The expressions a template declares between curly braces, where a run that
// never closes ends the reading
inline auto openapi_brace_expressions(const JSON::StringView value)
    -> std::vector<JSON::StringView> {
  std::vector<JSON::StringView> result;
  JSON::StringView::size_type cursor{0};
  while (cursor < value.size()) {
    const auto expression{openapi_next_brace_expression(value, cursor)};
    if (expression.opening == JSON::StringView::npos ||
        expression.closing == JSON::StringView::npos) {
      break;
    }

    result.push_back(value.substr(expression.opening + 1,
                                  expression.closing - expression.opening - 1));
    cursor = expression.closing + 1;
  }

  return result;
}

inline auto openapi_expect_string(const JSON &value, const Pointer &base,
                                  const JSON::StringView field,
                                  const StaticString message)
    -> JSON::StringView {
  if (!value.is_string()) {
    throw OpenAPIError{message, openapi_child(base, field)};
  }

  return value.to_string();
}

// A field an Object may leave out, which is checked only where it is written.
// The overwhelming majority of what this specification asks of a field is that
// it holds a string, so that shape is worth reading as one line
inline auto openapi_check_optional_string(const JSON &value,
                                          const Pointer &base,
                                          const JSON::StringView field,
                                          const JSON::Object::hash_type &hash,
                                          const StaticString message) -> void {
  const auto *member{value.try_at(field, hash)};
  if (member != nullptr) {
    openapi_expect_string(*member, base, field, message);
  }
}

// A field an Object must declare, handed back already found, so that what
// follows reads what is there rather than what might be
inline auto openapi_require(const JSON &value, const JSON::StringView field,
                            const JSON::Object::hash_type &hash,
                            const Pointer &base, const StaticString message)
    -> const JSON & {
  const auto *member{value.try_at(field, hash)};
  if (member == nullptr) {
    throw OpenAPIError{message, base};
  }

  return *member;
}

// OpenAPI Specification 3.1.1, Section 4.6: "Unless specified otherwise, all
// fields that are URIs MAY be relative references as defined by RFC3986", so
// what these fields hold is a URI reference rather than an absolute URI
inline auto openapi_expect_uri_reference(const JSON &value, const Pointer &base,
                                         const JSON::StringView field,
                                         const StaticString type_message,
                                         const StaticString syntax_message)
    -> JSON::StringView {
  const auto result{openapi_expect_string(value, base, field, type_message)};
  if (!URI::is_uri_reference(result)) {
    throw OpenAPIError{syntax_message, openapi_child(base, field)};
  }

  return result;
}

inline auto openapi_expect_enumeration(
    const JSON &value, const Pointer &base, const JSON::StringView field,
    const std::initializer_list<JSON::StringView> options,
    const StaticString type_message, const StaticString value_message)
    -> JSON::StringView {
  const auto result{openapi_expect_string(value, base, field, type_message)};
  if (std::ranges::find(options, result) == options.end()) {
    throw OpenAPIError{value_message, openapi_child(base, field)};
  }

  return result;
}

} // namespace sourcemeta::core

#endif
