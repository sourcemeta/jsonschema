#ifndef SOURCEMETA_CORE_JSONSCHEMA_HELPERS_H
#define SOURCEMETA_CORE_JSONSCHEMA_HELPERS_H

#include <sourcemeta/core/jsonschema.h>
#include <sourcemeta/core/text.h>
#include <sourcemeta/core/uri.h>

#include <algorithm>     // std::equal
#include <array>         // std::array, std::to_array
#include <cassert>       // assert
#include <deque>         // std::deque
#include <exception>     // std::exception, std::exception_ptr,
                         // std::current_exception
#include <functional>    // std::equal_to, std::hash
#include <optional>      // std::optional, std::nullopt
#include <string_view>   // std::string_view, std::string_view_literals
#include <unordered_map> // std::unordered_map
#include <unordered_set> // std::unordered_set
#include <utility>       // std::pair, std::move, std::forward, std::unreachable
#include <vector>        // std::vector

namespace sourcemeta::core {

using namespace std::string_view_literals;

constexpr auto JSONSCHEMA_HASH_ID{JSON::Object::hash("$id"sv)};
constexpr auto JSONSCHEMA_HASH_LEGACY_ID{JSON::Object::hash("id"sv)};
constexpr auto JSONSCHEMA_HASH_SCHEMA{JSON::Object::hash("$schema"sv)};
constexpr auto JSONSCHEMA_HASH_REF{JSON::Object::hash("$ref"sv)};
constexpr auto JSONSCHEMA_HASH_RECURSIVE_REF{
    JSON::Object::hash("$recursiveRef"sv)};
constexpr auto JSONSCHEMA_HASH_DYNAMIC_REF{JSON::Object::hash("$dynamicRef"sv)};
constexpr auto JSONSCHEMA_HASH_ANCHOR{JSON::Object::hash("$anchor"sv)};
constexpr auto JSONSCHEMA_HASH_DYNAMIC_ANCHOR{
    JSON::Object::hash("$dynamicAnchor"sv)};
constexpr auto JSONSCHEMA_HASH_RECURSIVE_ANCHOR{
    JSON::Object::hash("$recursiveAnchor"sv)};
constexpr auto JSONSCHEMA_HASH_VOCABULARY{JSON::Object::hash("$vocabulary"sv)};
constexpr auto JSONSCHEMA_HASH_DEFS{JSON::Object::hash("$defs"sv)};
constexpr auto JSONSCHEMA_HASH_DEFINITIONS{JSON::Object::hash("definitions"sv)};
constexpr auto JSONSCHEMA_HASH_EXTERNAL_DOCS{
    JSON::Object::hash("externalDocs"sv)};
constexpr auto JSONSCHEMA_HASH_URL{JSON::Object::hash("url"sv)};
constexpr auto EXTENSION_DEFINITIONS_KEYWORD{"x-definitions"sv};
constexpr auto DIALECT_OVERRIDE_KEYWORD{
    "x-sourcemeta-dialect-override-subschema"sv};
constexpr auto JSONSCHEMA_HASH_DIALECT_OVERRIDE{
    JSON::Object::hash(DIALECT_OVERRIDE_KEYWORD)};

// A switch that names every enumerator and carries no default of its own
// still holds an arm for the value outside the enumeration that never
// arrives, which Clang counts as one that nothing took. Writing the last arm
// of each switch below as the default there takes that arm away, while the
// compilers reading a case label keep being the ones that catch a base
// dialect added later. The directives stay out of the functions because one
// inside a body reads as a line that never ran
#if defined(__clang__)
#define SOURCEMETA_CORE_JSONSCHEMA_LEGACY_IDENTIFIER_DIALECTS default
#define SOURCEMETA_CORE_JSONSCHEMA_NO_DEFINITIONS_DIALECTS default
#else
#define SOURCEMETA_CORE_JSONSCHEMA_LEGACY_IDENTIFIER_DIALECTS                  \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:                                 \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER:                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:                                 \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER
#define SOURCEMETA_CORE_JSONSCHEMA_NO_DEFINITIONS_DIALECTS                     \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER
#endif

/// A keyword whose name is only known once the base dialect is, paired with
/// the hash of that name so that looking it up does not have to hash it again
struct SchemaKeyword {
  JSON::StringView name;
  JSON::Object::hash_type hash;
};

auto base_dialect_uri(const SchemaBaseDialect base_dialect) -> std::string_view;

auto identify(const sourcemeta::core::JSON &schema,
              const SchemaResolver &resolver,
              std::string_view default_dialect = "",
              bool allow_dialect_override = true) -> std::string_view;
auto identify(const sourcemeta::core::JSON &schema,
              const SchemaBaseDialect base_dialect,
              std::string_view default_id = "") -> std::string_view;

auto base_dialect(const sourcemeta::core::JSON &schema,
                  const SchemaResolver &resolver,
                  std::string_view default_dialect = "",
                  bool allow_dialect_override = true)
    -> std::optional<SchemaBaseDialect>;

auto dialect(const sourcemeta::core::JSON &schema,
             std::string_view default_dialect = "",
             bool allow_dialect_override = true) -> std::string_view;

auto vocabularies(const SchemaResolver &resolver,
                  const SchemaBaseDialect base_dialect,
                  std::string_view dialect) -> SchemaVocabularies;
auto to_base_dialect(const std::string_view base_dialect)
    -> std::optional<SchemaBaseDialect>;
auto metaschema_try_embedded(const sourcemeta::core::JSON &schema,
                             std::string_view identifier,
                             const SchemaResolver &resolver)
    -> const sourcemeta::core::JSON *;
auto vocabulary_uri(SchemaVocabularies::Known vocabulary) -> std::string_view;
auto vocabulary_uri(const SchemaVocabularies::URI &vocabulary)
    -> std::string_view;

inline auto id_keyword(const SchemaBaseDialect base_dialect) -> SchemaKeyword {
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_2020_12:
    case SchemaBaseDialect::JSON_SCHEMA_2020_12_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_2019_09:
    case SchemaBaseDialect::JSON_SCHEMA_2019_09_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER:
      return {.name = "$id"sv, .hash = JSONSCHEMA_HASH_ID};
    SOURCEMETA_CORE_JSONSCHEMA_LEGACY_IDENTIFIER_DIALECTS:
      return {.name = "id"sv, .hash = JSONSCHEMA_HASH_LEGACY_ID};
  }

    // Clang settles that no other value arrives, so only GCC and MSVC
    // need to be told that the end of this function is never reached
#if !defined(__clang__)
  std::unreachable();
#endif
}

// A base dialect names the keyword that introduces an identifier, but a
// dialect built on top of it may leave that keyword out of its own
// vocabularies, in which case nothing the schema writes can introduce one.
// Every dialect the specifications define keeps the two in step, so this only
// parts ways for a custom dialect that drops the keyword
inline auto dialect_defines_identifier(const SchemaWalker &walker,
                                       const SchemaVocabularies &vocabularies,
                                       const SchemaBaseDialect base_dialect)
    -> bool {
  return schema_defines_keyword(walker, vocabularies,
                                id_keyword(base_dialect).name);
}

// A token of digits alone names an object member of that name and an array
// element of that index, which is settled by what the token meets rather than
// by the token, so a pointer parsed out of a fragment and a path a caller
// built out of the names it walked can spell the one place two ways
// See https://www.rfc-editor.org/rfc/rfc6901#section-4
inline auto names_the_same_place(const WeakPointer::Token &left,
                                 const WeakPointer::Token &right) -> bool {
  if (left.is_property() == right.is_property()) {
    return left == right;
  }

  const auto &property{left.is_property() ? left : right};
  const auto &index{left.is_property() ? right : left};
  DigitsBuffer buffer;
  return property.to_property() == digits_view(index.to_index(), buffer);
}

// Whether a path the caller selected holds the place a pointer names, which is
// what the path names and everything under it
inline auto falls_within(const WeakPointer &pointer, const WeakPointer &path)
    -> bool {
  if (pointer.size() < path.size()) {
    return false;
  }

  return std::equal(path.cbegin(), path.cend(), pointer.cbegin(),
                    names_the_same_place);
}

// Whether a reference is the one a document makes by declaring the dialect it
// is written against, which framing records at the keyword that declares it
// rather than anywhere else
inline auto declares_a_dialect(const WeakPointer &pointer) -> bool {
  assert(!pointer.empty());
  assert(pointer.back().is_property());
  return pointer.back().to_property() == "$schema";
}

// Naming an official dialect to declare one asks nothing of whoever reads the
// document, as every reader of those specifications is expected to know them
// already, while naming one by reference asks for the document itself. Any
// other dialect counts like every other destination, as a reader that does not
// have it cannot tell what the document means without fetching it first
inline auto
is_skippable_metaschema_reference(const WeakPointer &pointer,
                                  const JSON::StringView destination) -> bool {
  return declares_a_dialect(pointer) && schema_is_official(destination);
}

// Asking whether a URI is already known happens from whatever view the caller
// holds, so the question has to be answerable without an owned string
struct URIHash {
  using is_transparent = void;

  [[nodiscard]] auto operator()(const std::string_view value) const noexcept
      -> std::size_t {
    return std::hash<std::string_view>{}(value);
  }
};

using SchemaResolverCache =
    std::unordered_map<JSON::String, SchemaResolverResult, URIHash,
                       std::equal_to<>>;

// Framing keeps what it probed for only as long as the frame that probed it,
// so an operation that builds a frame per document asks for the same
// meta-schema once per document. What this holds is handed back by reference,
// which a resolver backed by storage of its own costs nothing to keep, and the
// map keeps those references put as it grows. The result borrows both of them,
// so it must not outlive either
inline auto resolver_with_cache(const SchemaResolver &resolver,
                                SchemaResolverCache &cache) -> SchemaResolver {
  return [&resolver,
          &cache](const std::string_view identifier) -> SchemaResolverResult {
    auto match{cache.find(identifier)};
    if (match == cache.cend()) {
      match =
          cache.emplace(JSON::String{identifier}, resolver(identifier)).first;
    }

    if (!match->second.has_value()) {
      return std::nullopt;
    }

    return match->second.value();
  };
}

// A schema may pin a meta-schema that it carries within itself, so looking
// there before the resolver is what keeps a document that describes itself
// from being read against whatever else answers to that name. The result
// borrows both of them, so it must not outlive either
inline auto resolver_with_embedded(const sourcemeta::core::JSON &schema,
                                   const SchemaResolver &resolver)
    -> SchemaResolver {
  return [&schema,
          &resolver](const std::string_view target) -> SchemaResolverResult {
    const auto *embedded{
        sourcemeta::core::metaschema_try_embedded(schema, target, resolver)};
    if (embedded != nullptr) {
      return *embedded;
    }

    return resolver(target);
  };
}

inline auto vocabularies_with_embedded(const sourcemeta::core::JSON &schema,
                                       const SchemaResolver &resolver,
                                       const SchemaBaseDialect base_dialect,
                                       const std::string_view dialect)
    -> SchemaVocabularies {
  return sourcemeta::core::vocabularies(
      resolver_with_embedded(schema, resolver), base_dialect, dialect);
}

// Every name this implementation knows for a location reserved for schema
// definitions, in the order a dialect that reserves more than one prefers them
constexpr auto DEFINITIONS_KEYWORDS{std::to_array<std::string_view>(
    {"$defs", "definitions", EXTENSION_DEFINITIONS_KEYWORD})};

// Which of those names the dialect in force actually reserves. Asking its own
// vocabularies rather than its base dialect is what keeps a dialect that drops
// or renames the location from being handed the one its base dialect would use
inline auto definitions_keyword(const SchemaWalker &walker,
                                const SchemaVocabularies &vocabularies)
    -> std::string_view {
  for (const auto candidate : DEFINITIONS_KEYWORDS) {
    if (walker(candidate, vocabularies).type ==
        SchemaKeywordType::LocationMembers) {
      return candidate;
    }
  }

  return {};
}

inline auto definitions_keyword(const SchemaBaseDialect base_dialect)
    -> std::string_view {
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_2020_12:
    case SchemaBaseDialect::JSON_SCHEMA_2020_12_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_2019_09:
    case SchemaBaseDialect::JSON_SCHEMA_2019_09_HYPER:
      return "$defs";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
      return "definitions";
    SOURCEMETA_CORE_JSONSCHEMA_NO_DEFINITIONS_DIALECTS:
      return "";
  }

    // Clang settles that no other value arrives, so only GCC and MSVC
    // need to be told that the end of this function is never reached
#if !defined(__clang__)
  std::unreachable();
#endif
}

// In older drafts, the presence of `$ref` would override any sibling keywords
// See
// https://json-schema.org/draft-07/draft-handrews-json-schema-01#rfc.section.8.3
inline auto
ref_overrides_adjacent_keywords(const SchemaBaseDialect base_dialect) -> bool {
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER:
      return true;
    default:
      return false;
  }
}

// Whether a boolean reads as a schema at all. Every dialect before Draft 6
// says a schema is an object, which the meta-schema of each states as
// `"type": "object"`, and Draft 6 is the first to write
// `"type": ["object", "boolean"]` instead
inline auto supports_boolean_schemas(const SchemaBaseDialect base_dialect)
    -> bool {
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER:
      return false;
    default:
      return true;
  }
}

// The identifier of an embedded resource is a URI reference, so a relative one
// means nothing on its own. It resolves against the base of the document that
// embeds it, exactly as a reference to the same resource would, which is what
// lets a document name an embedded meta-schema it declares relatively.
//
// The base is read with the same keyword the candidate declared, as a resource
// spelled with a keyword the dialect in force does not read is never a link
// that validation accepts, and letting it answer here only lets it hide the
// resource that would have been accepted
inline auto embedded_metaschema_identifier_matches(
    const sourcemeta::core::JSON &candidate, const SchemaKeyword keyword,
    const std::string_view identifier,
    const std::optional<sourcemeta::core::JSON::String> &canonical,
    const sourcemeta::core::JSON &base_document) -> bool {
  if (!candidate.is_object()) {
    return false;
  }

  const auto *value{candidate.try_at(keyword.name, keyword.hash)};
  if ((value == nullptr) || !value->is_string()) {
    return false;
  }

  const auto &current{value->to_string()};
  if (current == identifier) {
    return true;
  }

  // An identifier that reads as no URI has no canonical form to be compared
  // against, which is as good as not matching whatever it is held up to
  if (!canonical.has_value()) {
    return false;
  }

  const auto settled{sourcemeta::core::URI::try_canonicalize(current)};
  if (!settled.has_value()) {
    return false;
  }

  if (settled.value() == canonical.value()) {
    return true;
  }

  // An empty identifier, and one that is nothing but an empty fragment,
  // declare no resource at all, so they never name one. Without this they
  // would resolve to the base itself and match whatever it is
  if (current.empty() || current == "#") {
    return false;
  }

  const auto *base_value{base_document.try_at(keyword.name, keyword.hash)};
  if ((base_value == nullptr) || !base_value->is_string()) {
    return false;
  }

  try {
    const sourcemeta::core::URI base{base_value->to_string()};
    // A base that is itself relative cannot anchor anything, as resolving
    // against it would only produce another relative reference
    if (base.is_relative()) {
      return false;
    }

    sourcemeta::core::URI relative{sourcemeta::core::JSON::String{current}};
    if (!relative.is_relative()) {
      return false;
    }

    return relative.resolve_from(base).canonicalize().recompose() ==
           canonical.value();
  } catch (const sourcemeta::core::URIParseError &) {
    return false;
  }
}

// The identifier keywords a search may be scoped to, in the order the base
// dialects that reserve them came about
constexpr std::array<SchemaKeyword, 2> EMBEDDED_METASCHEMA_KEYWORDS{
    {{.name = "$id"sv, .hash = JSONSCHEMA_HASH_ID},
     {.name = "id"sv, .hash = JSONSCHEMA_HASH_LEGACY_ID}}};

struct EmbeddedMetaschemaLink {
  const sourcemeta::core::JSON *schema;
  sourcemeta::core::JSON::StringView identifier;
  std::string_view container;
};

// More than one entry can answer to the same identifier, as a document may
// spell identifiers with a keyword the dialect in force does not read. Every
// match is collected, in the order the containers and their entries come, so
// that a candidate the chain later rejects cannot hide a valid one behind it
inline auto embedded_metaschema_candidates(
    const sourcemeta::core::JSON &document, const std::string_view identifier,
    const SchemaKeyword keyword) -> std::vector<EmbeddedMetaschemaLink> {
  std::vector<EmbeddedMetaschemaLink> result;
  if (!document.is_object()) {
    return result;
  }

  const auto canonical{sourcemeta::core::URI::try_canonicalize(identifier)};

  constexpr std::array<SchemaKeyword, 2> CONTAINERS{
      {{.name = "$defs"sv, .hash = JSONSCHEMA_HASH_DEFS},
       {.name = "definitions"sv, .hash = JSONSCHEMA_HASH_DEFINITIONS}}};
  for (const auto container : CONTAINERS) {
    const auto *entries{document.try_at(container.name, container.hash)};
    if ((entries == nullptr) || !entries->is_object()) {
      continue;
    }

    for (const auto &entry : entries->as_object()) {
      if (embedded_metaschema_identifier_matches(
              entry.second, keyword, identifier, canonical, document)) {
        result.push_back({.schema = &entry.second,
                          .identifier = identifier,
                          .container = container.name});
      }
    }
  }

  return result;
}

inline auto embedded_metaschema_link_valid(
    const sourcemeta::core::JSON &link, const std::string_view identifier,
    const std::string_view container, const SchemaBaseDialect base_dialect,
    const sourcemeta::core::JSON &base_document) -> bool {
  // In 2019-09 and 2020-12, `definitions` is still supported for backwards
  // compatibility, so the older name answers for a dialect that reserves the
  // newer one as well as for the ones that reserve it in their own right. A
  // candidate is only ever found under one of those two names, which leaves
  // the newer one reserved as the whole of what the older name answers for
  const auto keyword{definitions_keyword(base_dialect)};
  assert(container == "$defs" || container == "definitions");
  if (container != keyword && keyword != "$defs") {
    return false;
  }

  const auto canonical{sourcemeta::core::URI::try_canonicalize(identifier)};

  return embedded_metaschema_identifier_matches(
      link, id_keyword(base_dialect), identifier, canonical, base_document);
}

// A caller-supplied resolver, walker, or callback may throw anything of its
// own, including a type that spells the same as one an operation raises and
// handles itself, while framing and the dialect lookups it takes reach for
// those components of their own accord. Marking whatever the caller throws on
// the way out is what holds an operation's handlers to failures of the
// library's own making, and the boundary that unwraps this rethrows the very
// exception that was thrown, dynamic type and all. This carries no error of
// its own, and a handler that means to catch what the caller threw unwraps
// this rather than reading anything out of it
struct ForeignError : public std::exception {
  // Only one of the standard libraries this builds against gives this a move
  // constructor, so taking it by value would copy on the other one
  // NOLINTNEXTLINE(modernize-pass-by-value)
  explicit ForeignError(const std::exception_ptr &value) : error{value} {
  }

  std::exception_ptr error;
};

// ClangTidy 23 reports the pack this forwards as never forwarded, as it does
// not see through a generic lambda that spells out its template parameters
// The result borrows the function, so it must not outlive it
template <typename Function>
inline auto guard_foreign(const Function &function) {
  return [&function]<typename... Arguments>(
             // NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward)
             Arguments &&...arguments) -> decltype(auto) {
    try {
      return function(std::forward<Arguments>(arguments)...);
    } catch (...) {
      throw ForeignError{std::current_exception()};
    }
  };
}

#undef SOURCEMETA_CORE_JSONSCHEMA_LEGACY_IDENTIFIER_DIALECTS
#undef SOURCEMETA_CORE_JSONSCHEMA_NO_DEFINITIONS_DIALECTS

} // namespace sourcemeta::core

#endif
