#include <sourcemeta/core/jsonschema.h>

#include "hasher.h"
#include "helpers.h"
#include "iterator.h"

#include <algorithm>     // std::ranges::all_of, std::ranges::any_of,
                         // std::ranges::contains, std::ranges::find,
                         // std::ranges::sort
#include <cassert>       // assert
#include <cstdint>       // std::uint64_t, std::uint8_t
#include <deque>         // std::deque
#include <functional>    // std::hash, std::less, std::reference_wrapper,
                         // std::cref
#include <map>           // std::map
#include <memory>        // std::make_unique, std::unique_ptr
#include <optional>      // std::optional, std::nullopt, std::make_optional
#include <set>           // std::set
#include <sstream>       // std::ostringstream
#include <tuple>         // std::tuple
#include <unordered_map> // std::unordered_map
#include <unordered_set> // std::unordered_set
#include <utility>       // std::pair, std::move, std::unreachable,
                         // std::make_pair
#include <vector>        // std::vector

enum class AnchorType : std::uint8_t { Static, Dynamic, All };

// Static keyword strings for reference pointers
// NOLINTBEGIN(cert-err58-cpp,bugprone-throwing-static-initialization)
static const std::string KEYWORD_SCHEMA{"$schema"};
static const std::string KEYWORD_REF{"$ref"};
static const std::string KEYWORD_RECURSIVE_REF{"$recursiveRef"};
static const std::string KEYWORD_DYNAMIC_REF{"$dynamicRef"};

// NOLINTEND(cert-err58-cpp,bugprone-throwing-static-initialization)

namespace {

using namespace std::string_view_literals;

constexpr auto HASH_LOCATIONS{
    sourcemeta::core::JSON::Object::hash("locations"sv)};
constexpr auto HASH_STATIC{sourcemeta::core::JSON::Object::hash("static"sv)};
constexpr auto HASH_DYNAMIC{sourcemeta::core::JSON::Object::hash("dynamic"sv)};
constexpr auto HASH_REFERENCES{
    sourcemeta::core::JSON::Object::hash("references"sv)};
} // namespace

// A switch that names every enumerator and carries no default of its own
// still holds an arm for the value outside the enumeration that never
// arrives, which Clang counts as one that nothing took. Writing the last arm
// of each switch below as the default there takes that arm away, while the
// compilers reading a case label keep being the ones that catch an enumerator
// added later. The directives stay out of the functions because one inside a
// body reads as a line that never ran
#if defined(__clang__)
#define SOURCEMETA_CORE_JSONSCHEMA_LOCATION_SUBSCHEMA default
#define SOURCEMETA_CORE_JSONSCHEMA_MODE_POINTERS default
#define SOURCEMETA_CORE_JSONSCHEMA_REFERENCE_DYNAMIC default
#else
#define SOURCEMETA_CORE_JSONSCHEMA_LOCATION_SUBSCHEMA                          \
  case SchemaFrame::LocationType::Subschema
#define SOURCEMETA_CORE_JSONSCHEMA_MODE_POINTERS                               \
  case SchemaFrame::Mode::Pointers
#define SOURCEMETA_CORE_JSONSCHEMA_REFERENCE_DYNAMIC                           \
  case SchemaReferenceType::Dynamic
#endif

namespace {

auto is_valid_anchor_2020_12(const std::string_view name) -> bool {
  if (name.empty()) {
    return false;
  }

  const auto first{name.front()};
  if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') ||
        first == '_')) {
    return false;
  }

  for (std::size_t index{1}; index < name.size(); ++index) {
    const auto character{name[index]};
    if (!((character >= 'A' && character <= 'Z') ||
          (character >= 'a' && character <= 'z') ||
          (character >= '0' && character <= '9') || character == '-' ||
          character == '_' || character == '.')) {
      return false;
    }
  }

  return true;
}

auto is_valid_anchor(const std::string_view name) -> bool {
  if (name.empty()) {
    return false;
  }

  const auto first{name.front()};
  if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z'))) {
    return false;
  }

  for (std::size_t index{1}; index < name.size(); ++index) {
    const auto character{name[index]};
    if (!((character >= 'A' && character <= 'Z') ||
          (character >= 'a' && character <= 'z') ||
          (character >= '0' && character <= '9') || character == '-' ||
          character == '_' || character == '.' || character == ':')) {
      return false;
    }
  }

  return true;
}

auto find_anchors(const sourcemeta::core::JSON &schema,
                  const sourcemeta::core::SchemaVocabularies &vocabularies)
    -> std::vector<std::pair<std::string_view, AnchorType>> {
  std::vector<std::pair<std::string_view, AnchorType>> result;

  // 2020-12
  if (schema.is_object() &&
      vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                JSON_SCHEMA_2020_12_CORE)) {
    const auto *dynamic_anchor{schema.try_at(
        "$dynamicAnchor"sv, sourcemeta::core::JSONSCHEMA_HASH_DYNAMIC_ANCHOR)};
    if ((dynamic_anchor != nullptr) && dynamic_anchor->is_string()) {
      const std::string_view dynamic_anchor_view{dynamic_anchor->to_string()};
      if (!is_valid_anchor_2020_12(dynamic_anchor_view)) {
        throw sourcemeta::core::SchemaKeywordError(
            "Invalid dynamic anchor value", "$dynamicAnchor",
            dynamic_anchor_view);
      }

      result.emplace_back(dynamic_anchor_view, AnchorType::Dynamic);
    }

    const auto *anchor_2020{
        schema.try_at("$anchor"sv, sourcemeta::core::JSONSCHEMA_HASH_ANCHOR)};
    if ((anchor_2020 != nullptr) && anchor_2020->is_string()) {
      const std::string_view anchor_view{anchor_2020->to_string()};
      if (!is_valid_anchor_2020_12(anchor_view)) {
        throw sourcemeta::core::SchemaKeywordError("Invalid anchor value",
                                                   "$anchor", anchor_view);
      }

      bool found = false;
      for (auto &entry : result) {
        if (entry.first == anchor_view) {
          entry.second = AnchorType::All;
          found = true;
          break;
        }
      }
      if (!found) {
        result.emplace_back(anchor_view, AnchorType::Static);
      }
    }
  }

  // 2019-09
  if (schema.is_object() &&
      vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                JSON_SCHEMA_2019_09_CORE)) {
    const auto *recursive_anchor{
        schema.try_at("$recursiveAnchor"sv,
                      sourcemeta::core::JSONSCHEMA_HASH_RECURSIVE_ANCHOR)};
    if (recursive_anchor != nullptr) {
      if (recursive_anchor->is_boolean()) {
        if (recursive_anchor->to_boolean()) {
          // We store a 2019-09 recursive anchor as an empty anchor
          result.emplace_back(std::string_view{}, AnchorType::Dynamic);
        }
      } else {
        std::ostringstream value;
        sourcemeta::core::stringify(*recursive_anchor, value);
        throw sourcemeta::core::SchemaKeywordError(
            "Invalid recursive anchor value", "$recursiveAnchor", value.str());
      }
    }

    const auto *anchor_2019{
        schema.try_at("$anchor"sv, sourcemeta::core::JSONSCHEMA_HASH_ANCHOR)};
    if ((anchor_2019 != nullptr) && anchor_2019->is_string()) {
      const std::string_view anchor_view{anchor_2019->to_string()};
      if (!is_valid_anchor(anchor_view)) {
        throw sourcemeta::core::SchemaKeywordError("Invalid anchor value",
                                                   "$anchor", anchor_view);
      }

      // A plain anchor names a fragment and nothing more. Section 8.2.3 gives
      // it no dynamic behaviour, which Section 8.2.4.2.2 reserves for the
      // recursive one, and Section 8.2.3.2 of the later revision makes a
      // reference to a fragment that no dynamic anchor created behave as a
      // plain one. A dialect declaring this core alongside a later one has
      // already recorded the same name from the later vocabulary, so finding
      // it again only means it is already known, never that it also acts as an
      // extension point
      bool found = false;
      for (const auto &entry : result) {
        if (entry.first == anchor_view) {
          found = true;
          break;
        }
      }
      if (!found) {
        result.emplace_back(anchor_view, AnchorType::Static);
      }
    }
  }

  // Draft 7 and 6
  // Old `$id` anchor form, which the hyper-schema dialect of each draft spells
  // the same way, as it is that draft plus the links vocabulary
  if (schema.is_object() &&
      (vocabularies.contains(
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7) ||
       vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                 JSON_SCHEMA_DRAFT_7_HYPER) ||
       vocabularies.contains(
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6) ||
       vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                 JSON_SCHEMA_DRAFT_6_HYPER))) {
    const auto *id_value{
        schema.try_at("$id"sv, sourcemeta::core::JSONSCHEMA_HASH_ID)};
    if (id_value != nullptr) {
      assert(id_value->is_string());
      const std::string_view id_view{id_value->to_string()};
      // A bare "#" carries no anchor name, so we treat it as no anchor at
      // all.
      if (id_view.starts_with('#') && id_view.size() > 1) {
        const std::string_view anchor_view{id_view.substr(1)};
        // Per Draft 7 / 6 spec, the plain-name fragment in `$id` must
        // begin with a letter `[A-Za-z]` followed by any number of
        // letters, digits, hyphens, underscores, colons, or periods.
        if (!is_valid_anchor(anchor_view)) {
          throw sourcemeta::core::SchemaKeywordError("Invalid anchor value",
                                                     "$id", id_view);
        }

        result.emplace_back(anchor_view, AnchorType::Static);
      }
    }
  }

  // Draft 4 and 3
  // Old `id` anchor form
  if (schema.is_object() &&
      (vocabularies.contains(
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4) ||
       vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                 JSON_SCHEMA_DRAFT_4_HYPER) ||
       vocabularies.contains(
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3) ||
       vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                 JSON_SCHEMA_DRAFT_3_HYPER))) {
    const auto *id_value{
        schema.try_at("id"sv, sourcemeta::core::JSONSCHEMA_HASH_LEGACY_ID)};
    if (id_value != nullptr) {
      assert(id_value->is_string());
      const std::string_view id_view{id_value->to_string()};
      // A bare "#" carries no anchor name, so we treat it as no anchor at
      // all.
      if (id_view.starts_with('#') && id_view.size() > 1) {
        // Draft 4 and 3 impose no plain-name pattern on the fragment, but the
        // value must still be a valid URI reference per RFC 3986
        if (!sourcemeta::core::URI::is_uri_reference(id_view)) {
          throw sourcemeta::core::SchemaKeywordError(
              "The identifier is not a valid URI", "id", id_view);
        }

        result.emplace_back(id_view.substr(1), AnchorType::Static);
      }
    }
  }

  return result;
}

template <typename StringType, typename MapType>
auto find_nearest_bases_ref(const MapType &bases,
                            const sourcemeta::core::WeakPointer &pointer)
    -> std::optional<
        std::pair<std::reference_wrapper<const std::vector<StringType>>,
                  sourcemeta::core::WeakPointer>> {
  auto current_pointer{pointer};
  auto match{bases.find(current_pointer)};
  // The walk looks at the pointer itself and then at each of its ancestors, up
  // to the empty one, which has no ancestor of its own to step onto
  while (match == bases.cend() && !current_pointer.empty()) {
    current_pointer = current_pointer.initial();
    match = bases.find(current_pointer);
  }

  if (match != bases.cend()) {
    return std::make_pair(std::cref(match->second), current_pointer);
  }

  return std::nullopt;
}

template <typename StringType, typename MapType>
auto find_nearest_bases(const MapType &bases,
                        const sourcemeta::core::WeakPointer &pointer,
                        const std::optional<std::string_view> &default_base)
    -> std::pair<std::vector<StringType>, sourcemeta::core::WeakPointer> {
  const auto result{find_nearest_bases_ref<StringType>(bases, pointer)};
  if (result.has_value()) {
    return {result->first.get(), result->second};
  }

  if (default_base.has_value()) {
    return {{StringType{default_base.value()}},
            sourcemeta::core::EMPTY_WEAK_POINTER};
  }

  return {{}, sourcemeta::core::EMPTY_WEAK_POINTER};
}

struct DialectAtPointer {
  std::vector<std::string_view> dialects;
  sourcemeta::core::SchemaBaseDialect base_dialect;
};

struct CombinedWalkResult {
  std::optional<std::pair<std::reference_wrapper<const DialectAtPointer>,
                          sourcemeta::core::WeakPointer>>
      dialect_match;
  std::vector<std::pair<std::string_view, sourcemeta::core::WeakPointer>>
      every_base;
};

// What one stop of the walk below contributes, which is the dialect where none
// has been settled yet, and every base the stop carries
template <typename DialectMapType, typename BaseMapType>
auto take_dialect_and_bases_at(const DialectMapType &base_dialects,
                               const BaseMapType &base_uris,
                               const sourcemeta::core::WeakPointer &pointer,
                               CombinedWalkResult &result) -> void {
  if (!result.dialect_match.has_value()) {
    const auto dialect_it{base_dialects.find(pointer)};
    if (dialect_it != base_dialects.cend()) {
      result.dialect_match =
          std::make_pair(std::cref(dialect_it->second), pointer);
    }
  }

  const auto base_it{base_uris.find(pointer)};
  if (base_it != base_uris.cend()) {
    for (const auto &base : base_it->second) {
      result.every_base.emplace_back(std::string_view{base}, pointer);
    }
  }
}

template <typename DialectMapType, typename BaseMapType>
auto find_dialect_and_all_bases(const DialectMapType &base_dialects,
                                const BaseMapType &base_uris,
                                const sourcemeta::core::WeakPointer &pointer)
    -> CombinedWalkResult {
  CombinedWalkResult result;

  auto current_pointer{pointer};
  take_dialect_and_bases_at(base_dialects, base_uris, current_pointer, result);
  // The walk takes in the pointer itself and then each of its ancestors, up to
  // the empty one, which has no ancestor of its own to step onto
  while (!current_pointer.empty()) {
    current_pointer = current_pointer.initial();
    take_dialect_and_bases_at(base_dialects, base_uris, current_pointer,
                              result);
  }

  if (result.every_base.empty() ||
      result.every_base.back().second != sourcemeta::core::EMPTY_WEAK_POINTER) {
    result.every_base.emplace_back(std::string_view{},
                                   sourcemeta::core::EMPTY_WEAK_POINTER);
  }

  return result;
}

auto supports_id_anchors(const sourcemeta::core::SchemaBaseDialect base_dialect)
    -> bool {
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
      return true;
    default:
      return false;
  }
}

// Draft 6 introduced a plain name syntax for the fragment that an identifier
// may consist of. Draft 4 and 3 impose no pattern on it
auto requires_plain_name_anchors(
    const sourcemeta::core::SchemaBaseDialect base_dialect) -> bool {
  using sourcemeta::core::SchemaBaseDialect;
  switch (base_dialect) {
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_7_HYPER:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
    case SchemaBaseDialect::JSON_SCHEMA_DRAFT_6_HYPER:
      return true;
    default:
      return false;
  }
}

// Generic URI normalisation only decodes unreserved characters (see RFC 3986,
// section 6.2.2.2), so a reference destination may still spell its JSON
// Pointer fragment with percent-encoded octets. Re-serialise such fragments
// from their parsed form so that reference destinations match the URIs that
// locations are framed under
auto canonicalize_pointer_fragment(sourcemeta::core::URI &uri) -> void {
  const auto fragment{uri.fragment()};
  if (!fragment.has_value() || !fragment.value().contains('%')) {
    return;
  }

  const auto destination{sourcemeta::core::fragment_to_pointer(uri)};
  if (destination.has_value()) {
    // Stringifying a pointer gives back its literal text, so the fragment has
    // to be re-encoded rather than taken as already encoded. Otherwise a token
    // that reads as an escape, like `a%20b`, would be handed over untouched and
    // collide with the location framed for the token it decodes to
    uri.unescaped_fragment(sourcemeta::core::to_string(destination.value()));
  }
}

// A static location and a dynamic one of the same spelling are two places, so
// a URI that names either is looked for under both
template <typename Locations>
auto locate(const Locations &locations,
            const sourcemeta::core::JSON::String &uri)
    -> std::optional<
        std::reference_wrapper<const sourcemeta::core::SchemaFrame::Location>> {
  const auto static_result{
      locations.find({sourcemeta::core::SchemaReferenceType::Static, uri})};
  if (static_result != locations.cend()) {
    return static_result->second;
  }

  // Every dynamic location answers to a URI that a static one answers to as
  // well. A dynamic anchor declares a static anchor of the same name, which
  // the vocabulary that reads the keyword at all is what puts there, and a
  // recursive anchor names the resource it sits in, which is a location in its
  // own right. Nothing takes a location back out, so the lookup above is the
  // one that finds either of them
  assert(locations.find({sourcemeta::core::SchemaReferenceType::Dynamic,
                         uri}) == locations.cend());
  return std::nullopt;
}

// The spelling that every location is framed under and that every reference
// destination is held to, which is what makes a URI that comes from anywhere
// else comparable to either of them. RFC 3986 Section 6.2.2.2 leaves a
// percent-encoded reserved character where it stands, and RFC 6901 Section 6
// only asks for the characters a fragment disallows to be encoded, so one
// pointer has more than one spelling to begin with
auto canonicalize_reference(const sourcemeta::core::JSON::String &uri)
    -> std::optional<sourcemeta::core::JSON::String> {
  try {
    sourcemeta::core::URI result{uri};
    result.canonicalize();
    canonicalize_pointer_fragment(result);
    return result.recompose();
  } catch (const sourcemeta::core::URIParseError &) {
    return std::nullopt;
  }
}

// A lookup that came up empty is only worth repeating under a spelling it has
// not tried yet
auto other_spelling(const sourcemeta::core::JSON::String &uri)
    -> std::optional<sourcemeta::core::JSON::String> {
  auto canonical{canonicalize_reference(uri)};
  if (!canonical.has_value() || canonical.value() == uri) {
    return std::nullopt;
  }

  return canonical;
}

auto set_base_and_fragment(sourcemeta::core::SchemaFrame::Reference &entry)
    -> void {
  const std::string_view destination_view{entry.destination};
  if (destination_view.empty()) {
    entry.base = std::string_view{};
    entry.fragment = std::nullopt;
    return;
  }

  const auto hash_position{destination_view.find('#')};
  if (hash_position != std::string::npos) {
    // Has a fragment
    if (hash_position == 0) {
      // Starts with #, so no base
      entry.base = std::string_view{};
    } else {
      entry.base = destination_view.substr(0, hash_position);
    }
    entry.fragment = destination_view.substr(hash_position + 1);
  } else {
    // No fragment
    entry.base = destination_view;
    entry.fragment = std::nullopt;
  }
}

// A dynamic reference seeks an anchor by name, which its fragment holds. A
// `$recursiveRef` names no anchor at all, as Section 8.2.4.2.2 of JSON Schema
// 2019-09 settles its target by looking for a `$recursiveAnchor` of true
// rather than for a name, so what it seeks is the empty name that such an
// anchor is recorded under. That is also what the URI of one reads back as,
// given that canonicalising it dropped the empty fragment
// See
// https://json-schema.org/draft/2019-09/draft-handrews-json-schema-02#rfc.section.8.2.4.2.2
auto reference_seeks_anchor(
    const sourcemeta::core::SchemaFrame::Reference &reference,
    const sourcemeta::core::JSON::String &anchor_uri) -> bool {
  return sourcemeta::core::URI{anchor_uri}.fragment().value_or("") ==
         reference.fragment.value_or("");
}

// A location reports its base as a view, so that view has to point at a
// string that outlives the frame. The key of the location that owns the base
// is the usual answer
template <typename Locations, typename Owned>
auto owned_base_view(const Locations &locations, Owned &owned,
                     const sourcemeta::core::JSON::String &default_base,
                     const std::string_view base) -> std::string_view {
  const auto match{
      locations.find({sourcemeta::core::SchemaReferenceType::Static,
                      sourcemeta::core::JSON::String{base}})};
  if (match != locations.cend()) {
    return match->first.second;
  }

  // The base that the caller stated is the one base that no location of the
  // frame has any reason to own, so a location that inherits it points at the
  // copy that the frame keeps
  if (base == default_base) {
    return default_base;
  }

  // What is left is a base that nothing holds yet. Storing the location that
  // is about to own it re-points this at its own key, but a second location
  // under the same base is stored without that happening, so the frame takes
  // a copy of its own rather than leave a view into what analysing it used
  return *owned.insert(sourcemeta::core::JSON::String{base}).first;
}

// RFC 3986 Section 5.1.4 takes the base of a document that declares none from
// the context it was retrieved from, and Section 5.2 resolves an identifier
// against whichever base is in force, so a default base makes a relative
// identifier absolute exactly as a surrounding identifier would
auto canonicalize_identifier(const std::string_view identifier,
                             const std::string_view base)
    -> sourcemeta::core::JSON::String {
  if (base.empty()) {
    return sourcemeta::core::URI::canonicalize(identifier);
  }

  return sourcemeta::core::URI{identifier}
      .resolve_from(sourcemeta::core::URI{base})
      .canonicalize()
      .recompose();
}

[[noreturn]]
auto throw_already_exists(const sourcemeta::core::JSON::String &uri) -> void {
  throw sourcemeta::core::SchemaFrameError("Schema identifier already exists",
                                           uri);
}

template <typename Locations>
auto store(Locations &frame, const std::uint64_t max_locations,
           const sourcemeta::core::SchemaReferenceType type,
           const sourcemeta::core::SchemaFrame::LocationType entry_type,
           sourcemeta::core::JSON::String uri, const std::string_view base,
           const sourcemeta::core::WeakPointer &pointer_from_root,
           const std::size_t relative_pointer_offset,
           const std::string_view dialect,
           const sourcemeta::core::SchemaBaseDialect base_dialect,
           const std::optional<sourcemeta::core::WeakPointer> &parent,
           const bool property_name, const bool orphan,
           const bool already_canonical = false) -> void {
  auto canonical{already_canonical ? std::move(uri)
                                   : sourcemeta::core::URI::canonicalize(uri)};
  auto [iterator, inserted] =
      frame.insert({{type, std::move(canonical)},
                    {.parent = parent,
                     .type = entry_type,
                     .base = base,
                     .pointer = pointer_from_root,
                     .relative_pointer = relative_pointer_offset,
                     .dialect = dialect,
                     .base_dialect = base_dialect,
                     .property_name = property_name,
                     .orphan = orphan}});
  if (!inserted) {
    // Every other kind of location is held up to what is already registered
    // before it gets here, which leaves an anchor as the one that finds out by
    // colliding
    assert(entry_type == sourcemeta::core::SchemaFrame::LocationType::Anchor);
    throw sourcemeta::core::SchemaAnchorCollisionError(
        iterator->first.second, sourcemeta::core::to_pointer(pointer_from_root),
        sourcemeta::core::to_pointer(iterator->second.pointer));
  }

  // Charging for a location that got registered rather than for an attempt to
  // register one keeps this limit and what the frame reports holding in the
  // same units. It also settles what an insertion that both collides and runs
  // past the limit reports, as a schema that is invalid on its own terms is
  // worth saying so about. A limit that runs out before framing ever reaches
  // the collision still reports the limit
  if (frame.size() > max_locations) {
    throw sourcemeta::core::SchemaFrameLimitError(max_locations);
  }

  // Every insertion that did not take has thrown by now
  assert(inserted);
  if (iterator->first.second == base) {
    iterator->second.base = iterator->first.second;
  }
}

// Check misunderstood struct to be a function
// NOLINTNEXTLINE(bugprone-exception-escape)
struct InternalEntry {
  sourcemeta::core::SubschemaEntry common;
  std::optional<sourcemeta::core::JSON::String> id;
};

// Check misunderstood struct to be a function
// NOLINTNEXTLINE(bugprone-exception-escape)
struct CacheSubschema {
  bool orphan{};
  bool property_name{};
  std::optional<sourcemeta::core::WeakPointer> parent{};
};

// The location pointers that references resolve to, computed once so that
// serialising every location does not re-scan the entire reference list
template <typename References, typename Locations>
auto reference_destinations(const References &references,
                            const Locations &locations)
    -> std::vector<sourcemeta::core::WeakPointer> {
  std::vector<sourcemeta::core::WeakPointer> result;
  for (const auto &reference : references) {
    if (reference.first.first ==
        sourcemeta::core::SchemaReferenceType::Static) {
      const auto match{locations.find(
          {reference.first.first, reference.second.destination})};
      if (match != locations.cend()) {
        result.push_back(match->second.pointer);
      }

      continue;
    }

    for (const auto &location : locations) {
      if (location.second.type !=
              sourcemeta::core::SchemaFrame::LocationType::Anchor ||
          location.first.first !=
              sourcemeta::core::SchemaReferenceType::Dynamic) {
        continue;
      }

      if (reference_seeks_anchor(reference.second, location.first.second)) {
        result.push_back(location.second.pointer);
      }
    }
  }

  return result;
}

template <typename References>
auto resolve_ref(
    const InternalEntry &entry,
    const std::vector<sourcemeta::core::JSON::String> &nearest_bases,
    References &references) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  const auto &common_pointer_weak{entry.common.pointer};
  const auto *ref_value{entry.common.subschema.get().try_at(
      "$ref"sv, sourcemeta::core::JSONSCHEMA_HASH_REF)};
  if (ref_value != nullptr) {
    if (!ref_value->is_string()) {
      std::ostringstream value;
      sourcemeta::core::stringify(*ref_value, value);
      throw sourcemeta::core::SchemaKeywordError("Invalid reference value",
                                                 "$ref", value.str());
    }

    const auto &original{ref_value->to_string()};
    sourcemeta::core::URI ref;
    try {
      ref = sourcemeta::core::URI{original};
    } catch (const sourcemeta::core::URIParseError &) {
      throw sourcemeta::core::SchemaKeywordError(
          "The reference is not a valid URI", "$ref", original);
    }

    if (!nearest_bases.empty()) {
      ref.resolve_from(sourcemeta::core::URI{nearest_bases.front()});
    }

    ref.canonicalize();
    canonicalize_pointer_fragment(ref);
    auto ref_pointer{common_pointer_weak};
    ref_pointer.push_back(std::cref(KEYWORD_REF));
    const auto [entry_iterator, inserted] = references.insert_or_assign(
        {SchemaReferenceType::Static, std::move(ref_pointer)},
        SchemaFrame::Reference{.original = original,
                               .destination = ref.recompose(),
                               .base = std::string_view{},
                               .fragment = std::nullopt});
    set_base_and_fragment(entry_iterator->second);
  }
}

template <typename Locations, typename References>
auto resolve_recursive_ref(
    const InternalEntry &entry,
    const std::vector<sourcemeta::core::JSON::String> &nearest_bases,
    const Locations &locations, References &references) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  using sourcemeta::core::SchemaVocabularies;
  const auto &common_pointer_weak{entry.common.pointer};
  const auto *recursive_ref_value{
      entry.common.vocabularies.contains(
          SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE)
          ? entry.common.subschema.get().try_at(
                "$recursiveRef"sv,
                sourcemeta::core::JSONSCHEMA_HASH_RECURSIVE_REF)
          : nullptr};
  if (recursive_ref_value != nullptr) {
    if (!recursive_ref_value->is_string()) {
      std::ostringstream value;
      sourcemeta::core::stringify(*recursive_ref_value, value);
      throw sourcemeta::core::SchemaKeywordError(
          "Invalid recursive reference value", "$recursiveRef", value.str());
    }

    const auto &ref{recursive_ref_value->to_string()};

    // The behavior of this keyword is defined only for the value "#".
    // Implementations MAY choose to consider other values to be errors.
    // See
    // https://json-schema.org/draft/2019-09/draft-handrews-json-schema-02#rfc.section.8.2.4.2.1
    if (ref != "#") {
      throw sourcemeta::core::SchemaReferenceError(
          "Invalid recursive reference", entry.id.value_or(""),
          to_pointer(common_pointer_weak).concat("$recursiveRef"));
    }

    auto anchor_uri_string{nearest_bases.empty() ? "" : nearest_bases.front()};
    const auto recursive_anchor{
        locations.find({SchemaReferenceType::Dynamic, anchor_uri_string})};
    const auto reference_type{recursive_anchor == locations.end()
                                  ? SchemaReferenceType::Static
                                  : SchemaReferenceType::Dynamic};
    const sourcemeta::core::URI anchor_uri{anchor_uri_string};
    auto recursive_ref_pointer{common_pointer_weak};
    recursive_ref_pointer.push_back(std::cref(KEYWORD_RECURSIVE_REF));
    const auto [entry_iterator, inserted] = references.insert_or_assign(
        {reference_type, std::move(recursive_ref_pointer)},
        SchemaFrame::Reference{.original = ref,
                               .destination = anchor_uri.recompose(),
                               .base = std::string_view{},
                               .fragment = std::nullopt});
    set_base_and_fragment(entry_iterator->second);
  }
}

template <typename Locations, typename References>
auto resolve_dynamic_ref(
    const InternalEntry &entry,
    const std::vector<sourcemeta::core::JSON::String> &nearest_bases,
    const Locations &locations, References &references) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  using sourcemeta::core::SchemaVocabularies;
  const auto &common_pointer_weak{entry.common.pointer};
  const auto *dynamic_ref_value{
      entry.common.vocabularies.contains(
          SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE)
          ? entry.common.subschema.get().try_at(
                "$dynamicRef"sv, sourcemeta::core::JSONSCHEMA_HASH_DYNAMIC_REF)
          : nullptr};
  if (dynamic_ref_value != nullptr) {
    if (!dynamic_ref_value->is_string()) {
      std::ostringstream value;
      sourcemeta::core::stringify(*dynamic_ref_value, value);
      throw sourcemeta::core::SchemaKeywordError(
          "Invalid dynamic reference value", "$dynamicRef", value.str());
    }

    const auto &original{dynamic_ref_value->to_string()};
    sourcemeta::core::URI ref;
    try {
      ref = sourcemeta::core::URI{original};
    } catch (const sourcemeta::core::URIParseError &) {
      throw sourcemeta::core::SchemaKeywordError(
          "The dynamic reference is not a valid URI", "$dynamicRef", original);
    }

    if (!nearest_bases.empty()) {
      ref.resolve_from(sourcemeta::core::URI{nearest_bases.front()});
    }

    ref.canonicalize();
    canonicalize_pointer_fragment(ref);
    auto ref_string{ref.recompose()};

    // Note that here we cannot enforce the bookending requirement,
    // as the dynamic reference may point to a schema resource that
    // is not part of or bundled within the schema we are analyzing here.

    // Deferring resolution to evaluation time is for a fragment that the
    // keyword declaring a dynamic anchor could have created, and a JSON
    // Pointer is never one of those, so the rest reads as a plain reference.
    // See
    // https://json-schema.org/draft/2020-12/draft-bhutton-json-schema-01#rfc.section.8.2.3.2
    const auto fragment{ref.fragment()};
    const auto names_an_anchor{fragment.has_value() &&
                               !fragment.value().starts_with('/')};
    const auto maybe_static_frame{
        locations.find({SchemaReferenceType::Static, ref_string})};
    const auto maybe_dynamic_frame{
        locations.find({SchemaReferenceType::Dynamic, ref_string})};
    const auto behaves_as_static{!names_an_anchor ||
                                 (maybe_static_frame != locations.end() &&
                                  maybe_dynamic_frame == locations.end())};
    auto dynamic_ref_pointer{common_pointer_weak};
    dynamic_ref_pointer.push_back(std::cref(KEYWORD_DYNAMIC_REF));
    const auto [entry_iterator, inserted] = references.insert_or_assign(
        {behaves_as_static ? SchemaReferenceType::Static
                           : SchemaReferenceType::Dynamic,
         std::move(dynamic_ref_pointer)},
        SchemaFrame::Reference{.original = original,
                               .destination = std::move(ref_string),
                               .base = std::string_view{},
                               .fragment = std::nullopt});
    set_base_and_fragment(entry_iterator->second);
  }
}

// A dynamic anchor declares a static anchor of the same name too, so one
// anchor can name as many as three locations
template <typename Locations>
auto store_anchor(Locations &locations, const std::uint64_t max_locations,
                  const AnchorType type, const InternalEntry &entry,
                  const sourcemeta::core::JSON::String &anchor_uri,
                  const std::string_view base,
                  const std::size_t relative_pointer_offset) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  using sourcemeta::core::SchemaVocabularies;

  if (type == AnchorType::Static || type == AnchorType::All) {
    store(locations, max_locations, SchemaReferenceType::Static,
          SchemaFrame::LocationType::Anchor, anchor_uri, base,
          entry.common.pointer, relative_pointer_offset, entry.common.dialect,
          entry.common.base_dialect.value(), entry.common.parent,
          entry.common.property_name, entry.common.orphan);
  }

  if (type != AnchorType::Dynamic && type != AnchorType::All) {
    return;
  }

  store(locations, max_locations, SchemaReferenceType::Dynamic,
        SchemaFrame::LocationType::Anchor, anchor_uri, base,
        entry.common.pointer, relative_pointer_offset, entry.common.dialect,
        entry.common.base_dialect.value(), entry.common.parent,
        entry.common.property_name, entry.common.orphan);

  // When the location also carries `$anchor`, the static branch above already
  // registered it
  if (type == AnchorType::Dynamic &&
      entry.common.vocabularies.contains(
          SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE)) {
    store(locations, max_locations, SchemaReferenceType::Static,
          SchemaFrame::LocationType::Anchor, anchor_uri, base,
          entry.common.pointer, relative_pointer_offset, entry.common.dialect,
          entry.common.base_dialect.value(), entry.common.parent,
          entry.common.property_name, entry.common.orphan);
  }
}

template <typename Locations, typename Owned, typename BaseMapType>
auto store_anchors(Locations &locations, Owned &owned,
                   const sourcemeta::core::JSON::String &default_base,
                   const std::uint64_t max_locations,
                   const BaseMapType &base_uris, const InternalEntry &entry)
    -> void {
  const auto anchors{
      find_anchors(entry.common.subschema.get(), entry.common.vocabularies)};
  if (anchors.empty()) {
    return;
  }

  // Every anchor of one subschema resolves against the same bases, so the
  // lookup does not belong inside the loop
  const auto bases{find_nearest_bases<sourcemeta::core::JSON::String>(
      base_uris, entry.common.pointer,
      entry.id ? std::optional<std::string_view>{*entry.id} : std::nullopt)};

  for (const auto &[name, type] : anchors) {
    if (bases.first.empty()) {
      const auto anchor_uri{sourcemeta::core::URI::from_fragment(name)};
      store_anchor(locations, max_locations, type, entry,
                   anchor_uri.recompose(), "", bases.second.size());
      continue;
    }

    bool is_first{true};
    for (const auto &base_string : bases.first) {
      sourcemeta::core::URI anchor_uri_builder{base_string};
      anchor_uri_builder.fragment(name);
      anchor_uri_builder.canonicalize();
      const auto anchor_uri{anchor_uri_builder.recompose()};

      // An anchor that carries no name, which is how a recursive anchor of
      // JSON Schema 2019-09 is recorded, marks the resource it sits in rather
      // than a place within it, as it puts no fragment on the base to tell the
      // two apart. The mark goes on the first name of that resource, which is
      // the one that resolving a reference against the nearest base arrives
      // at. A named anchor names a place of its own under every base, so each
      // of those is stored and a name already taken collides as it should
      if (!is_first && name.empty()) {
        continue;
      }

      store_anchor(locations, max_locations, type, entry, anchor_uri,
                   owned_base_view(locations, owned, default_base, base_string),
                   bases.second.size());
      is_first = false;
    }
  }
}

template <typename BaseMapType, typename References>
auto resolve_metaschema_ref(const InternalEntry &entry,
                            const BaseMapType &base_uris,
                            References &references) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;

  const auto maybe_metaschema{
      sourcemeta::core::dialect(entry.common.subschema.get(), {}, false)};
  if (maybe_metaschema.empty()) {
    return;
  }

  sourcemeta::core::URI metaschema;
  try {
    metaschema = sourcemeta::core::URI{maybe_metaschema};
  } catch (const sourcemeta::core::URIParseError &) {
    throw sourcemeta::core::SchemaKeywordError("The dialect is not a valid URI",
                                               "$schema", maybe_metaschema);
  }

  const auto nearest_bases{find_nearest_bases<sourcemeta::core::JSON::String>(
      base_uris, entry.common.pointer,
      entry.id ? std::optional<std::string_view>{*entry.id} : std::nullopt)};
  if (!nearest_bases.first.empty()) {
    metaschema.resolve_from(sourcemeta::core::URI{nearest_bases.first.front()});
  }

  metaschema.canonicalize();
  canonicalize_pointer_fragment(metaschema);
  assert(entry.common.subschema.get().defines(
      "$schema"sv, sourcemeta::core::JSONSCHEMA_HASH_SCHEMA));
  auto schema_pointer{entry.common.pointer};
  schema_pointer.push_back(std::cref(KEYWORD_SCHEMA));
  const auto [entry_iterator, inserted] = references.insert_or_assign(
      {SchemaReferenceType::Static, std::move(schema_pointer)},
      SchemaFrame::Reference{.original = maybe_metaschema,
                             .destination = metaschema.recompose(),
                             .base = std::string_view{},
                             .fragment = std::nullopt});
  set_base_and_fragment(entry_iterator->second);
}

// A pointer parsed out of a fragment spells a token of digits alone as an
// index wherever it lands, while the walk files what it found under the name
// its container holds, so spelling each token the way its container does is
// what lets the place be looked up by the pointer that names it. Whether it
// names anything at all is settled by the same descent
// See https://www.rfc-editor.org/rfc/rfc6901#section-4
auto name_as_the_document_does(const sourcemeta::core::JSON &document,
                               sourcemeta::core::Pointer &pointer) -> bool {
  const auto *current{&document};
  for (auto &token : pointer) {
    const auto *next{sourcemeta::core::try_get(*current, token)};
    if (next == nullptr) {
      return false;
    }

    if (token.is_index() && current->is_object()) {
      sourcemeta::core::DigitsBuffer buffer;
      token = sourcemeta::core::Pointer::Token{sourcemeta::core::JSON::String{
          sourcemeta::core::digits_view(token.to_index(), buffer)}};
    }

    current = next;
  }

  return true;
}

// A reference may target a place that the walker never descends into, like
// a keyword value or a container that a top-level `$ref` overrides, so
// materialise a location for each of those
template <typename Locations, typename References, typename Owned,
          typename BaseMapType, typename DialectMapType,
          typename SubschemaMapType>
auto materialise_reference_locations(
    const sourcemeta::core::JSON &root, const BaseMapType &base_uris,
    const DialectMapType &base_dialects, const SubschemaMapType &subschemas,
    const std::uint64_t max_locations, Locations &locations,
    const References &references,
    std::deque<sourcemeta::core::Pointer> &reference_pointers,
    const sourcemeta::core::SchemaFrame::Paths &paths,
    const sourcemeta::core::JSON::String &default_base, Owned &owned) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  for (const auto &reference : references) {
    const auto &fragment{reference.second.fragment};
    if (!fragment.has_value() || !fragment.value().starts_with('/')) {
      continue;
    }

    if (locations.contains(
            {SchemaReferenceType::Static, reference.second.destination})) {
      continue;
    }

    const auto base_entry{locations.find(
        {SchemaReferenceType::Static,
         sourcemeta::core::JSON::String{reference.second.base}})};
    // A reference through the base the document was retrieved from stands
    // even where the caller's paths leave the document's top out and that
    // base holds no location of its own: RFC 3986 Section 5.1.3 has that base
    // name the representation whole, so the fragment resolves against its
    // root, though only a target within a selected path is one this frame
    // holds. An anonymous document retrieved from no base at all reads the
    // same way, as its fragment-only references carry an empty base, which is
    // the base it was retrieved from
    const auto through_retrieval{base_entry == locations.cend() &&
                                 reference.second.base == default_base};
    if (base_entry == locations.cend() && !through_retrieval) {
      continue;
    }

    // The fragment of a reference is URI-encoded, so it has to be decoded
    // rather than read as-is, else an escape like `a%20b` would stand for a
    // property of that literal name
    const auto relative{sourcemeta::core::fragment_to_pointer(
        sourcemeta::core::URI{reference.second.destination})};
    if (!relative.has_value()) {
      continue;
    }

    auto absolute{through_retrieval
                      ? relative.value()
                      : sourcemeta::core::to_pointer(base_entry->second.pointer)
                            .concat(relative.value())};
    if (through_retrieval &&
        !std::ranges::any_of(paths, [&absolute](const auto &path) -> bool {
          return sourcemeta::core::falls_within(
              sourcemeta::core::to_weak_pointer(absolute), path);
        })) {
      continue;
    }

    if (!name_as_the_document_does(root, absolute)) {
      continue;
    }

    reference_pointers.push_back(std::move(absolute));
    const auto pointer_weak{
        sourcemeta::core::to_weak_pointer(reference_pointers.back())};
    const auto combined{
        find_dialect_and_all_bases(base_dialects, base_uris, pointer_weak)};

    std::size_t nearest_base_depth{
        through_retrieval ? 0 : base_entry->second.pointer.size()};
    // The base the document was retrieved from is the one base that no
    // location of the frame has any reason to own, so a target that inherits
    // it points at the copy the frame keeps
    std::string_view nearest_base_view{
        through_retrieval ? std::string_view{default_base}
                          : std::string_view{base_entry->first.second}};
    for (const auto &candidate : combined.every_base) {
      if (candidate.first.empty()) {
        continue;
      }

      nearest_base_depth = candidate.second.size();
      nearest_base_view =
          owned_base_view(locations, owned, default_base, candidate.first);

      break;
    }

    // The document states a dialect at its root, which sits above wherever
    // this destination landed, so the search above always comes back with
    // one. A destination reached through the base the document was retrieved
    // from lands within a selected path, which is a subschema the walk
    // reported under the spelling its container holds, so the search passes
    // through that one
    assert(combined.dialect_match.has_value());
    const auto &parent{combined.dialect_match->second};
    // The place above is a schema that the traversal reported, so it is one
    // of the subschemas gathered here
    const auto parent_subschema{subschemas.find(parent)};
    assert(parent_subschema != subschemas.cend());
    store(locations, max_locations, SchemaReferenceType::Static,
          SchemaFrame::LocationType::Pointer,
          sourcemeta::core::JSON::String{reference.second.destination},
          nearest_base_view, pointer_weak, nearest_base_depth,
          combined.dialect_match->first.get().dialects.front(),
          combined.dialect_match->first.get().base_dialect, parent,
          parent_subschema->second.property_name,
          parent_subschema->second.orphan, true);
  }
}

// Whether a lone destination can stand for a dynamic reference turns on
// seeing every anchor the schema could reach, so the ones that answer to
// a single destination are rewritten to it
template <typename Locations, typename References>
auto resolve_dynamic_anchors(Locations &locations, References &references)
    -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  // Find all dynamic anchors
  // Values are pointers to full URIs in locations_
  std::unordered_map<sourcemeta::core::JSON::String,
                     std::vector<const sourcemeta::core::JSON::String *>>
      dynamic_anchors;
  for (const auto &entry : locations) {
    if (entry.first.first != SchemaReferenceType::Dynamic) {
      continue;
    }

    // An anchor is the only thing a dialect lets a dynamic name reach, so it
    // is the only kind of location registered under one
    assert(entry.second.type == SchemaFrame::LocationType::Anchor);

    const sourcemeta::core::URI anchor_uri{entry.first.second};
    // Copy the fragment to avoid dangling string_view (anchor_uri is local)
    const sourcemeta::core::JSON::String fragment{
        anchor_uri.fragment().value_or("")};
    dynamic_anchors[fragment].push_back(&entry.first.second);
  }

  // If there is a dynamic reference that only has one possible
  // dynamic anchor destination, then that dynamic reference
  // is a static reference in disguise
  std::vector<typename References::key_type> to_delete;
  std::vector<typename References::value_type> to_insert;
  for (const auto &reference : references) {
    if (reference.first.first != SchemaReferenceType::Dynamic ||
        !reference.second.fragment.has_value()) {
      continue;
    }

    // Standing alone is what gets this far, and that takes every destination
    // to a place the frame holds. One that is still dynamic names an anchor
    // rather than a place, so the name is one of the ones collected above
    const auto match{dynamic_anchors.find(
        sourcemeta::core::JSON::String{reference.second.fragment.value()})};
    assert(match != dynamic_anchors.cend());
    // Otherwise we can assume there is only one possible target for the
    // dynamic reference
    if (match->second.size() != 1) {
      continue;
    }

    to_delete.push_back(reference.first);
    to_insert.emplace_back(
        typename References::key_type{SchemaReferenceType::Static,
                                      reference.first.second},
        typename References::mapped_type{.original = reference.second.original,
                                         .destination = *match->second.front(),
                                         .base = std::string_view{},
                                         .fragment = std::nullopt});
  }

  // Because we can't mutate a map as we are traversing it

  for (const auto &key : to_delete) {
    references.erase(key);
  }

  for (auto &&entry : to_insert) {
    const auto [entry_iterator, inserted] =
        references.emplace(std::move(entry));
    set_base_and_fragment(entry_iterator->second);
  }
}

// Every pointer of the analysed document becomes a location of its own,
// under each base that names the place it sits in
template <typename Locations, typename Owned, typename BaseMapType,
          typename DialectMapType, typename SubschemaMapType>
auto register_pointer_locations(
    const std::vector<sourcemeta::core::WeakPointer> &pointers,
    const BaseMapType &base_uris, const DialectMapType &base_dialects,
    const SubschemaMapType &subschemas, const std::uint64_t max_locations,
    Locations &locations, Owned &owned,
    const sourcemeta::core::JSON::String &default_base) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaReferenceType;
  for (const auto &pointer_weak : pointers) {

    const auto combined{
        find_dialect_and_all_bases(base_dialects, base_uris, pointer_weak)};
    // Every schema records the dialect it is read under, the root among
    // them, so the walk up from any pointer reaches one
    assert(combined.dialect_match.has_value());
    const auto &dialect_for_pointer{
        combined.dialect_match->first.get().dialects.front()};
    const auto base_dialect_for_pointer{
        combined.dialect_match->first.get().base_dialect};
    const auto &every_base_result{combined.every_base};

    std::optional<std::pair<std::string_view, sourcemeta::core::WeakPointer>>
        nearest_base_info;
    for (const auto &entry : every_base_result) {
      if (!entry.first.empty()) {
        nearest_base_info = entry;
        break;
      }
    }

    const auto subschema_it{subschemas.find(pointer_weak)};
    const bool is_subschema{subschema_it != subschemas.cend()};
    const auto nearest_base_depth =
        nearest_base_info.has_value() ? nearest_base_info->second.size() : 0;

    std::string_view hoisted_base_view{};
    if (nearest_base_info.has_value()) {
      hoisted_base_view = owned_base_view(locations, owned, default_base,
                                          nearest_base_info->first);
    }

    sourcemeta::core::WeakPointer cached_base{};
    for (const auto &base : every_base_result) {
      const auto resolved{cached_base == base.second
                              ? pointer_weak.resolve_from(cached_base)
                              : pointer_weak.resolve_from(base.second)};
      cached_base = base.second;

      auto relative_pointer_uri{
          base.first.empty() ? sourcemeta::core::to_uri(resolved)
                             : sourcemeta::core::to_uri(resolved, base.first)};

      relative_pointer_uri.canonicalize();
      auto result{relative_pointer_uri.recompose()};

      bool contains = locations.contains({SchemaReferenceType::Static, result});

      if (!contains) {
        std::string_view base_view;

        if (nearest_base_info.has_value()) {
          base_view = hoisted_base_view;
        } else {
          base_view =
              owned_base_view(locations, owned, default_base, base.first);
        }

        if (is_subschema) {
          store(locations, max_locations, SchemaReferenceType::Static,
                SchemaFrame::LocationType::Subschema, std::move(result),
                base_view, pointer_weak, nearest_base_depth,
                dialect_for_pointer, base_dialect_for_pointer,
                subschema_it->second.parent, subschema_it->second.property_name,
                subschema_it->second.orphan, true);
        } else {
          // What a dialect match names is the schema nearest above the
          // place, which the traversal reported as a subschema of its own
          const auto &parent_pointer{combined.dialect_match->second};
          const auto parent_subschema_it{subschemas.find(parent_pointer)};
          assert(parent_subschema_it != subschemas.cend());
          const bool parent_property_name{
              parent_subschema_it->second.property_name};
          const bool parent_orphan{parent_subschema_it->second.orphan};

          store(locations, max_locations, SchemaReferenceType::Static,
                SchemaFrame::LocationType::Pointer, std::move(result),
                base_view, pointer_weak, nearest_base_depth,
                dialect_for_pointer, base_dialect_for_pointer, parent_pointer,
                parent_property_name, parent_orphan, true);
        }
      }
    }
  }
}

// Each subschema the walker reached under this path, registered as a
// location of its own along with the references and anchors it carries
template <typename Locations, typename References, typename Owned,
          typename BaseMapType, typename EntryList>
auto register_subschema_entries(
    const EntryList &subschema_entries,
    const std::vector<std::size_t> &current_subschema_entries,
    BaseMapType &base_uris,
    const std::optional<sourcemeta::core::JSON::String> &root_id,
    const bool has_explicit_different_id, const std::uint64_t max_locations,
    const sourcemeta::core::SchemaFrame::Mode mode, Locations &locations,
    References &references, Owned &owned,
    const sourcemeta::core::JSON::String &default_base,
    const sourcemeta::core::JSON::String &default_id_canonical) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaFrameError;
  using sourcemeta::core::SchemaReferenceType;
  using sourcemeta::core::StaticString;
  for (const auto &entry_index : current_subschema_entries) {
    const auto &entry{subschema_entries[entry_index]};
    const auto &common_pointer_weak{entry.common.pointer};
    const auto &common_parent{entry.common.parent};
    if (entry.id.has_value()) {
      assert(entry.common.base_dialect.has_value());
      const bool ref_overrides =
          sourcemeta::core::ref_overrides_adjacent_keywords(
              entry.common.base_dialect.value());
      const bool is_pre_2019_09_location_independent_identifier =
          supports_id_anchors(entry.common.base_dialect.value()) &&
          entry.id.value().starts_with('#');

      if ((!entry.common.subschema.get().is_object() ||
           !entry.common.subschema.get().defines(
               "$ref"sv, sourcemeta::core::JSONSCHEMA_HASH_REF) ||
           !ref_overrides) &&
          // If we are dealing with a pre-2019-09 location independent
          // identifier, we ignore it as a traditional identifier and take
          // care of it as an anchor
          !is_pre_2019_09_location_independent_identifier) {
        // RFC 3986 Section 5.1 resolves a reference against a base, and an
        // identifier is what states the base that the rest of its resource
        // reads against, so where nothing above states one the identifier
        // has nothing to resolve against. Everything else within the
        // resource does resolve against it, which is why this lookup is the
        // one that declines to take it as a base of its own
        const auto stated{
            find_nearest_bases_ref<sourcemeta::core::JSON::String>(
                base_uris, common_pointer_weak)};
        std::vector<sourcemeta::core::JSON::String> own_base;
        if (!stated.has_value()) {
          own_base.emplace_back(entry.id.value());
        }

        const auto &base_strings{stated.has_value() ? stated->first.get()
                                                    : own_base};
        // The base a document was retrieved from lives at the top of it alone,
        // where RFC 3986 Section 5.1.3 files it: "if a URI was used to
        // retrieve the representation, that URI shall be considered the base
        // URI". A base stated at a deeper resource is never that fallback but
        // an identifier that resolved against a declared or caller-given name,
        // and per JSON Schema 2020-12 Section 9.1.2, "A schema MAY (and likely
        // will) have multiple URIs", so such a name stays one of the
        // resource's own even where its text coincides with the URI the
        // document was retrieved from
        const auto stated_at_the_top{!stated.has_value() ||
                                     stated->second.empty()};
        for (const auto &base_string : base_strings) {
          // Otherwise we end up pushing the top-level resource twice. The
          // name the caller gave is compared as it was resolved rather than
          // as it was written, which is what the schema is known by
          if (entry_index == 0 && has_explicit_different_id &&
              !default_id_canonical.empty() &&
              default_id_canonical == base_string) {
            continue;
          }

          // RFC 3986 Section 5.1 puts the base a document was retrieved
          // from last, after whatever the document carries within itself,
          // so an identifier resolves against it only where the document
          // carries no base of its own. The identifier that the top of the
          // document carries resolved against it already, and an identifier
          // below the top resolves against the resource enclosing it, which
          // JSON Schema 2020-12 Section 8.2.1 names as the one base either
          // way. Registering from the retrieval base as well would name a
          // resource that nothing resolves to. Where the document goes by
          // no other base, that earlier registration is this one rather
          // than a second copy of it, and skipping would leave the document
          // as no resource at all. Where that base is the name the caller
          // gave, it keeps its registrations all the same: the caller declared
          // the document known by it, per JSON Schema 2020-12 Section 9.1.2,
          // and that declaration does not lapse because the document was also
          // retrieved from it
          if (stated_at_the_top && base_string == default_base &&
              base_string != default_id_canonical &&
              std::ranges::any_of(base_strings,
                                  [&default_base, &default_id_canonical](
                                      const auto &candidate) -> bool {
                                    return candidate != default_base &&
                                           candidate != default_id_canonical;
                                  })) {
            continue;
          }

          sourcemeta::core::URI base;
          sourcemeta::core::URI maybe_relative;
          try {
            base = sourcemeta::core::URI{base_string};
            maybe_relative = sourcemeta::core::URI{entry.id.value()};
          } catch (const sourcemeta::core::URIParseError &) {
            throw sourcemeta::core::SchemaKeywordError(
                "The identifier is not a valid URI",
                sourcemeta::core::id_keyword(entry.common.base_dialect.value())
                    .name,
                entry.id.value());
          }

          const auto maybe_fragment{maybe_relative.fragment()};

          // Both 2019-09 and 2020-12 state:
          //
          //   "$id" MUST NOT contain a non-empty fragment, and SHOULD NOT
          //   contain an empty fragment.
          //
          // See
          // https://json-schema.org/draft/2019-09/draft-handrews-json-schema-02#rfc.section.8.2.2
          // See
          // https://json-schema.org/draft/2020-12/draft-bhutton-json-schema-01#section-8.2.1-5
          if (maybe_fragment.has_value() && !maybe_fragment.value().empty()) {
            // Before 2019-09 an identifier may carry a fragment, but only by
            // consisting of nothing else, in which case it declares an anchor
            // and never reaches here
            throw SchemaFrameError(
                supports_id_anchors(entry.common.base_dialect.value())
                    ? StaticString{"Identifiers may only carry a fragment "
                                   "when they consist of nothing else"}
                    : StaticString{"Identifiers must not contain non-empty "
                                   "fragments"},
                entry.id.value());
          }

          // An identifier of the document that names an anchor was taken
          // apart above, so a document reaching here with one declared it as
          // a resource, which is the name the frame came back with
          sourcemeta::core::JSON::String new_id;
          assert(!common_pointer_weak.empty() || root_id.has_value());
          if (common_pointer_weak.empty() && base_string == root_id.value()) {
            new_id = root_id.value();
          } else if (!stated.has_value()) {
            // RFC 3986 Section 5.2.3 merges a relative reference into the
            // directory of its base, so resolving the identifier against
            // itself would name a place one level below the resource
            maybe_relative.canonicalize();
            new_id = maybe_relative.recompose();
          } else {
            maybe_relative.resolve_from(base).canonicalize();
            new_id = maybe_relative.recompose();
          }

          const auto maybe_match{
              locations.find({SchemaReferenceType::Static, new_id})};
          if (maybe_match != locations.cend() &&
              maybe_match->second.pointer != common_pointer_weak) {
            throw_already_exists(new_id);
          }

          // Two bases that differ only in their last segment resolve the
          // same relative identifier to the same place, because merging a
          // relative reference drops everything after the base's last
          // slash. The check above has already refused a match that sits
          // somewhere else, so a match here is this very place under the
          // name it already goes by, and storing it again would only
          // collide with itself
          if (maybe_match == locations.cend()) {
            assert(entry.common.base_dialect.has_value());

            store(locations, max_locations, SchemaReferenceType::Static,
                  SchemaFrame::LocationType::Resource, new_id, new_id,
                  common_pointer_weak, common_pointer_weak.size(),
                  entry.common.dialect, entry.common.base_dialect.value(),
                  common_parent, entry.common.property_name,
                  entry.common.orphan);
          }

          auto base_uri_match{base_uris.find(common_pointer_weak)};
          if (base_uri_match != base_uris.cend()) {
            if (!std::ranges::contains(base_uri_match->second, new_id)) {
              base_uri_match->second.push_back(new_id);
            }
          } else {
            base_uris.insert({common_pointer_weak, {new_id}});
          }
        }
      }
    }

    if (mode >= SchemaFrame::Mode::References) {
      resolve_metaschema_ref(entry, base_uris, references);
    }

    store_anchors(locations, owned, default_base, max_locations, base_uris,
                  entry);
  }
}

// Every subschema the walker reaches under this path, collected along with
// the bases and dialects that hold at each of them
template <typename EntryList, typename SubschemaMapType,
          typename DialectMapType, typename ProbedMetaschemas>
auto collect_subschema_entries(
    const sourcemeta::core::JSON &schema,
    const sourcemeta::core::WeakPointer &path,
    const sourcemeta::core::SchemaWalker &walker,
    const sourcemeta::core::SchemaResolver &resolver,
    const sourcemeta::core::SchemaResolver &effective_resolver,
    const std::string_view default_dialect, const bool root_declares_anchor,
    const std::optional<sourcemeta::core::JSON::String> &root_id,
    EntryList &subschema_entries,
    std::vector<std::size_t> &current_subschema_entries,
    SubschemaMapType &subschemas, DialectMapType &base_dialects,
    ProbedMetaschemas &probed_metaschemas) -> void {
  using sourcemeta::core::SchemaIterator;
  for (const auto &relative_entry : sourcemeta::core::SchemaIterator{
           schema, walker, effective_resolver, default_dialect}) {
    // Rephrase the iterator entry as being for the current base
    auto entry{relative_entry};
    entry.pointer = path.concat(relative_entry.pointer);
    if (entry.parent.has_value()) {
      entry.parent = path.concat(relative_entry.parent.value());
    }

    // Dialect
    assert(!entry.dialect.empty());
    assert(entry.base_dialect.has_value());
    base_dialects.insert(
        {entry.pointer,
         DialectAtPointer{.dialects = {entry.dialect},
                          .base_dialect = entry.base_dialect.value()}});

    // A nested resource may pin a custom meta-schema inside its own
    // containers. Cache it here, just like we do for the root, so that later
    // vocabulary lookups (which consult this cache) can resolve it. If the
    // same meta-schema identifier is embedded in more than one place with a
    // different definition, that is an ambiguity we refuse to resolve
    if (!sourcemeta::core::to_base_dialect(entry.dialect).has_value()) {
      const sourcemeta::core::JSON::String dialect_key{entry.dialect};
      const auto *embedded{sourcemeta::core::metaschema_try_embedded(
          entry.subschema.get(), entry.dialect, resolver)};
      if (embedded != nullptr) {
        const auto match{probed_metaschemas.find(dialect_key)};
        if (match == probed_metaschemas.cend()) {
          probed_metaschemas.emplace(dialect_key, embedded);
        } else if (*match->second != *embedded) {
          throw_already_exists(dialect_key);
        }
      }
    }

    // Schema identifier
    // We need to store the default_id in a local variable to ensure
    // it survives the identify() call, as identify() returns a string_view
    const auto entry_is_the_document{entry.pointer.empty() &&
                                     root_id.has_value()};
    const std::string default_id_for_entry{
        entry_is_the_document ? root_id.value() : std::string{}};
    // An identifier that only names the top of the document in place was
    // taken apart above, which leaves the name the caller gave it, if any,
    // as the one that identifies the document
    // A name for the entry only stands where the entry is the top of the
    // document, which is the one place the name above comes from, so asking
    // for that name is asking where the entry sits as well
    const auto document_answers_to_the_name_given{
        root_declares_anchor && !default_id_for_entry.empty()};
    auto maybe_id{document_answers_to_the_name_given
                      ? std::string_view{default_id_for_entry}
                      : sourcemeta::core::identify(entry.subschema.get(),
                                                   entry.base_dialect.value(),
                                                   default_id_for_entry)};
    // Anything other than what the caller supplied came out of the schema
    // itself, and only counts where the dialect gives its keyword a meaning.
    // Comparing first keeps the lookup off the path that declares nothing
    if (maybe_id != default_id_for_entry &&
        !sourcemeta::core::dialect_defines_identifier(
            walker, entry.vocabularies, entry.base_dialect.value())) {
      maybe_id = default_id_for_entry;
    }
    std::optional<sourcemeta::core::JSON::String> identifier{
        !maybe_id.empty()
            ? std::make_optional<sourcemeta::core::JSON::String>(maybe_id)
            : std::nullopt};

    // Store information
    subschemas.emplace(entry.pointer,
                       CacheSubschema{.orphan = entry.orphan,
                                      .property_name = entry.property_name,
                                      .parent = entry.parent});
    subschema_entries.emplace_back(
        InternalEntry{.common = std::move(entry), .id = std::move(identifier)});
    current_subschema_entries.emplace_back(subschema_entries.size() - 1);
  }
}

// In the mode that reports on a single schema, the root is the one location
// there is, named by each base it answers to
template <typename Locations, typename ProbedMetaschemas>
auto register_root_location(
    const sourcemeta::core::JSON &schema,
    const sourcemeta::core::WeakPointer &path,
    const sourcemeta::core::SchemaResolver &resolver,
    const std::optional<sourcemeta::core::SchemaBaseDialect> &root_base_dialect,
    const std::string_view root_dialect,
    const std::optional<sourcemeta::core::JSON::String> &root_id,
    const std::uint64_t max_locations, Locations &locations,
    const sourcemeta::core::JSON::String &default_base,
    ProbedMetaschemas &probed_metaschemas) -> void {
  using sourcemeta::core::SchemaFrame;
  using sourcemeta::core::SchemaFrameError;
  using sourcemeta::core::SchemaReferenceType;
  using sourcemeta::core::StaticString;
  // The schema may pin a custom meta-schema inside its own containers.
  // Cache it, as the vocabulary lookups that this mode exists to serve
  // consult that cache
  if (!sourcemeta::core::to_base_dialect(root_dialect).has_value()) {
    const sourcemeta::core::JSON::String dialect_key{root_dialect};
    const auto *embedded{sourcemeta::core::metaschema_try_embedded(
        schema, root_dialect, resolver)};
    if (embedded != nullptr) {
      probed_metaschemas.emplace(dialect_key, embedded);
    }
  }

  if (root_id.has_value()) {
    const sourcemeta::core::URI identifier{root_id.value()};
    // The identifier was settled to its canonical spelling above, which
    // leaves no empty fragment behind, so one that is there carries
    // something
    const auto fragment{identifier.fragment()};
    assert(!fragment.has_value() || !fragment.value().empty());
    if (fragment.has_value()) {
      throw SchemaFrameError(
          supports_id_anchors(root_base_dialect.value())
              ? StaticString{"Identifiers may only carry a fragment when "
                             "they consist of nothing else"}
              : StaticString{"Identifiers must not contain non-empty "
                             "fragments"},
          root_id.value());
    }
  }

  // A document that declares no identifier is still addressed by the base
  // it was retrieved from, which is how every other mode addresses it.
  // That base addresses the top of the document, so it names the schema
  // under analysis only where the two are the same place
  const auto location_uri{root_id.value_or(
      path.empty() ? default_base : sourcemeta::core::JSON::String{})};
  store(locations, max_locations, SchemaReferenceType::Static,
        root_id.has_value() ? SchemaFrame::LocationType::Resource
                            : SchemaFrame::LocationType::Subschema,
        location_uri, location_uri, path, path.size(), root_dialect,
        root_base_dialect.value(), std::nullopt, false, false, true);
}
} // namespace

namespace sourcemeta::core {

auto to_json(const SchemaReferenceType value) -> sourcemeta::core::JSON {
  return sourcemeta::core::JSON{
      value == SchemaReferenceType::Static ? "static" : "dynamic"};
}

auto to_json(const SchemaFrame::LocationType value) -> sourcemeta::core::JSON {
  switch (value) {
    case SchemaFrame::LocationType::Resource:
      return sourcemeta::core::JSON{"resource"};
    case SchemaFrame::LocationType::Anchor:
      return sourcemeta::core::JSON{"anchor"};
    case SchemaFrame::LocationType::Pointer:
      return sourcemeta::core::JSON{"pointer"};
    SOURCEMETA_CORE_JSONSCHEMA_LOCATION_SUBSCHEMA:
      return sourcemeta::core::JSON{"subschema"};
  }

    // Clang settles that no other value arrives, so only GCC and MSVC
    // need to be told that the end of this function is never reached
#if !defined(__clang__)
  std::unreachable();
#endif
}

auto SchemaFrame::to_json(
    const SchemaResolver &resolver,
    const std::optional<sourcemeta::core::PointerPositionTracker> &tracker)
    const -> sourcemeta::core::JSON {
  auto root{sourcemeta::core::JSON::make_object()};

  switch (this->mode_) {
    case SchemaFrame::Mode::Root:
      root.assign_assume_new("mode", sourcemeta::core::JSON{"root"});
      break;
    case SchemaFrame::Mode::Locations:
      root.assign_assume_new("mode", sourcemeta::core::JSON{"locations"});
      break;
    case SchemaFrame::Mode::References:
      root.assign_assume_new("mode", sourcemeta::core::JSON{"references"});
      break;
    SOURCEMETA_CORE_JSONSCHEMA_MODE_POINTERS:
      root.assign_assume_new("mode", sourcemeta::core::JSON{"pointers"});
      break;
  }

  const auto destinations{
      reference_destinations(this->references_, this->locations_)};
  root.assign_assume_new("locations", sourcemeta::core::JSON::make_object());
  auto &locations{root.at("locations"sv, HASH_LOCATIONS)};
  locations.assign_assume_new("static", sourcemeta::core::JSON::make_object());
  locations.assign_assume_new("dynamic", sourcemeta::core::JSON::make_object());
  auto &static_locations{locations.at("static"sv, HASH_STATIC)};
  auto &dynamic_locations{locations.at("dynamic"sv, HASH_DYNAMIC)};
  for (const auto &location : this->locations_) {
    auto entry{sourcemeta::core::JSON::make_object()};
    entry.assign_assume_new(
        "parent", location.second.parent.has_value()
                      ? sourcemeta::core::JSON{sourcemeta::core::to_string(
                            location.second.parent.value())}
                      : sourcemeta::core::JSON{nullptr});
    entry.assign_assume_new("type",
                            sourcemeta::core::to_json(location.second.type));
    entry.assign_assume_new("root", this->root_.empty()
                                        ? sourcemeta::core::JSON{nullptr}
                                        : sourcemeta::core::JSON{this->root_});
    entry.assign_assume_new(
        "base", sourcemeta::core::JSON{
                    sourcemeta::core::JSON::String{location.second.base}});
    entry.assign_assume_new(
        "pointer", sourcemeta::core::JSON{
                       sourcemeta::core::to_string(location.second.pointer)});
    if (tracker.has_value()) {
      entry.assign_assume_new(
          "position",
          sourcemeta::core::to_json(tracker.value().get(
              sourcemeta::core::to_pointer(location.second.pointer))));
    }

    entry.assign_assume_new(
        "relativePointer",
        sourcemeta::core::JSON{sourcemeta::core::to_string(
            this->relative_instance_location(location.second))});
    entry.assign_assume_new(
        "dialect", sourcemeta::core::JSON{sourcemeta::core::JSON::String{
                       location.second.dialect}});
    entry.assign_assume_new(
        "baseDialect", sourcemeta::core::JSON{sourcemeta::core::JSON::String{
                           base_dialect_uri(location.second.base_dialect)}});
    entry.assign_assume_new(
        "propertyName", sourcemeta::core::JSON{location.second.property_name});
    entry.assign_assume_new("orphan",
                            sourcemeta::core::JSON{location.second.orphan});
    entry.assign_assume_new(
        "hasReferencesTo",
        sourcemeta::core::JSON{std::ranges::any_of(
            destinations,
            [&location](const sourcemeta::core::WeakPointer &destination)
                -> bool { return destination == location.second.pointer; })});
    entry.assign_assume_new(
        "hasReferencesThrough",
        sourcemeta::core::JSON{std::ranges::any_of(
            destinations,
            [&location](
                const sourcemeta::core::WeakPointer &destination) -> bool {
              return destination.starts_with(location.second.pointer);
            })});

    auto vocabularies{sourcemeta::core::JSON::make_object()};
    this->vocabularies(location.second, resolver)
        .for_each([&vocabularies](const SchemaVocabularies::URI &uri,
                                  const bool required) -> void {
          std::ostringstream name;
          name << uri;
          vocabularies.assign_assume_new(name.str(),
                                         sourcemeta::core::JSON{required});
        });
    entry.assign_assume_new("vocabularies", std::move(vocabularies));

    // NOLINTNEXTLINE(readability-trivial-switch)
    switch (location.first.first) {
      case SchemaReferenceType::Static:
        static_locations.assign_assume_new(location.first.second,
                                           std::move(entry));
        break;
      SOURCEMETA_CORE_JSONSCHEMA_REFERENCE_DYNAMIC:
        dynamic_locations.assign_assume_new(location.first.second,
                                            std::move(entry));
        break;
    }
  }

  root.assign_assume_new("references", sourcemeta::core::JSON::make_array());
  auto &references{root.at("references"sv, HASH_REFERENCES)};
  for (const auto &reference : this->references_) {
    auto entry{sourcemeta::core::JSON::make_object()};
    entry.assign_assume_new("type",
                            sourcemeta::core::to_json(reference.first.first));
    entry.assign_assume_new(
        "origin", sourcemeta::core::JSON{
                      sourcemeta::core::to_string(reference.first.second)});

    if (tracker.has_value()) {
      entry.assign_assume_new(
          "position",
          sourcemeta::core::to_json(tracker.value().get(
              sourcemeta::core::to_pointer(reference.first.second))));
    }

    entry.assign_assume_new(
        "original", sourcemeta::core::to_json(sourcemeta::core::JSON::String{
                        reference.second.original}));
    entry.assign_assume_new(
        "destination", sourcemeta::core::to_json(reference.second.destination));
    entry.assign_assume_new(
        "base", !reference.second.base.empty()
                    ? sourcemeta::core::to_json(
                          sourcemeta::core::JSON::String{reference.second.base})
                    : sourcemeta::core::to_json(nullptr));
    entry.assign_assume_new(
        "fragment",
        reference.second.fragment.has_value()
            ? sourcemeta::core::to_json(sourcemeta::core::JSON::String{
                  reference.second.fragment.value()})
            : sourcemeta::core::to_json(nullptr));
    references.push_back(std::move(entry));
  }

  return root;
}

// Everything a frame derives rather than is: the meta-schemas it had to own,
// the vocabularies it resolved, and the graphs that answer reachability
// queries. None of it belongs in the public declaration
struct SchemaFrame::Cache {
  // Every location the walk takes in is reachable, and one it never reaches
  // is simply absent, so membership is the whole of what this holds
  using ReachabilityCache =
      std::unordered_set<const sourcemeta::core::WeakPointer *>;

  struct ReachabilityEdge {
    const Location *target;
    bool orphan_context_only;
    bool is_reference;
  };

  // Custom meta-schemas that the resolver could not resolve but that were
  // found embedded in the analysed document itself. The values point into
  // the analysed document, which the frame must not outlive anyway
  std::unordered_map<sourcemeta::core::JSON::String,
                     const sourcemeta::core::JSON *>
      probed_metaschemas;
  // Meta-schemas that the resolver produced, which we must own to hand out
  // references to. A map, as handing out those references means they have to
  // survive later insertions
  std::map<sourcemeta::core::JSON::String, sourcemeta::core::JSON> metaschemas;
  // The base that the caller stated the document was retrieved from, owned
  // for the same reason as the dialects below, as a location that inherits a
  // base reports it back as a view and no location of the frame need own it
  sourcemeta::core::JSON::String default_base;
  // Every other base that no location of the frame owns, for the same reason.
  // A set, as what it hands out references to must survive later insertions
  std::set<sourcemeta::core::JSON::String> bases;
  // SchemaVocabularies are a function of the base dialect and dialect alone,
  // and a schema only tends to make use of a handful of those. We own the
  // dialect that we key on, as the view that the location holds may point into
  // a default dialect that the caller of the constructor only kept around for
  // the duration of that call. A deque, as handing out references to the
  // vocabularies means they must survive later insertions
  std::deque<std::tuple<SchemaBaseDialect, sourcemeta::core::JSON::String,
                        SchemaVocabularies>>
      vocabularies;
  std::unordered_map<
      std::reference_wrapper<const sourcemeta::core::WeakPointer>,
      std::vector<const Location *>, sourcemeta::core::WeakPointer::Hasher,
      sourcemeta::core::WeakPointer::Comparator>
      pointer_to_location;
  // What a location reaches, asked for by the position of the location
  // itself, which is what tells two of them apart. Whether the context is an
  // orphan is read off that same location, so it says nothing further here
  std::unordered_map<const sourcemeta::core::WeakPointer *, ReachabilityCache>
      reachability;
  std::unordered_map<
      std::reference_wrapper<const sourcemeta::core::WeakPointer>,
      std::vector<const sourcemeta::core::WeakPointer *>,
      sourcemeta::core::WeakPointer::Hasher,
      sourcemeta::core::WeakPointer::Comparator>
      references_by_destination;
  std::unordered_set<
      std::reference_wrapper<const sourcemeta::core::WeakPointer>,
      sourcemeta::core::WeakPointer::Hasher,
      sourcemeta::core::WeakPointer::Comparator>
      location_members_children;
  std::unordered_map<const Location *, std::vector<ReachabilityEdge>>
      reachability_graph;
  std::unordered_map<
      std::reference_wrapper<const sourcemeta::core::WeakPointer>,
      const sourcemeta::core::WeakPointer *,
      sourcemeta::core::WeakPointer::Hasher,
      sourcemeta::core::WeakPointer::Comparator>
      canonical_pointer;
  std::unordered_map<const Location *, const sourcemeta::core::WeakPointer *>
      location_to_canonical;
  // The key that a location is stored under, so that reporting the URI of a
  // pointer does not have to search the locations for the entry it already has
  std::unordered_map<const Location *, const sourcemeta::core::JSON::String *>
      location_to_uri;
  bool standalone{false};
  bool standalone_ignoring_metaschemas{false};
  bool has_dynamic_references{false};

  auto populate_pointer_to_location(const SchemaFrame &frame) -> void;
  auto populate_reference_graph(const SchemaFrame &frame) -> void;
  auto populate_location_members(const SchemaFrame &frame,
                                 const SchemaWalker &walker,
                                 const SchemaResolver &resolver) -> void;
  auto populate_reachability_graph(const SchemaFrame &frame,
                                   const SchemaWalker &walker,
                                   const SchemaResolver &resolver) -> void;
  auto populate_reachability(const SchemaFrame &frame, const Location &base,
                             const SchemaWalker &walker,
                             const SchemaResolver &resolver)
      -> const ReachabilityCache &;
};

SchemaFrame::~SchemaFrame() = default;

SchemaFrame::SchemaFrame(const Mode mode, const sourcemeta::core::JSON &root,
                         const SchemaWalker &walker,
                         const SchemaResolver &resolver,
                         const std::string_view default_dialect,
                         const std::string_view default_id,
                         const SchemaFrame::IdentifierMode identifier_mode,
                         const SchemaFrame::Paths &paths,
                         const std::string_view default_base,
                         const std::uint64_t max_locations)
    : mode_{mode}, cache_{std::make_unique<Cache>()} {
  // This mode reports on a single schema. Framing a wrapper that holds more
  // than one has no single schema to report on, so there is nothing to analyse
  if (this->mode_ == SchemaFrame::Mode::Root && paths.size() != 1) {
    return;
  }
  assert((std::unordered_set<sourcemeta::core::WeakPointer,
                             sourcemeta::core::WeakPointer::Hasher>(
              paths.cbegin(), paths.cend())
              .size() == paths.size()));

  std::vector<InternalEntry> subschema_entries;
  std::unordered_map<sourcemeta::core::WeakPointer, CacheSubschema,
                     PositionHasher>
      subschemas;
  std::unordered_map<sourcemeta::core::WeakPointer,
                     std::vector<sourcemeta::core::JSON::String>,
                     PositionHasher>
      base_uris;
  std::unordered_map<sourcemeta::core::WeakPointer, DialectAtPointer,
                     PositionHasher>
      base_dialects;

  if (!default_base.empty()) {
    // RFC 3986 Section 5.1 defines a base URI as one that carries no
    // fragment, and Section 5.2.2 never consults one, so a base that states a
    // fragment states something that could not mean anything
    //
    //   the base URI ... a fragment component is not part of it
    const sourcemeta::core::URI base{default_base};
    const auto fragment{base.fragment()};
    if (fragment.has_value() && !fragment.value().empty()) {
      throw SchemaFrameError("The base must not contain a non-empty fragment",
                             default_base);
    }

    this->cache_->default_base =
        sourcemeta::core::URI::canonicalize(default_base);
  }

  for (const auto &path : paths) {
    // Passing paths that overlap is undefined behavior. No path should
    // start with another one, else you are doing something wrong
    assert(std::ranges::all_of(paths, [&path](const auto &other) -> bool {
      return path == other || !path.starts_with(other);
    }));

    const auto &schema{sourcemeta::core::get(root, path)};

    // A meta-schema that is embedded in the schema itself takes precedence
    // over what the resolver knows about, as the schema pins the exact
    // meta-schema it is described by. What counts as itself is the schema
    // being analysed rather than whatever document it was pulled out of,
    // since naming a path is what puts everything outside it out of scope
    //
    // What this path has already looked up is remembered separately from what
    // the frame as a whole knows, because another path is as much out of
    // scope as anything else outside this one, and a meta-schema it happens
    // to carry must not stand in for one that is missing here
    std::unordered_map<sourcemeta::core::JSON::String,
                       const sourcemeta::core::JSON *>
        probed_within_path;
    // The callback type fixes the signature, so what this needs from the walk
    // around it can only travel in as a capture
    // NOLINTNEXTLINE(custom-avoid-named-lambda)
    const SchemaResolver effective_resolver{
        [&schema, &resolver, &probed_within_path,
         this](const std::string_view identifier) -> SchemaResolverResult {
          const sourcemeta::core::JSON::String key{identifier};
          const auto hit{probed_within_path.find(key)};
          if (hit != probed_within_path.cend()) {
            return *hit->second;
          }

          const auto *match{
              sourcemeta::core::metaschema_try_embedded(schema, key, resolver)};
          if (match) {
            probed_within_path.emplace(key, match);
            this->cache_->probed_metaschemas.emplace(key, match);
            return *match;
          }

          return resolver(identifier);
        }};

    const auto root_base_dialect{sourcemeta::core::base_dialect(
        schema, effective_resolver, default_dialect)};
    if (!root_base_dialect.has_value()) {
      throw SchemaUnknownBaseDialectError();
    }

    // If we are dealing with nested schemas, then by definition
    // the root has no identifier
    // This mode analyses a single schema, which the caller may have pointed
    // at through a container, so its identifier is the one we report
    std::optional<sourcemeta::core::JSON::String> root_id{std::nullopt};
    bool root_declares_anchor{false};
    if (path.empty() || this->mode_ == SchemaFrame::Mode::Root) {
      auto declared_id{sourcemeta::core::identify(
          schema, root_base_dialect.value(), std::string_view{})};
      if (!identifier_counts(schema, declared_id,
                             sourcemeta::core::dialect(schema, default_dialect),
                             root_base_dialect.value(), effective_resolver,
                             walker)) {
        declared_id = {};
      }

      // Before 2019-09 an identifier that consists of nothing but a fragment
      // names the schema it sits on rather than declaring a resource of its
      // own, so the schema goes by whatever name the caller gave it, if any,
      // and we take care of the fragment as an anchor further down, just like
      // we do for every other subschema
      //
      //   To specify such a subschema identifier, the "$id" keyword is set to
      //   a URI reference with a plain name fragment (not a JSON Pointer
      //   fragment).
      //
      // See
      // https://json-schema.org/draft-07/draft-handrews-json-schema-01#rfc.section.8.2.3
      root_declares_anchor = !declared_id.empty() &&
                             supports_id_anchors(root_base_dialect.value()) &&
                             declared_id.starts_with('#');
      if (root_declares_anchor) {
        // The mode that reports on a single schema never walks the document,
        // so the anchor that this declares is held to the rules of its dialect
        // here rather than wherever every other anchor of the document is
        if (requires_plain_name_anchors(root_base_dialect.value())) {
          if (!is_valid_anchor(declared_id.substr(1))) {
            throw SchemaKeywordError(
                "Invalid anchor value",
                sourcemeta::core::id_keyword(root_base_dialect.value()).name,
                declared_id);
          }
        } else if (!sourcemeta::core::URI::is_uri_reference(declared_id)) {
          throw SchemaKeywordError(
              "The identifier is not a valid URI",
              sourcemeta::core::id_keyword(root_base_dialect.value()).name,
              declared_id);
        }
      }

      // An identifier that names an anchor of the document introduces no
      // resource, and neither does one the document never declared, which
      // leaves the name the caller gave it as the one it answers to
      const auto takes_the_name_it_was_given{root_declares_anchor ||
                                             declared_id.empty()};
      const auto maybe_id{takes_the_name_it_was_given ? default_id
                                                      : declared_id};
      if (!maybe_id.empty()) {
        try {
          root_id = canonicalize_identifier(maybe_id, default_base);
        } catch (const sourcemeta::core::URIParseError &) {
          throw SchemaKeywordError(
              "The identifier is not a valid URI",
              sourcemeta::core::id_keyword(root_base_dialect.value()).name,
              maybe_id);
        }

        this->root_ = root_id.value();
      }
    }

    const std::string_view root_dialect{
        sourcemeta::core::dialect(schema, default_dialect)};
    assert(!root_dialect.empty());

    // If the top-level schema has a specific identifier but the user
    // passes a different default identifier, then the schema is by
    // definition known by two names, and we should handle that accordingly
    const bool has_explicit_different_id{
        identifier_mode == SchemaFrame::IdentifierMode::Additional &&
        root_id.has_value() && !default_id.empty() &&
        root_id.value() != canonicalize_identifier(default_id, default_base)};
    sourcemeta::core::JSON::String default_id_canonical;
    if (has_explicit_different_id) {
      default_id_canonical = canonicalize_identifier(default_id, default_base);
      // Borrow `this->root_` as the base for now, as the location that owns
      // that URI does not exist yet. We re-point this entry at that location
      // key once the traversal below is done
      store(this->locations_, max_locations, SchemaReferenceType::Static,
            SchemaFrame::LocationType::Resource, default_id_canonical,
            this->root_, path, path.size(), root_dialect,
            root_base_dialect.value(), std::nullopt, false, false);

      base_uris.insert({path, {root_id.value(), default_id_canonical}});
    }

    // RFC 3986 Section 5.1 orders the bases that the top of a document goes
    // by, and a reference resolves against the first of them. Whatever the
    // document carries within it comes first, and the base it was retrieved
    // from comes last, that being what a relative name of the document
    // resolved against to begin with. The base belongs to the top of the
    // document rather than to each path, as stating it at a path would
    // instead make that path a resource, addressing what sits under it from
    // there rather than from the top of the document, which is what an
    // identifier does and what this deliberately does not
    if (!this->cache_->default_base.empty()) {
      std::vector<sourcemeta::core::JSON::String> root_bases;
      if (root_id.has_value() && path.empty()) {
        root_bases.push_back(root_id.value());
        if (has_explicit_different_id) {
          root_bases.push_back(default_id_canonical);
        }
      }

      // A document retrieved from where it says it is has the base it
      // declares and the base it came from be one and the same URI, and a
      // resource registered once from each of them would be registered twice
      if (std::ranges::find(root_bases, this->cache_->default_base) ==
          root_bases.cend()) {
        root_bases.push_back(this->cache_->default_base);
      }

      base_uris.insert_or_assign(sourcemeta::core::EMPTY_WEAK_POINTER,
                                 std::move(root_bases));
    }

    if (this->mode_ == SchemaFrame::Mode::Root) {
      register_root_location(schema, path, resolver, root_base_dialect,
                             root_dialect, root_id, max_locations,
                             this->locations_, this->cache_->default_base,
                             this->cache_->probed_metaschemas);
      continue;
    }

    std::vector<std::size_t> current_subschema_entries;
    collect_subschema_entries(schema, path, walker, resolver,
                              effective_resolver, default_dialect,
                              root_declares_anchor, root_id, subschema_entries,
                              current_subschema_entries, subschemas,
                              base_dialects, this->cache_->probed_metaschemas);

    register_subschema_entries(
        subschema_entries, current_subschema_entries, base_uris, root_id,
        has_explicit_different_id, max_locations, this->mode_, this->locations_,
        this->references_, this->cache_->bases, this->cache_->default_base,
        default_id_canonical);

    // It is important for the loop that follows to assume a specific ordering
    // where smaller pointers (by number of tokens) are scanned first.
    std::vector<sourcemeta::core::WeakPointer> pointers;
    if (this->mode_ == SchemaFrame::Mode::Pointers) {
      for (const auto &weak_pointer : sourcemeta::core::PointerWalker{schema}) {
        pointers.push_back(path.concat(weak_pointer));
      }
    } else {
      // Every other mode goes by the subschemas that the traversal above
      // already found here, so walking each JSON Pointer of the document only
      // to throw almost all of them away would make what framing costs follow
      // the size of the document rather than how much of it is a schema
      pointers.reserve(current_subschema_entries.size());
      for (const auto &entry_index : current_subschema_entries) {
        pointers.push_back(subschema_entries[entry_index].common.pointer);
      }
    }

    std::ranges::sort(pointers, std::less<>());

    // Pre-compute every possible pointer to the schema
    register_pointer_locations(pointers, base_uris, base_dialects, subschemas,
                               max_locations, this->locations_,
                               this->cache_->bases, this->cache_->default_base);

    // The entry above borrowed `this->root_` as its base. Re-point it at the
    // location that owns that URI, so that no location ends up with a view
    // into a member of this class
    if (has_explicit_different_id) {
      // The name the caller gave the document took a location of its own
      // before the traversal, and the name the document gives itself took one
      // during it, so both are there to be found
      const auto alias{this->locations_.find(
          {SchemaReferenceType::Static, default_id_canonical})};
      const auto canonical{
          this->locations_.find({SchemaReferenceType::Static, this->root_})};
      assert(alias != this->locations_.cend());
      assert(canonical != this->locations_.cend());
      alias->second.base = canonical->first.second;
    }
  }

  if (this->mode_ < SchemaFrame::Mode::References) {
    return;
  }

  // Resolve references after all framing was performed
  for (const auto &entry : subschema_entries) {
    if (!entry.common.subschema.get().is_object()) {
      continue;
    }

    const auto nearest_bases{find_nearest_bases<sourcemeta::core::JSON::String>(
        base_uris, entry.common.pointer,
        entry.id ? std::optional<std::string_view>{*entry.id} : std::nullopt)};
    resolve_ref(entry, nearest_bases.first, this->references_);
    resolve_recursive_ref(entry, nearest_bases.first, this->locations_,
                          this->references_);
    resolve_dynamic_ref(entry, nearest_bases.first, this->locations_,
                        this->references_);
  }

  // A reference may target a place that the walker never descends into, like
  // a keyword value or a container that a top-level `$ref` overrides. Those
  // have no location of their own outside of
  // sourcemeta::core::SchemaFrame::Mode::Pointers, so materialise one for
  // each, which costs an entry per reference rather than one per pointer of
  // the analysed document
  if (this->mode_ < SchemaFrame::Mode::Pointers) {
    materialise_reference_locations(
        root, base_uris, base_dialects, subschemas, max_locations,
        this->locations_, this->references_, this->reference_pointers_, paths,
        this->cache_->default_base, this->cache_->bases);
  }

  // A schema is standalone if all references can be resolved within itself,
  // and there are two readings of that worth telling apart, both of which
  // come out of this one pass.
  //
  // The first never asks the document to carry a dialect this library already
  // comes with, as naming one of those asks nothing of whoever reads it. Any
  // other dialect counts like every other destination, because a reader that
  // does not have it cannot tell what the schema means without fetching it.
  //
  // The second sets dialects aside altogether, which is what a caller that
  // only resolves references between schemas needs to know, as the dialect is
  // not something it was going to resolve either way
  this->cache_->standalone = true;
  this->cache_->standalone_ignoring_metaschemas = true;
  for (const auto &reference : this->references_) {
    assert(!reference.first.second.empty());
    assert(reference.first.second.back().is_property());
    // A dynamic location answers to a URI that a static one answers to as
    // well, for the reason the lookup of a location by URI reads out, so
    // asking after the static one is asking after either
    assert(!this->locations_.contains(
               {SchemaReferenceType::Dynamic, reference.second.destination}) ||
           this->locations_.contains(
               {SchemaReferenceType::Static, reference.second.destination}));
    if (this->locations_.contains(
            {SchemaReferenceType::Static, reference.second.destination})) {
      continue;
    }

    if (reference.first.second.back().to_property() == "$schema") {
      this->cache_->standalone =
          this->cache_->standalone &&
          sourcemeta::core::schema_is_known(reference.second.destination);
      continue;
    }

    this->cache_->standalone = false;
    this->cache_->standalone_ignoring_metaschemas = false;
    break;
  }

  // Whether a lone destination can stand for a dynamic reference turns on
  // seeing every anchor the schema could reach, which is a question about the
  // references between schemas. A dialect the document does not carry
  // contributes no anchor of its own, so it has no say here
  if (this->cache_->standalone_ignoring_metaschemas) {
    resolve_dynamic_anchors(this->locations_, this->references_);
  }

  // Only meaningful once the rewrite above has settled, as that is what
  // decides whether a dynamic reference stays dynamic at all
  this->cache_->has_dynamic_references =
      std::ranges::any_of(this->references_, [](const auto &reference) -> bool {
        return reference.first.first == SchemaReferenceType::Dynamic;
      });
}

auto SchemaFrame::root_location() const
    -> std::optional<std::reference_wrapper<const Location>> {
  const auto result{this->traverse(this->root_)};
  if (result.has_value()) {
    return result;
  }

  // A document that declares no identifier is addressed by the base it was
  // retrieved from rather than by nothing at all, and where that lands
  // depends on the mode, so look the document up by where it sits
  return this->traverse(sourcemeta::core::EMPTY_WEAK_POINTER);
}

auto SchemaFrame::metaschema(const SchemaResolver &resolver) const
    -> const sourcemeta::core::JSON & {
  const auto location{this->root_location()};
  if (!location.has_value()) {
    throw SchemaFrameError("The schema has no root location", this->root_);
  }

  // A frame cannot be built unless the dialect of the document settles to a
  // base dialect that is known, so the location this reads has one
  const auto &dialect{location.value().get().dialect};
  assert(!dialect.empty());

  const auto embedded{this->cache_->probed_metaschemas.find(
      sourcemeta::core::JSON::String{dialect})};
  if (embedded != this->cache_->probed_metaschemas.cend()) {
    return *embedded->second;
  }

  auto result{resolver(dialect)};
  if (!result.has_value()) {
    if (sourcemeta::core::URI{sourcemeta::core::JSON::String{dialect}}
            .is_relative()) {
      throw SchemaRelativeMetaschemaResolutionError{dialect};
    }

    throw SchemaResolutionError("Could not resolve the metaschema of the "
                                "schema",
                                dialect);
  }

  return this->cache_->metaschemas
      .emplace(sourcemeta::core::JSON::String{dialect},
               std::move(result).to_owned())
      .first->second;
}

auto SchemaFrame::reference(const SchemaReferenceType type,
                            const sourcemeta::core::WeakPointer &pointer) const
    -> std::optional<std::reference_wrapper<const Reference>> {
  const auto result{this->references_.find({type, pointer})};
  if (result != this->references_.cend()) {
    return result->second;
  }

  return std::nullopt;
}

auto SchemaFrame::location(const SchemaReferenceType type,
                           const std::string_view uri) const
    -> std::optional<std::reference_wrapper<const Location>> {
  const sourcemeta::core::JSON::String uri_string{uri};
  const auto result{this->locations_.find({type, uri_string})};
  if (result != this->locations_.cend()) {
    return result->second;
  }

  // A URI is settled the same way whichever kind of location it is asked
  // for, as the kind narrows which places answer rather than how the name of
  // a place is spelled
  const auto canonical{other_spelling(uri_string)};
  if (!canonical.has_value()) {
    return std::nullopt;
  }

  const auto canonical_result{this->locations_.find({type, canonical.value()})};
  if (canonical_result != this->locations_.cend()) {
    return canonical_result->second;
  }

  return std::nullopt;
}

auto SchemaFrame::location_count() const noexcept -> std::size_t {
  return this->locations_.size();
}

auto SchemaFrame::reference_count() const noexcept -> std::size_t {
  return this->references_.size();
}

auto SchemaFrame::has_dynamic_references() const noexcept -> bool {
  return this->cache_->has_dynamic_references;
}

auto SchemaFrame::standalone() const noexcept -> bool {
  return this->cache_->standalone;
}

auto SchemaFrame::standalone_ignoring_metaschemas() const noexcept -> bool {
  return this->cache_->standalone_ignoring_metaschemas;
}

auto SchemaFrame::root() const noexcept
    -> const sourcemeta::core::JSON::String & {
  return this->root_;
}

auto SchemaFrame::vocabularies(const Location &location,
                               const SchemaResolver &resolver) const
    -> const SchemaVocabularies & {
  for (const auto &entry : this->cache_->vocabularies) {
    if (std::get<0>(entry) == location.base_dialect &&
        std::get<1>(entry) == location.dialect) {
      return std::get<2>(entry);
    }
  }

  if (this->cache_->probed_metaschemas.empty()) {
    return std::get<2>(this->cache_->vocabularies.emplace_back(
        location.base_dialect, location.dialect,
        sourcemeta::core::vocabularies(resolver, location.base_dialect,
                                       location.dialect)));
  }

  // Meta-schemas embedded in the analysed document take precedence
  // over what the caller's resolver knows about
  return std::get<2>(this->cache_->vocabularies.emplace_back(
      location.base_dialect, location.dialect,
      sourcemeta::core::vocabularies(
          [this, &resolver](
              const std::string_view identifier) -> SchemaResolverResult {
            const auto hit{this->cache_->probed_metaschemas.find(
                sourcemeta::core::JSON::String{identifier})};
            if (hit != this->cache_->probed_metaschemas.cend()) {
              return *hit->second;
            }

            return resolver(identifier);
          },
          location.base_dialect, location.dialect)));
}

auto SchemaFrame::uri(
    const Location &location,
    const sourcemeta::core::WeakPointer &relative_schema_location) const
    -> sourcemeta::core::JSON::String {
  // An empty base leaves an empty fragment in place, which recomposes to a
  // lone number sign, while the names this frame files its places under drop
  // it. Without settling the two the name built here never matches the one
  // the place was filed as
  return sourcemeta::core::to_uri(
             this->relative_instance_location(location).concat(
                 relative_schema_location),
             location.base)
      .canonicalize()
      .recompose();
}

auto SchemaFrame::traverse(
    const Location &location,
    const sourcemeta::core::WeakPointer &relative_schema_location) const
    -> std::optional<std::reference_wrapper<const Location>> {
  return this->traverse(this->uri(location, relative_schema_location));
}

auto SchemaFrame::traverse(const std::string_view uri) const
    -> std::optional<std::reference_wrapper<const Location>> {
  const sourcemeta::core::JSON::String uri_string{uri};
  const auto direct{locate(this->locations_, uri_string)};
  if (direct.has_value()) {
    return direct;
  }

  // A URI that reaches here spelled any other way names what a reference
  // spelled identically would reach
  const auto canonical{other_spelling(uri_string)};
  if (!canonical.has_value()) {
    return std::nullopt;
  }

  return locate(this->locations_, canonical.value());
}

auto SchemaFrame::traverse(const sourcemeta::core::WeakPointer &pointer) const
    -> std::optional<std::reference_wrapper<const Location>> {
  this->cache_->populate_pointer_to_location(*this);
  const auto iterator{
      this->cache_->pointer_to_location.find(std::cref(pointer))};
  if (iterator == this->cache_->pointer_to_location.cend()) {
    return std::nullopt;
  }

  // A pointer reaches this map by a location being added under it, and none is
  // ever taken back out, so one that is there holds at least one
  assert(!iterator->second.empty());

  return *iterator->second.front();
}

auto SchemaFrame::traverse(const sourcemeta::core::WeakPointer &pointer,
                           const LocationType type) const
    -> std::optional<std::reference_wrapper<const Location>> {
  this->cache_->populate_pointer_to_location(*this);
  const auto iterator{
      this->cache_->pointer_to_location.find(std::cref(pointer))};
  if (iterator == this->cache_->pointer_to_location.cend()) {
    return std::nullopt;
  }

  for (const auto *location : iterator->second) {
    if (location->type == type) {
      return *location;
    }
  }

  return std::nullopt;
}

auto SchemaFrame::uri(const sourcemeta::core::WeakPointer &pointer) const
    -> std::optional<
        std::reference_wrapper<const sourcemeta::core::JSON::String>> {
  this->cache_->populate_pointer_to_location(*this);
  const auto iterator{
      this->cache_->pointer_to_location.find(std::cref(pointer))};
  if (iterator == this->cache_->pointer_to_location.cend()) {
    return std::nullopt;
  }

  const Location *best{nullptr};
  for (const auto *location : iterator->second) {
    if (best == nullptr || location->type < best->type) {
      best = location;
    }
  }

  // A pointer reaches that map by a location being added under it, so the
  // search above has at least one to settle on, and a URI was recorded for
  // every location of this frame
  assert(best != nullptr);
  const auto match{this->cache_->location_to_uri.find(best)};
  assert(match != this->cache_->location_to_uri.cend());
  return *match->second;
}

auto SchemaFrame::dereference(
    const Location &location,
    const sourcemeta::core::WeakPointer &relative_schema_location) const
    -> std::pair<SchemaReferenceType,
                 std::optional<std::reference_wrapper<const Location>>> {
  const auto effective_location{
      location.pointer.concat(relative_schema_location)};
  const auto maybe_reference_entry{this->references_.find(
      {SchemaReferenceType::Static, effective_location})};
  if (maybe_reference_entry == this->references_.cend()) {
    // If static dereferencing failed but we know the reference
    // is dynamic, then report so, but without a location, as by
    // definition we can't know the destination until at runtime
    if (this->references_.contains(
            {SchemaReferenceType::Dynamic, effective_location})) {
      return {SchemaReferenceType::Dynamic, std::nullopt};
    }

    return {SchemaReferenceType::Static, std::nullopt};
  }

  const auto destination{
      this->locations_.find({SchemaReferenceType::Static,
                             maybe_reference_entry->second.destination})};
  assert(destination != this->locations_.cend());
  return {SchemaReferenceType::Static, destination->second};
}

auto SchemaFrame::has_references_to(
    const sourcemeta::core::WeakPointer &pointer) const -> bool {
  for (const auto &reference : this->references_) {
    assert(!reference.first.second.empty());
    assert(reference.first.second.back().is_property());

    if (reference.first.first == SchemaReferenceType::Static) {
      const auto match{this->locations_.find(
          {reference.first.first, reference.second.destination})};
      if (match != this->locations_.cend() &&
          match->second.pointer == pointer) {
        return true;
      }
    } else {
      for (const auto &location : this->locations_) {
        if ((location.second.type == LocationType::Anchor &&
             location.first.first == SchemaReferenceType::Dynamic &&
             location.second.pointer == pointer) &&
            reference_seeks_anchor(reference.second, location.first.second)) {
          return true;
        }
      }
    }
  }

  return false;
}

auto SchemaFrame::has_references_through(
    const sourcemeta::core::WeakPointer &pointer) const -> bool {
  for (const auto &reference : this->references_) {
    assert(!reference.first.second.empty());
    assert(reference.first.second.back().is_property());

    if (reference.first.first == SchemaReferenceType::Static) {
      const auto match{this->locations_.find(
          {reference.first.first, reference.second.destination})};
      if (match != this->locations_.cend() &&
          match->second.pointer.starts_with(pointer)) {
        return true;
      }
    } else {
      for (const auto &location : this->locations_) {
        if ((location.second.type == LocationType::Anchor &&
             location.first.first == SchemaReferenceType::Dynamic &&
             location.second.pointer.starts_with(pointer)) &&
            reference_seeks_anchor(reference.second, location.first.second)) {
          return true;
        }
      }
    }
  }

  return false;
}

auto SchemaFrame::has_references_through(
    const sourcemeta::core::WeakPointer &pointer,
    const sourcemeta::core::WeakPointer::Token &tail) const -> bool {
  assert(tail.is_property());
  for (const auto &reference : this->references_) {
    assert(!reference.first.second.empty());
    assert(reference.first.second.back().is_property());

    if (reference.first.first == SchemaReferenceType::Static) {
      const auto match{this->locations_.find(
          {reference.first.first, reference.second.destination})};
      if (match != this->locations_.cend() &&
          match->second.pointer.starts_with(pointer, tail.to_property())) {
        return true;
      }
    } else {
      for (const auto &location : this->locations_) {
        if ((location.second.type == LocationType::Anchor &&
             location.first.first == SchemaReferenceType::Dynamic &&
             location.second.pointer.starts_with(pointer,
                                                 tail.to_property())) &&
            reference_seeks_anchor(reference.second, location.first.second)) {
          return true;
        }
      }
    }
  }

  return false;
}

auto SchemaFrame::relative_instance_location(const Location &location) const
    -> sourcemeta::core::WeakPointer {
  return location.pointer.slice(location.relative_pointer);
}

auto SchemaFrame::Cache::populate_pointer_to_location(const SchemaFrame &frame)
    -> void {
  if (!this->pointer_to_location.empty()) {
    return;
  }

  this->pointer_to_location.reserve(frame.locations_.size());
  this->location_to_uri.reserve(frame.locations_.size());
  for (const auto &entry : frame.locations_) {
    this->pointer_to_location[std::cref(entry.second.pointer)].push_back(
        &entry.second);
    this->location_to_uri.emplace(&entry.second, &entry.first.second);
  }
}

auto SchemaFrame::Cache::populate_location_members(
    const SchemaFrame &frame, const SchemaWalker &walker,
    const SchemaResolver &resolver) -> void {
  // The graph that reaches this is built once and answers for every question
  // after, so this is only ever reached with nothing built yet
  assert(this->location_members_children.empty());

  this->populate_pointer_to_location(frame);

  for (const auto &entry : frame.locations_) {
    if (entry.second.type != LocationType::Subschema) {
      continue;
    }
    if (!entry.second.parent.has_value()) {
      continue;
    }
    const auto &parent_pointer{entry.second.parent.value()};
    const auto relative{entry.second.pointer.slice(parent_pointer.size())};
    // A subschema sits where a keyword of the schema enclosing it put it, so
    // what its pointer holds past that schema opens with the keyword itself
    assert(!relative.empty());
    assert(relative.at(0).is_property());
    // The parent of a subschema is the schema enclosing it, which framing
    // reported as a location of its own before this reads any of them
    const auto parent_location{frame.traverse(parent_pointer)};
    assert(parent_location.has_value());
    const auto &vocabs{frame.vocabularies(parent_location->get(), resolver)};
    const auto &keyword_result{walker(relative.at(0).to_property(), vocabs)};
    if (keyword_result.type == SchemaKeywordType::LocationMembers) {
      this->location_members_children.insert(std::cref(entry.second.pointer));
    }
  }
}

auto SchemaFrame::Cache::populate_reference_graph(const SchemaFrame &frame)
    -> void {
  assert(this->references_by_destination.empty());

  std::unordered_map<std::string_view,
                     std::vector<const sourcemeta::core::WeakPointer *>>
      dynamic_anchors_by_fragment;
  for (const auto &location : frame.locations_) {
    if (location.first.first == SchemaReferenceType::Dynamic) {
      assert(location.second.type == LocationType::Anchor);
      const auto &uri{location.first.second};
      const auto hash_pos{uri.rfind('#')};
      if (hash_pos != std::string::npos) {
        std::string_view fragment{uri.data() + hash_pos + 1,
                                  uri.size() - hash_pos - 1};
        dynamic_anchors_by_fragment[fragment].push_back(
            &location.second.pointer);
      }
    }
  }

  std::vector<std::pair<const sourcemeta::core::WeakPointer *,
                        const sourcemeta::core::WeakPointer *>>
      reference_destinations;
  reference_destinations.reserve(frame.references_.size());

  for (const auto &reference : frame.references_) {
    // A reference is written down at the keyword that makes it, so what names
    // it always holds that keyword as its last token
    const auto &source_pointer{reference.first.second};
    assert(!source_pointer.empty());

    if (reference.first.first == SchemaReferenceType::Dynamic &&
        reference.second.fragment.has_value()) {
      const auto &fragment{reference.second.fragment.value()};
      const auto match{dynamic_anchors_by_fragment.find(fragment)};
      if (match != dynamic_anchors_by_fragment.cend()) {
        for (const auto *destination_pointer : match->second) {
          reference_destinations.emplace_back(&source_pointer,
                                              destination_pointer);
        }
      }

      continue;
    }

    const auto destination_location{frame.locations_.find(
        {SchemaReferenceType::Static, reference.second.destination})};
    if (destination_location != frame.locations_.cend()) {
      reference_destinations.emplace_back(
          &source_pointer, &destination_location->second.pointer);
    }
  }

  for (const auto &[source, destination] : reference_destinations) {
    this->references_by_destination[std::cref(*destination)].push_back(source);
  }
}

auto SchemaFrame::Cache::populate_reachability_graph(
    const SchemaFrame &frame, const SchemaWalker &walker,
    const SchemaResolver &resolver) -> void {
  if (!this->reachability_graph.empty()) {
    return;
  }

  this->populate_pointer_to_location(frame);
  this->populate_location_members(frame, walker, resolver);
  this->populate_reference_graph(frame);

  // Containment edges go from the enclosing subschema straight to what it
  // encloses, rather than hopping through the location of every keyword in
  // between. Both reach the same set, but this one holds even when the frame
  // did not register a location for each of those intermediate keywords
  for (const auto &entry : frame.locations_) {
    if (!entry.second.parent.has_value()) {
      continue;
    }

    // The parent of a location is the schema enclosing it, which framing
    // reported as a location of its own, and the map above was built by taking
    // every one of them
    const auto parent_iterator{
        this->pointer_to_location.find(std::cref(entry.second.parent.value()))};
    assert(parent_iterator != this->pointer_to_location.end());

    for (const Location *parent_location : parent_iterator->second) {
      this->reachability_graph[parent_location].push_back(
          ReachabilityEdge{.target = &entry.second,
                           .orphan_context_only = entry.second.orphan,
                           .is_reference = false});
    }
  }

  for (const auto &[destination_reference, sources] :
       this->references_by_destination) {
    // Where a reference resolves is the pointer of a location, which is what
    // the destinations were gathered from, and taking one location at a time
    // is what leaves every entry of the map holding at least one
    auto destination_locations_iterator =
        this->pointer_to_location.find(destination_reference);
    assert(destination_locations_iterator != this->pointer_to_location.end());
    assert(!destination_locations_iterator->second.empty());

    const Location *destination_location{nullptr};
    for (const auto *location : destination_locations_iterator->second) {
      if (location->type != LocationType::Pointer) {
        destination_location = location;
        break;
      }
    }

    if (destination_location == nullptr) {
      destination_location = destination_locations_iterator->second.front();
    }

    for (const auto *source_pointer : sources) {
      // What a reference is written at holds the keyword making it, so taking
      // that keyword off names the schema that made it, which is a location
      assert(!source_pointer->empty());
      const auto source_parent_pointer{source_pointer->initial()};
      auto source_parent_iterator =
          this->pointer_to_location.find(std::cref(source_parent_pointer));
      assert(source_parent_iterator != this->pointer_to_location.end());

      for (const Location *source_parent_location :
           source_parent_iterator->second) {
        this->reachability_graph[source_parent_location].push_back(
            ReachabilityEdge{.target = destination_location,
                             .orphan_context_only = false,
                             .is_reference = true});
      }
    }
  }

  for (const auto &entry : frame.locations_) {
    auto result = this->canonical_pointer.emplace(
        std::cref(entry.second.pointer), &entry.second.pointer);
    this->location_to_canonical[&entry.second] =
        result.second ? &entry.second.pointer : result.first->second;
  }
}

auto SchemaFrame::Cache::populate_reachability(const SchemaFrame &frame,
                                               const Location &base,
                                               const SchemaWalker &walker,
                                               const SchemaResolver &resolver)
    -> const ReachabilityCache & {
  const auto *key{&base.pointer};
  auto cache_iterator = this->reachability.find(key);
  if (cache_iterator != this->reachability.end()) {
    return cache_iterator->second;
  }

  auto &cache = this->reachability[key];
  this->populate_reachability_graph(frame, walker, resolver);

  const Location *base_location{&base};
  std::vector<const Location *> queue;
  std::unordered_set<const Location *> visited;

  queue.push_back(base_location);
  visited.insert(base_location);
  // Every location of the frame was paired with a canonical pointer just
  // above, and both the base this starts from and the targets it reaches are
  // locations of the frame
  auto base_canonical_iterator =
      this->location_to_canonical.find(base_location);
  assert(base_canonical_iterator != this->location_to_canonical.end());
  cache.emplace(base_canonical_iterator->second);

  std::size_t queue_index{0};
  while (queue_index < queue.size()) {
    const Location *current = queue[queue_index++];

    auto edges_iterator = this->reachability_graph.find(current);
    if (edges_iterator == this->reachability_graph.end()) {
      continue;
    }

    for (const auto &edge : edges_iterator->second) {
      if (visited.contains(edge.target)) {
        continue;
      }

      if (edge.orphan_context_only && !base.orphan && !current->orphan) {
        continue;
      }

      // An edge that is no reference joins a schema to what sits inside it,
      // so where the target is an entry of a place the dialect reserves for
      // names, the keyword holding it sits under the schema this is standing
      // on
      if (!edge.is_reference && edge.orphan_context_only) {
        auto target_iterator = this->location_members_children.find(
            std::cref(edge.target->pointer));
        if (target_iterator != this->location_members_children.end()) {
          assert(edge.target->pointer.initial().starts_with(current->pointer));
          continue;
        }
      }

      visited.insert(edge.target);
      queue.push_back(edge.target);

      auto target_canonical_iterator =
          this->location_to_canonical.find(edge.target);
      assert(target_canonical_iterator != this->location_to_canonical.end());
      cache.emplace(target_canonical_iterator->second);
    }
  }

  return cache;
}

auto SchemaFrame::is_reachable(const Location &base, const Location &location,
                               const SchemaWalker &walker,
                               const SchemaResolver &resolver) const -> bool {
  assert(location.type != LocationType::Pointer);
  const auto &cache{
      this->cache_->populate_reachability(*this, base, walker, resolver)};
  // The question is about a location of this frame, as the assertion above
  // already holds the caller to, and the reading built just now took every one
  // of them
  auto canonical_iterator = this->cache_->location_to_canonical.find(&location);
  assert(canonical_iterator != this->cache_->location_to_canonical.end());
  return cache.contains(canonical_iterator->second);
}

} // namespace sourcemeta::core

#undef SOURCEMETA_CORE_JSONSCHEMA_LOCATION_SUBSCHEMA
#undef SOURCEMETA_CORE_JSONSCHEMA_MODE_POINTERS
#undef SOURCEMETA_CORE_JSONSCHEMA_REFERENCE_DYNAMIC
