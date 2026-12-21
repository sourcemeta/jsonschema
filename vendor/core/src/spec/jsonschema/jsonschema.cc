#include <sourcemeta/core/jsonschema.h>

#include "helpers.h"

#include <cassert>       // assert
#include <sstream>       // std::ostringstream
#include <string_view>   // std::string_view
#include <unordered_set> // std::unordered_set
#include <utility>       // std::move, std::to_underlying, std::unreachable

namespace {

// How many meta-schemas deep a chain of them may go before determining a base
// dialect gives up. A document declares the dialect it is written against,
// which may itself declare another, and following that is what settles which
// revision of the specification applies. Every revision needs a handful of
// links at most, so a chain longer than this is one no document means, and
// following it is recursion, so the stack is what an unbounded one costs
constexpr std::size_t BASE_DIALECT_CHAIN_LIMIT{64};

} // namespace

// A switch that names every enumerator and carries no default of its own
// still holds an arm for the value outside the enumeration that never
// arrives, which Clang counts as one that nothing took, and so does the arm
// of a switch that stands for the values its caller never hands it. Writing
// the last arm of each switch below as the default there takes that arm away,
// while the compilers reading a case label keep being the ones that catch a
// base dialect added later. The directives stay out of the functions because
// one inside a body reads as a line that never ran
#if defined(__clang__)
#define SOURCEMETA_CORE_JSONSCHEMA_LAST_BASE_DIALECT default
#define SOURCEMETA_CORE_JSONSCHEMA_CORE_OF_2019_09 default
#define SOURCEMETA_CORE_JSONSCHEMA_LAST_PRE_VOCABULARY default
#else
#define SOURCEMETA_CORE_JSONSCHEMA_LAST_BASE_DIALECT                           \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER
#define SOURCEMETA_CORE_JSONSCHEMA_CORE_OF_2019_09                             \
  case SchemaBaseDialect::JSON_SCHEMA_2019_09:                                 \
  case SchemaBaseDialect::JSON_SCHEMA_2019_09_HYPER
#define SOURCEMETA_CORE_JSONSCHEMA_LAST_PRE_VOCABULARY                         \
  case SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER
#endif

// TODO: Make this function detect schemas only using identifier/comment
// keywords, etc
auto sourcemeta::core::base_dialect_uri(const SchemaBaseDialect base_dialect)
    -> std::string_view {
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_2020_12:
      return "https://json-schema.org/draft/2020-12/schema";
    case SchemaBaseDialect::JSON_SCHEMA_2020_12_HYPER:
      return "https://json-schema.org/draft/2020-12/hyper-schema";
    case SchemaBaseDialect::JSON_SCHEMA_2019_09:
      return "https://json-schema.org/draft/2019-09/schema";
    case SchemaBaseDialect::JSON_SCHEMA_2019_09_HYPER:
      return "https://json-schema.org/draft/2019-09/hyper-schema";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
      return "http://json-schema.org/draft-07/schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER:
      return "http://json-schema.org/draft-07/hyper-schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
      return "http://json-schema.org/draft-06/schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER:
      return "http://json-schema.org/draft-06/hyper-schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
      return "http://json-schema.org/draft-04/schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER:
      return "http://json-schema.org/draft-04/hyper-schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
      return "http://json-schema.org/draft-03/schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
      return "http://json-schema.org/draft-03/hyper-schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:
      return "http://json-schema.org/draft-02/hyper-schema#";
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:
      return "http://json-schema.org/draft-01/hyper-schema#";
    SOURCEMETA_CORE_JSONSCHEMA_LAST_BASE_DIALECT:
      return "http://json-schema.org/draft-00/hyper-schema#";
  }

    // Clang settles that no other value arrives, so only GCC and MSVC
    // need to be told that the end of this function is never reached
#if !defined(__clang__)
  std::unreachable();
#endif
}

auto sourcemeta::core::operator<<(std::ostream &stream,
                                  const SchemaBaseDialect base_dialect)
    -> std::ostream & {
  return stream << base_dialect_uri(base_dialect);
}

auto sourcemeta::core::to_base_dialect(const std::string_view base_dialect)
    -> std::optional<SchemaBaseDialect> {
  if (base_dialect == "https://json-schema.org/draft/2020-12/schema" ||
      base_dialect == "http://json-schema.org/draft/2020-12/schema") {
    return SchemaBaseDialect::JSON_SCHEMA_2020_12;
  }
  if (base_dialect == "https://json-schema.org/draft/2020-12/hyper-schema" ||
      base_dialect == "http://json-schema.org/draft/2020-12/hyper-schema") {
    return SchemaBaseDialect::JSON_SCHEMA_2020_12_HYPER;
  }
  if (base_dialect == "https://json-schema.org/draft/2019-09/schema" ||
      base_dialect == "http://json-schema.org/draft/2019-09/schema") {
    return SchemaBaseDialect::JSON_SCHEMA_2019_09;
  }
  if (base_dialect == "https://json-schema.org/draft/2019-09/hyper-schema" ||
      base_dialect == "http://json-schema.org/draft/2019-09/hyper-schema") {
    return SchemaBaseDialect::JSON_SCHEMA_2019_09_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-07/schema#" ||
      base_dialect == "https://json-schema.org/draft-07/schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_7;
  }
  if (base_dialect == "http://json-schema.org/draft-07/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-07/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-06/schema#" ||
      base_dialect == "https://json-schema.org/draft-06/schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_6;
  }
  if (base_dialect == "http://json-schema.org/draft-06/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-06/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-04/schema#" ||
      base_dialect == "https://json-schema.org/draft-04/schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_4;
  }
  if (base_dialect == "http://json-schema.org/draft-04/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-04/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-03/schema#" ||
      base_dialect == "https://json-schema.org/draft-03/schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_3;
  }
  if (base_dialect == "http://json-schema.org/draft-03/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-03/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-02/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-02/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-01/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-01/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER;
  }
  if (base_dialect == "http://json-schema.org/draft-00/hyper-schema#" ||
      base_dialect == "https://json-schema.org/draft-00/hyper-schema#") {
    return SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER;
  }

  return std::nullopt;
}

auto sourcemeta::core::identify(const sourcemeta::core::JSON &schema,
                                const SchemaResolver &resolver,
                                std::string_view default_dialect,
                                const bool allow_dialect_override)
    -> std::string_view {
  const auto maybe_base_dialect{sourcemeta::core::base_dialect(
      schema, resolver, default_dialect, allow_dialect_override)};
  if (maybe_base_dialect.has_value()) {
    return identify(schema, maybe_base_dialect.value());
  }

  return {};
}

auto sourcemeta::core::identify(const sourcemeta::core::JSON &schema,
                                const SchemaBaseDialect base_dialect,
                                std::string_view default_id)
    -> std::string_view {
  if (!schema.is_object()) {
    return default_id;
  }

  const auto keyword{sourcemeta::core::id_keyword(base_dialect)};
  const auto *identifier{schema.try_at(keyword.name, keyword.hash)};
  if (identifier == nullptr) {
    return default_id;
  }

  if (!identifier->is_string()) {
    std::ostringstream value;
    sourcemeta::core::stringify(*identifier, value);
    throw sourcemeta::core::SchemaKeywordError(
        "The schema identifier is invalid", keyword.name, value.str());
  }

  // In older drafts, the presence of `$ref` would override any sibling
  // keywords. Note that `$ref` was first introduced in Draft 3, so we
  // don't check for base dialects lower than that.
  // See
  // https://json-schema.org/draft-07/draft-handrews-json-schema-01#rfc.section.8.3
  if (schema.defines("$ref"sv, sourcemeta::core::JSONSCHEMA_HASH_REF) &&
      (base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_7 ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_6 ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_4 ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_3 ||
       base_dialect == SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER)) {
    return default_id;
  }

  // An empty string identifier and an identifier consisting solely of the
  // empty-fragment marker "#" are both valid URI-references that resolve to
  // the parent base, carrying no information. We treat them as if no
  // identifier was declared at all (i.e. no new schema resource is
  // introduced).
  // See
  // https://json-schema.org/draft/2019-09/draft-handrews-json-schema-02#rfc.section.8.2.2
  // See
  // https://json-schema.org/draft/2020-12/draft-bhutton-json-schema-01#section-8.2.1-5
  if (identifier->to_string().empty() || identifier->to_string() == "#") {
    return default_id;
  }

  return identifier->to_string();
}

auto sourcemeta::core::schema_reidentify(sourcemeta::core::JSON &schema,
                                         std::string_view new_identifier,
                                         const SchemaWalker &walker,
                                         const SchemaResolver &resolver,
                                         std::string_view default_dialect)
    -> void {
  const auto resolved_base_dialect{
      sourcemeta::core::base_dialect(schema, resolver, default_dialect)};
  if (!resolved_base_dialect.has_value()) {
    throw sourcemeta::core::SchemaUnknownBaseDialectError();
  }

  // Writing the keyword anyway would leave an identifier that every reader of
  // this dialect goes on to ignore, which is worse than refusing outright
  const auto effective_dialect{
      sourcemeta::core::dialect(schema, default_dialect)};
  if (!sourcemeta::core::dialect_defines_identifier(
          walker,
          sourcemeta::core::vocabularies_with_embedded(
              schema, resolver, resolved_base_dialect.value(),
              effective_dialect),
          resolved_base_dialect.value())) {
    throw sourcemeta::core::SchemaKeywordError(
        "The dialect of the schema does not support identification",
        sourcemeta::core::id_keyword(resolved_base_dialect.value()).name,
        new_identifier);
  }

  schema_reidentify(schema, new_identifier, resolved_base_dialect.value());
}

auto sourcemeta::core::schema_identifier_keyword(
    const SchemaBaseDialect base_dialect) -> std::string_view {
  return sourcemeta::core::id_keyword(base_dialect).name;
}

auto sourcemeta::core::schema_defines_keyword(
    const SchemaWalker &walker, const SchemaVocabularies &vocabularies,
    const std::string_view keyword) -> bool {
  return walker(keyword, vocabularies).type != SchemaKeywordType::Unknown;
}

auto sourcemeta::core::schema_reidentify(sourcemeta::core::JSON &schema,
                                         std::string_view new_identifier,
                                         const SchemaBaseDialect base_dialect)
    -> void {
  assert((schema.is_object() || schema.is_boolean()));
  assert(schema.is_object());
  schema.assign(sourcemeta::core::id_keyword(base_dialect).name,
                sourcemeta::core::JSON{new_identifier});

  // If we schema_reidentify, and the identifier is still not retrievable, then
  // we are facing the Draft 7 `$ref` sibling edge case, and we cannot
  // really continue
  if (schema.defines("$ref"sv, sourcemeta::core::JSONSCHEMA_HASH_REF) &&
      identify(schema, base_dialect).empty()) {
    throw SchemaReferenceObjectResourceError(new_identifier);
  }
}

auto sourcemeta::core::dialect(const sourcemeta::core::JSON &schema,
                               std::string_view default_dialect,
                               const bool allow_dialect_override)
    -> std::string_view {
  assert((schema.is_object() || schema.is_boolean()));

  if (schema.is_boolean()) {
    return default_dialect;
  }

  // A declaration that is not even a string names no dialect at all, as
  // JSON Schema 2020-12 Section 8.1.1 has the value of this keyword "MUST be a
  // URI", so the document carrying one reads against nothing. That holds
  // however else a dialect could be found for the document, an override
  // standing beside the declaration included, as a document cannot be both
  // undeterminable and settled
  const auto *dialect_value{
      schema.try_at("$schema"sv, sourcemeta::core::JSONSCHEMA_HASH_SCHEMA)};
  if ((dialect_value != nullptr) && !dialect_value->is_string()) {
    std::ostringstream value;
    sourcemeta::core::stringify(*dialect_value, value);
    throw sourcemeta::core::SchemaKeywordError("The dialect value is invalid",
                                               "$schema", value.str());
  }

  if (allow_dialect_override) {
    const auto *override_value{
        schema.try_at(sourcemeta::core::DIALECT_OVERRIDE_KEYWORD,
                      sourcemeta::core::JSONSCHEMA_HASH_DIALECT_OVERRIDE)};
    if ((override_value != nullptr) && override_value->is_string() &&
        !override_value->to_string().empty()) {
      return override_value->to_string();
    }
  }

  if (dialect_value == nullptr) {
    return default_dialect;
  }

  return dialect_value->to_string();
}

// A URI that differs only in the case of its scheme or its host names the same
// meta-schema, so a dialect the library knows is still one it knows however
// the document happens to spell it. Settling a URI also drops an empty
// fragment, which the identifiers of the drafts before 2019-09 carry, so what
// the document spells is held up against the exact identifiers, against the
// settled form, and against the settled form with that fragment put back.
// Per JSON Schema 2020-12 Section 4.3.5, a URI naming a resource with an empty
// fragment is "considered to be non-canonical", and Section 8.2.1 warns that
// "this equivalence is not part of the RFC 3986 normalization process", so the
// fragment is put back here rather than taken on trust from a URI library.
// A spelling that settles to itself was already held up against the exact
// identifiers above, so only the form with the fragment put back is left for it
static auto base_dialect_of_spelling(const std::string_view dialect)
    -> std::optional<sourcemeta::core::SchemaBaseDialect> {
  const auto exact{sourcemeta::core::to_base_dialect(dialect)};
  if (exact.has_value()) {
    return exact;
  }

  const auto settled{sourcemeta::core::URI::try_canonicalize(dialect)};
  if (!settled.has_value()) {
    return std::nullopt;
  }

  if (settled.value() != dialect) {
    const auto result{sourcemeta::core::to_base_dialect(settled.value())};
    if (result.has_value()) {
      return result;
    }
  }

  return sourcemeta::core::to_base_dialect(settled.value() + "#");
}

static auto resolve_settled(const sourcemeta::core::SchemaResolver &resolver,
                            const std::string_view identifier)
    -> sourcemeta::core::SchemaResolverResult;

// Walk the chain that one candidate starts, preferring at every link the
// meta-schema the document embeds over the one the resolver knows about. The
// candidate stands only if the chain terminates at an official base dialect
// and every embedded link along it declares its identifier, and sits in a
// container, in a way that is valid for that base dialect. A chain that can
// never terminate raises, as a candidate that leads nowhere is a different
// answer from one that simply does not match
static auto embedded_metaschema_chain_accepts(
    const sourcemeta::core::JSON &schema,
    const sourcemeta::core::EmbeddedMetaschemaLink &candidate,
    const sourcemeta::core::SchemaKeyword keyword,
    const sourcemeta::core::SchemaResolver &resolver) -> bool {
  // A name that is itself an official base dialect settles the chain where it
  // stands, whichever spelling names it, so the copy a document carries of
  // that schema is the meta-schema for the name rather than a link to walk
  // through, and however that copy chains onwards is beside the point
  const auto starting_terminal{base_dialect_of_spelling(candidate.identifier)};
  if (starting_terminal.has_value()) {
    return sourcemeta::core::embedded_metaschema_link_valid(
        *candidate.schema, candidate.identifier, candidate.container,
        starting_terminal.value(), schema);
  }

  std::unordered_set<std::string_view> visited;
  std::vector<sourcemeta::core::EmbeddedMetaschemaLink> links{candidate};
  // Chain links that the resolver knows about are returned by value, so we
  // keep them alive while we walk the chain, in a container that never
  // relocates its elements, as we hold views into them
  std::deque<sourcemeta::core::JSON> resolved;
  const auto *current{candidate.schema};
  std::string_view current_identifier{candidate.identifier};

  while (visited.size() < BASE_DIALECT_CHAIN_LIMIT) {
    // The meta-schema is present, but its chain can never terminate at an
    // official base dialect, just like a self-descriptive or cyclic
    // meta-schema that the resolver knows about
    if (!visited.emplace(current_identifier).second || !current->is_object()) {
      throw sourcemeta::core::SchemaUnknownBaseDialectError();
    }

    const auto *metaschema_dialect{current->try_at(
        std::string_view{"$schema"}, sourcemeta::core::JSONSCHEMA_HASH_SCHEMA)};
    if ((metaschema_dialect == nullptr) || !metaschema_dialect->is_string()) {
      throw sourcemeta::core::SchemaUnknownBaseDialectError();
    }

    const auto &dialect_uri{metaschema_dialect->to_string()};
    const auto terminal{base_dialect_of_spelling(dialect_uri)};
    if (terminal.has_value()) {
      for (const auto &link : links) {
        if (!sourcemeta::core::embedded_metaschema_link_valid(
                *link.schema, link.identifier, link.container, terminal.value(),
                schema)) {
          return false;
        }
      }

      return true;
    }

    if (sourcemeta::core::URI::is_uri(dialect_uri)) {
      const auto next{sourcemeta::core::embedded_metaschema_candidates(
          schema, dialect_uri, keyword)};
      if (!next.empty()) {
        links.push_back(next.front());
        current = links.back().schema;
        current_identifier = dialect_uri;
        continue;
      }
    }

    auto remote{resolver(dialect_uri)};
    if (!remote.has_value()) {
      remote = resolve_settled(resolver, dialect_uri);
    }

    if (!remote.has_value()) {
      return false;
    }

    resolved.push_back(std::move(remote).value());
    current = &resolved.back();
    current_identifier = dialect_uri;
  }

  // A chain that goes deeper than any document means is refused, as the
  // resolver can answer every link with a fresh one and so keep this walk
  // going for ever
  throw sourcemeta::core::SchemaUnknownBaseDialectError();
}

// A meta-schema that the document embeds takes precedence over what the
// resolver knows about, at every link of the chain, as the document pins the
// exact meta-schemas it is described by. Across every official base dialect,
// the only containers that can hold embedded resources are `$defs` and
// `definitions`, which no custom dialect can redefine away
auto sourcemeta::core::metaschema_try_embedded(
    const sourcemeta::core::JSON &schema, const std::string_view identifier,
    const SchemaResolver &resolver) -> const sourcemeta::core::JSON * {
  // Relative or invalid meta-schema references are not acceptable
  // according to the JSON Schema specifications
  if (!sourcemeta::core::URI::is_uri(identifier)) {
    return nullptr;
  }

  // A document may spell identifiers with a keyword the dialect in force does
  // not read, and such a resource is never a link that validation accepts. So
  // the search runs once per keyword, and within a pass every lookup uses that
  // one keyword, which keeps a resource spelled the other way from hiding the
  // one that would have been accepted. A candidate the chain or the validation
  // rejects does not end a pass either, as another entry may still answer
  bool unknown_base_dialect{false};
  for (const auto keyword : sourcemeta::core::EMBEDDED_METASCHEMA_KEYWORDS) {
    for (const auto &candidate :
         sourcemeta::core::embedded_metaschema_candidates(schema, identifier,
                                                          keyword)) {
      try {
        if (embedded_metaschema_chain_accepts(schema, candidate, keyword,
                                              resolver)) {
          return candidate.schema;
        }
      } catch (const sourcemeta::core::SchemaUnknownBaseDialectError &) {
        // This candidate leads nowhere, but another entry may still answer to
        // the identifier. The error is only the answer if none of them do
        unknown_base_dialect = true;
      }
    }
  }

  if (unknown_base_dialect) {
    throw sourcemeta::core::SchemaUnknownBaseDialectError();
  }

  return nullptr;
}

// A resolver that answers to one spelling of a URI answers for the document
// that spells it another way
static auto resolve_settled(const sourcemeta::core::SchemaResolver &resolver,
                            const std::string_view identifier)
    -> sourcemeta::core::SchemaResolverResult {
  const auto settled{sourcemeta::core::URI::try_canonicalize(identifier)};
  if (!settled.has_value() || settled.value() == identifier) {
    return std::nullopt;
  }

  return resolver(settled.value());
}

static auto
base_dialect_with_visited(const sourcemeta::core::JSON &schema,
                          const sourcemeta::core::SchemaResolver &resolver,
                          std::string_view default_dialect,
                          std::unordered_set<std::string_view> &visited,
                          const bool allow_dialect_override,
                          const sourcemeta::core::JSON &document)
    -> std::optional<sourcemeta::core::SchemaBaseDialect> {
  assert((schema.is_object() || schema.is_boolean()));
  const std::string_view effective_dialect{sourcemeta::core::dialect(
      schema, default_dialect, allow_dialect_override)};

  // There is no metaschema information whatsoever
  // Nothing we can do at this point
  if (effective_dialect.empty()) {
    return std::nullopt;
  }

  // Check for known base dialects, under whichever spelling names one
  const auto result{base_dialect_of_spelling(effective_dialect)};
  if (result.has_value()) {
    return result;
  }

  // Detect cycles in the metaschema chain, and refuse one that goes deeper
  // than any document means, which no allowance a caller sets can reach
  if (visited.size() >= BASE_DIALECT_CHAIN_LIMIT ||
      !visited.emplace(effective_dialect).second) {
    throw sourcemeta::core::SchemaUnknownBaseDialectError();
  }

  // A meta-schema that is embedded in the original document itself takes
  // precedence over what the resolver knows about, as the document pins
  // the exact meta-schema it is described by
  const auto *embedded{sourcemeta::core::metaschema_try_embedded(
      document, effective_dialect, resolver)};
  if (embedded != nullptr) {
    const std::string_view embedded_dialect{sourcemeta::core::dialect(
        *embedded, effective_dialect, allow_dialect_override)};
    if (embedded_dialect == effective_dialect) {
      throw sourcemeta::core::SchemaUnknownBaseDialectError();
    }

    return base_dialect_with_visited(*embedded, resolver, effective_dialect,
                                     visited, allow_dialect_override, document);
  }

  // Otherwise, traverse the metaschema hierarchy up
  auto metaschema{resolver(effective_dialect)};
  if (!metaschema.has_value()) {
    metaschema = resolve_settled(resolver, effective_dialect);
  }

  if (!metaschema.has_value()) {
    sourcemeta::core::URI effective_dialect_uri;
    try {
      effective_dialect_uri = sourcemeta::core::URI{effective_dialect};
    } catch (const sourcemeta::core::URIParseError &) {
      throw sourcemeta::core::SchemaKeywordError(
          "The dialect is not a valid URI", "$schema", effective_dialect);
    }

    // Relative meta-schema references are invalid according to the
    // JSON Schema specifications. They must be absolute ones
    if (effective_dialect_uri.is_relative()) {
      throw sourcemeta::core::SchemaRelativeMetaschemaResolutionError(
          effective_dialect);
    }
    throw sourcemeta::core::SchemaResolutionError(
        "Could not resolve the metaschema of the schema", effective_dialect);
  }

  // An answer has to be a schema before it can say which dialect it is written
  // against, so one that is neither an object nor a boolean leaves the base
  // dialect as undeterminable as no answer at all
  if (!metaschema.value().is_object() && !metaschema.value().is_boolean()) {
    throw sourcemeta::core::SchemaUnknownBaseDialectError();
  }

  // If the metaschema declares the same dialect (self-descriptive), and it's
  // not an official dialect, we cannot determine the base dialect
  const std::string_view metaschema_dialect{sourcemeta::core::dialect(
      metaschema.value(), effective_dialect, allow_dialect_override)};
  if (metaschema_dialect == effective_dialect) {
    throw sourcemeta::core::SchemaUnknownBaseDialectError();
  }

  return base_dialect_with_visited(metaschema.value(), resolver,
                                   effective_dialect, visited,
                                   allow_dialect_override, document);
}

auto sourcemeta::core::base_dialect(
    const sourcemeta::core::JSON &schema,
    const sourcemeta::core::SchemaResolver &resolver,
    std::string_view default_dialect, const bool allow_dialect_override)
    -> std::optional<SchemaBaseDialect> {
  std::unordered_set<std::string_view> visited;
  return base_dialect_with_visited(schema, resolver, default_dialect, visited,
                                   allow_dialect_override, schema);
}

namespace {

using namespace std::string_view_literals;

auto core_vocabulary_known(
    const sourcemeta::core::SchemaBaseDialect base_dialect)
    -> sourcemeta::core::SchemaVocabularies::Known {
  using sourcemeta::core::SchemaBaseDialect;
  using sourcemeta::core::SchemaVocabularies;
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_2020_12:
    case SchemaBaseDialect::JSON_SCHEMA_2020_12_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE;
    SOURCEMETA_CORE_JSONSCHEMA_CORE_OF_2019_09:
      return SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE;
      // Only the dialects that carry vocabularies reach here, which Clang
      // settles on its own once the arm above stands for whatever else arrives
#if !defined(__clang__)
    default:
      std::unreachable();
#endif
  }
}

// The exhaustive list of official dialects in the pre-vocabulary world. A
// hyper-schema dialect is deliberately absent, as it names its own base dialect
// and is answered through that instead
auto pre_vocabulary_dialect_to_known(const std::string_view dialect)
    -> std::optional<sourcemeta::core::SchemaVocabularies::Known> {
  using sourcemeta::core::SchemaVocabularies;
  if (dialect == "http://json-schema.org/draft-07/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7;
  }
  if (dialect == "http://json-schema.org/draft-06/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6;
  }
  if (dialect == "http://json-schema.org/draft-04/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4;
  }
  if (dialect == "http://json-schema.org/draft-03/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3;
  }
  if (dialect == "http://json-schema.org/draft-02/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_2;
  }
  if (dialect == "http://json-schema.org/draft-01/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_1;
  }
  if (dialect == "http://json-schema.org/draft-00/schema#") {
    return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_0;
  }

  // The OpenAPI v3.0 Schema Object describes itself through a Draft 4
  // meta-schema, so it lands on a base dialect that predates vocabularies and
  // has no way of declaring one. Its keyword set is neither a subset nor a
  // superset of Draft 4, so it stands on its own rather than extending it
  if (dialect == "tag:spec.openapis.org,2024-10-18:oas/3.0/dialect" ||
      dialect == "tag:spec.openapis.org,2021-09-28:oas/3.0/dialect") {
    return SchemaVocabularies::Known::OPENAPI_3_0_BASE;
  }

  return std::nullopt;
}

auto base_dialect_to_known(const sourcemeta::core::SchemaBaseDialect dialect)
    -> sourcemeta::core::SchemaVocabularies::Known {
  using sourcemeta::core::SchemaBaseDialect;
  using sourcemeta::core::SchemaVocabularies;
  switch (dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7_HYPER;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6_HYPER;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_4_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4_HYPER;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_2_HYPER;
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_1_HYPER;
    SOURCEMETA_CORE_JSONSCHEMA_LAST_PRE_VOCABULARY:
      return SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_0_HYPER;
      // Only the dialects that predate vocabularies reach here, which Clang
      // settles on its own once the arm above stands for whatever else arrives
#if !defined(__clang__)
    default:
      std::unreachable();
#endif
  }
}

auto is_pre_vocabulary_base_dialect(
    const sourcemeta::core::SchemaBaseDialect base_dialect) -> bool {
  using sourcemeta::core::SchemaBaseDialect;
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

auto parse_vocabularies(
    const sourcemeta::core::JSON &schema,
    [[maybe_unused]] const sourcemeta::core::SchemaBaseDialect base_dialect,
    const std::string_view dialect)
    -> std::optional<sourcemeta::core::SchemaVocabularies> {
  // Only a base dialect that carries vocabularies of its own reaches here, as
  // the caller answers for every other one before asking, and what carries
  // them is a schema that reads as an object, as a boolean one names the
  // dialect it was handed and so settles no base dialect at all
  assert(base_dialect ==
             sourcemeta::core::SchemaBaseDialect::JSON_SCHEMA_2020_12 ||
         base_dialect ==
             sourcemeta::core::SchemaBaseDialect::JSON_SCHEMA_2020_12_HYPER ||
         base_dialect ==
             sourcemeta::core::SchemaBaseDialect::JSON_SCHEMA_2019_09 ||
         base_dialect ==
             sourcemeta::core::SchemaBaseDialect::JSON_SCHEMA_2019_09_HYPER);
  assert(schema.is_object());

  const auto *vocabulary_entry{schema.try_at(
      "$vocabulary"sv, sourcemeta::core::JSONSCHEMA_HASH_VOCABULARY)};
  if (vocabulary_entry == nullptr) {
    return std::nullopt;
  }

  // Section 8.1.2 requires the value to be an object whose property values
  // are booleans. A metaschema that breaks either is malformed, and reading it
  // as declaring nothing would quietly hand the caller a core-only answer for
  // a document that never said so
  if (!vocabulary_entry->is_object()) {
    throw sourcemeta::core::SchemaVocabularyError(
        "The vocabularies of a metaschema must be an object", dialect);
  }

  sourcemeta::core::SchemaVocabularies result;
  for (const auto &entry : vocabulary_entry->as_object()) {
    if (!entry.second.is_boolean()) {
      throw sourcemeta::core::SchemaVocabularyError(
          "Every vocabulary of a metaschema must be declared with a boolean",
          dialect);
    }

    result.insert(entry.first, entry.second.to_boolean());
  }

  return result;
}
} // namespace

auto sourcemeta::core::vocabularies(const SchemaResolver &resolver,
                                    const SchemaBaseDialect base_dialect,
                                    std::string_view dialect)
    -> sourcemeta::core::SchemaVocabularies {
  const auto base_dialect_string{base_dialect_uri(base_dialect)};
  // As a performance optimization shortcut
  if (base_dialect_string == dialect ||
      to_base_dialect(dialect) == base_dialect) {
    if (base_dialect == SchemaBaseDialect::JSON_SCHEMA_2020_12) {
      return SchemaVocabularies{
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_UNEVALUATED, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_META_DATA, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_FORMAT_ANNOTATION,
           true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CONTENT, true}};
    }
    if (base_dialect == SchemaBaseDialect::JSON_SCHEMA_2019_09) {
      return SchemaVocabularies{
          {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_META_DATA, true},
          {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_FORMAT, false},
          {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CONTENT, true}};
    }
  }

  /*
   * (1) If the dialect is pre-vocabularies, then the
   * dialect itself is conceptually the only vocabulary
   */

  const auto known{pre_vocabulary_dialect_to_known(dialect)};
  if (known.has_value()) {
    return SchemaVocabularies{{known.value(), true}};
  }

  /*
   * (2) If the base dialect is pre-vocabularies, then the
   * base dialect itself is conceptually the only vocabulary
   */

  if (is_pre_vocabulary_base_dialect(base_dialect)) {
    return SchemaVocabularies{{base_dialect_to_known(base_dialect), true}};
  }

  /*
   * (3) If the dialect is vocabulary aware, then fetch such dialect
   */

  auto maybe_schema_dialect{resolver(dialect)};
  if (!maybe_schema_dialect.has_value()) {
    maybe_schema_dialect = resolve_settled(resolver, dialect);
  }

  if (!maybe_schema_dialect.has_value()) {
    throw sourcemeta::core::SchemaResolutionError(
        "Could not resolve the metaschema of the schema", dialect);
  }
  const sourcemeta::core::JSON &schema_dialect{maybe_schema_dialect.value()};

  /*
   * (4) Retrieve the vocabularies explicitly or implicitly declared by the
   * dialect
   */

  const auto core{core_vocabulary_known(base_dialect)};
  const auto declared{
      parse_vocabularies(schema_dialect, base_dialect, dialect)};

  // A metaschema that declares nothing gets the core vocabulary and no more.
  // Section 8 of both 2019-09, draft-handrews-json-schema-02, and 2020-12,
  // draft-bhutton-json-schema-01, requires that much of one: "Meta-schemas
  // that do not use "$vocabulary" MUST be considered to require the Core
  // vocabulary as if its URI were present with a value of true". Each of the
  // other vocabularies asks for the same treatment in its own section, though
  // only as a SHOULD, and section 8.1.2.1 would have an implementation built
  // for a purpose assume every vocabulary relevant to it. Neither applies
  // here. That allowance is for a metaschema that is "not recognized, or is
  // missing", and one that answers is neither, so what it declares is taken
  // as what it means rather than filled out on its behalf. Reading keywords
  // into a document against a metaschema that never claimed them is the
  // greater risk
  //
  // Declaring none of them is a different matter from declaring nothing, so
  // the two are told apart here rather than being folded together. Section 8
  // leaves the first undefined and asks for an error, which the checks below
  // raise once this stops standing in for it
  auto result{declared.has_value() ? declared.value()
                                   : SchemaVocabularies{{core, true}}};

  // The specification recommends these checks
  if (!result.contains(core)) {
    throw sourcemeta::core::SchemaError(
        "The core vocabulary must always be present");
  }

  // The check above settled that the core vocabulary is there, which is what
  // leaves it a standing of its own to read
  const auto core_status{result.get(core)};
  assert(core_status.has_value());
  if (!core_status.value()) {
    throw sourcemeta::core::SchemaError(
        "The core vocabulary must always be required");
  }

  return result;
}

#undef SOURCEMETA_CORE_JSONSCHEMA_LAST_BASE_DIALECT
#undef SOURCEMETA_CORE_JSONSCHEMA_CORE_OF_2019_09
#undef SOURCEMETA_CORE_JSONSCHEMA_LAST_PRE_VOCABULARY
