#include <sourcemeta/blaze/canonicalizer.h>
#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonpointer.h>
#include <sourcemeta/core/jsonschema.h>
#include <sourcemeta/core/uri.h>

#include "schema_helpers.h"

#include <algorithm> // std::sort, std::unique, std::ranges::contains,
// std::ranges::none_of, std::ranges::sort,
// std::ranges::find, std::ranges::find_if,
// std::ranges::any_of
#include <array>         // std::array
#include <bit>           // std::popcount
#include <cassert>       // assert
#include <cmath>         // std::floor, std::ceil, std::isfinite
#include <concepts>      // std::derived_from
#include <cstddef>       // std::size_t
#include <functional>    // std::cref, std::reference_wrapper
#include <limits>        // std::numeric_limits
#include <map>           // std::map
#include <memory>        // std::make_unique, std::unique_ptr
#include <optional>      // std::optional, std::nullopt
#include <set>           // std::set
#include <string>        // std::string
#include <string_view>   // std::string_view
#include <tuple>         // std::tuple
#include <type_traits>   // std::is_same_v, std::true_type
#include <unordered_map> // std::unordered_map
#include <unordered_set> // std::unordered_set
#include <utility>       // std::move, std::to_underlying
#include <vector>        // std::vector

namespace sourcemeta::blaze {

using namespace sourcemeta::core;

namespace {

#include "rule.h"

using Rule = std::tuple<std::unique_ptr<SchemaTransformRule>, bool>;

/// Construct a rule entry for the given rule type
template <std::derived_from<SchemaTransformRule> T>
[[nodiscard]] auto make_rule() -> Rule {
  return {std::make_unique<T>(),
          std::is_same_v<typename T::reframe_after_transform, std::true_type>};
}

/// Whether the given pointer still holds the reference it held before a rule
/// ran, which is what tells a reference that stayed where it was from one the
/// rule moved elsewhere
auto holds_reference(const sourcemeta::core::JSON &schema,
                     const sourcemeta::core::Pointer &pointer,
                     const sourcemeta::core::JSON::String &original) -> bool {
  const auto *value{sourcemeta::core::try_get(schema, pointer)};
  return value != nullptr && value->is_string() &&
         value->to_string() == original;
}

/// How many times the rules and the lifting that follows them are put to a
/// document before it is taken to have settled
constexpr std::size_t MAXIMUM_ROUNDS{8};

/// Apply the given rules top-down to every subschema until none of them applies
auto apply(const std::vector<Rule> &rules, sourcemeta::core::JSON &schema,
           const sourcemeta::core::SchemaWalker &walker,
           const sourcemeta::core::SchemaResolver &resolver,
           const std::string_view default_dialect = "",
           const std::string_view default_id = "") -> void {
  assert(!rules.empty());

#ifndef NDEBUG
  struct DocumentHasher {
    auto operator()(const core::JSON &document) const noexcept -> std::size_t {
      return document.fast_hash();
    }
  };

  // What a pass does is settled by the document it starts from, so a document
  // the loop has started from before means the rules are undoing one another
  // rather than making progress. Where a rule leaves a subschema is no
  // substitute: an array the rules reorder puts a different subschema under
  // the very same pointer
  std::unordered_set<core::JSON, DocumentHasher> visited_states;
#endif

  std::optional<core::SchemaFrame> frame;

  struct PotentiallyBrokenReference {
    core::Pointer origin;
    core::JSON::String original;
    core::JSON::String destination;
    core::JSON::String fragment;
    core::Pointer target_pointer;
    std::size_t target_relative_pointer;
  };

  std::vector<PotentiallyBrokenReference> potentially_broken_references;

  while (true) {
    if (!frame.has_value()) {
      if (schema.is_boolean()) {
        break;
      }

      frame.emplace(core::SchemaFrame::Mode::References, schema, walker,
                    resolver, default_dialect, default_id,
                    sourcemeta::core::SchemaFrame::IdentifierMode::Fallback);
    }

#ifndef NDEBUG
    const auto unseen{visited_states.emplace(schema).second};
    assert(unseen);
#endif

    std::unordered_set<core::Pointer, core::Pointer::Hasher> visited;
    bool applied{false};

    // Stopping the traversal stands in for the restart that the
    // rules request once they mutate the schema
    [[maybe_unused]] const auto restarted{frame->any_subschema(
        [&](const core::SchemaFrame::Location &location) -> bool {
          const auto [visited_iterator, inserted] =
              visited.insert(core::to_pointer(location.pointer));
          if (!inserted) {
            return false;
          }
          const auto &entry_pointer{*visited_iterator};
          auto &current{core::get(schema, entry_pointer)};
          const auto current_vocabularies{
              frame->vocabularies(location, resolver)};

          for (const auto &[rule, reframe_after_transform] : rules) {
            const auto outcome{rule->condition(current, schema,
                                               current_vocabularies, *frame,
                                               location, walker, resolver)};

            if (!outcome) {
              continue;
            }

            potentially_broken_references.clear();
            frame->for_each_reference([&](const core::SchemaReferenceType,
                                          const core::WeakPointer &origin,
                                          const core::SchemaFrame::Reference
                                              &reference) -> void {
              const auto destination{frame->traverse(reference.destination)};
              if (!destination.has_value() || !reference.fragment.has_value() ||
                  !reference.fragment.value().starts_with('/')) {
                return;
              }

              const auto &target{destination.value().get()};
              potentially_broken_references.push_back(
                  {.origin = core::to_pointer(origin),
                   .original = core::JSON::String{reference.original},
                   .destination = reference.destination,
                   .fragment = core::JSON::String{reference.fragment.value()},
                   .target_pointer = core::to_pointer(target.pointer),
                   .target_relative_pointer = target.relative_pointer});
            });

            rule->transform(current);
            applied = true;

            // A schema the rule leaves as a boolean has nowhere left to
            // say which dialect it is written in, so the frame goes away and
            // the traversal starts over, whether or not the rule asks for the
            // frame to be built again
            if (current.is_boolean()) {
              frame.reset();
              return true;
            }

            if (reframe_after_transform) {
              frame.emplace(
                  core::SchemaFrame::Mode::References, schema, walker, resolver,
                  default_dialect, default_id,
                  sourcemeta::core::SchemaFrame::IdentifierMode::Fallback);
            }

            const auto new_location{
                frame->traverse(core::to_weak_pointer(entry_pointer))};
            assert(new_location.has_value());

            // Fix broken references before re-checking the condition,
            // as the re-check may mutate rule state that rereference needs
            bool references_fixed{false};
            const auto resource_offset{
                new_location.value().get().relative_pointer};
            const auto current_slice{entry_pointer.slice(resource_offset)};
            // A rule answers for the subschema it was given, in the resource
            // that holds it. Both pointers below are relative to that
            // resource, so a target outside it reads as though it sat inside
            // this subschema, and the rule would move a reference that nothing
            // here touched. A subschema that names itself is a resource of its
            // own, so a target within one that the rule did move still belongs
            // to the rule, which is why this asks whether the target sits
            // under the resource rather than whether it names the same one
            const auto current_resource{
                entry_pointer.slice(0, resource_offset)};
            // Whether a reference still says what it said is the rule's to
            // answer rather than the document's. A pointer whose last token is
            // an array position still resolves after the entry it named is
            // taken away, only to something else, and nothing the document
            // holds afterwards tells the two apart
            for (const auto &saved_reference : potentially_broken_references) {
              const auto target_resource{saved_reference.target_pointer.slice(
                  0, saved_reference.target_relative_pointer)};
              // A reference whose fragment spells the target's whole pointer
              // is written in the coordinates of the resource the rule works
              // in, so following it into a resource nested there reads it the
              // way it was written. One that spells less than that is resolved
              // against the nested resource's own base, where the same
              // pointer means somewhere else entirely
              const auto reaches_by_root_pointer{
                  saved_reference.fragment ==
                  core::to_string(saved_reference.target_pointer)};
              if (target_resource != current_resource &&
                  !(reaches_by_root_pointer &&
                    target_resource.starts_with(current_resource))) {
                continue;
              }

              // If the origin was also relocated, resolve its new location.
              // Whether it was is a question about the reference itself rather
              // than about the container it sat in: a rule that moves a
              // subschema out of a keyword can leave something else behind
              // under the very same pointer
              auto effective_origin{saved_reference.origin};
              if (!holds_reference(schema, saved_reference.origin,
                                   saved_reference.original)) {
                const auto new_origin{rule->rereference(
                    saved_reference.destination, saved_reference.origin,
                    saved_reference.origin.slice(resource_offset),
                    current_slice)};
                if (!new_origin.has_value()) {
                  continue;
                }
                effective_origin =
                    saved_reference.origin.slice(0, resource_offset)
                        .concat(new_origin.value());
                if (!holds_reference(schema, effective_origin,
                                     saved_reference.original)) {
                  continue;
                }
              }

              const auto new_relative{rule->rereference(
                  saved_reference.destination, saved_reference.origin,
                  saved_reference.target_pointer.slice(resource_offset),
                  current_slice)};
              if (!new_relative.has_value()) {
                continue;
              }
              const auto new_fragment{
                  saved_reference.fragment ==
                          core::to_string(saved_reference.target_pointer)
                      ? current_resource.concat(new_relative.value())
                      : new_relative.value()};

              core::URI original{saved_reference.original};
              // The pointer is the literal text of the fragment rather than
              // its spelling in a URI, so a token that already reads as an
              // escape sequence must not be handed over as one
              original.unescaped_fragment(core::to_string(new_fragment));
              auto recomposed{original.recompose()};
              // A rule that edited the target in place rather than moving it
              // leaves the reference saying exactly what it said, and writing
              // it again would only ask for the document to be framed anew
              if (recomposed == saved_reference.original) {
                continue;
              }

              core::set(schema, effective_origin,
                        core::JSON{std::move(recomposed)});
              references_fixed = true;
            }

            const auto new_vocabularies{
                frame->vocabularies(new_location.value().get(), resolver)};

            assert(!rule->condition(current, schema, new_vocabularies, *frame,
                                    new_location.value().get(), walker,
                                    resolver));

            if (references_fixed) {
              frame.reset();
            }

            if (references_fixed || reframe_after_transform) {
              return true;
            }
          }

          return false;
        })};

    if (!applied) {
      break;
    }
  }
}

/// The OpenAPI 3.0 Schema Object dialect, in both of its dated spellings.
/// Neither is canonical, and a tag URI carries no fragment and no scheme the
/// spelling rules fold, so what a document says is already the only spelling
/// there is
constexpr std::array<std::string_view, 2> OPENAPI_3_0_DIALECTS{
    {"tag:spec.openapis.org,2024-10-18:oas/3.0/dialect",
     "tag:spec.openapis.org,2021-09-28:oas/3.0/dialect"}};

/// Whether a location is an OpenAPI 3.0 Schema Object. One describes itself
/// through a Draft 4 meta-schema, so it frames as Draft 4 while being a closed
/// dialect that names neither `definitions` nor an identifier. Neither the
/// graph form nor the identifier elimination that leads to it has a spelling
/// there, so such a document is left exactly as it stands
auto is_openapi_3_0(const std::string_view dialect) -> bool {
  return std::ranges::find(OPENAPI_3_0_DIALECTS, dialect) !=
         OPENAPI_3_0_DIALECTS.cend();
}

/// The dialects that predate Draft 3, each of which this library knows only as
/// a hyper-schema base dialect, none of those drafts having published a
/// meta-schema of its own. The graph form does not reach them, and neither
/// does a suite that evaluates what the rules leave behind, so what a rewrite
/// of one would amount to is unverified. Such a document is turned down rather
/// than rewritten on no evidence
auto is_older_than_draft3(const core::SchemaBaseDialect base_dialect) -> bool {
  switch (base_dialect) {
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_2_HYPER:
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_1_HYPER:
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_0_HYPER:
      return true;
    default:
      return false;
  }
}

/// The drafts that let an identifier nest anywhere, so that a subschema can
/// change the base URI the references around it resolve against. Draft 6
/// renames `id` to `$id`, which for this pass is only a spelling: the frame
/// registers a resource and resolves a reference through it the same way
/// under either name, and the name itself comes from the core library.
///
/// Erasing an identifier is only worth doing where the graph form follows,
/// since the form is what cannot carry one. This must therefore name exactly
/// the dialects `profile_for` covers: a dialect that lost its identifiers
/// without being lifted would keep every nested document it had while no
/// longer being able to address them. That is why the hyper-schema variants
/// of Draft 4 and Draft 6 are absent, as they are there, and why the OpenAPI
/// 3.0 Schema Object is turned down although it frames as Draft 4
auto has_nested_id(const core::SchemaBaseDialect base_dialect,
                   const std::string_view dialect) -> bool {
  switch (base_dialect) {
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
    case core::SchemaBaseDialect::JSON_SCHEMA_2019_09:
      return true;
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
      return !is_openapi_3_0(dialect);
    default:
      return false;
  }
}

/// The keywords the graph form has no spelling for, which both passes below
/// turn a document down on. One asks what the subschemas beside it evaluated,
/// which nesting states and a graph does not, and the other picks its target
/// while an instance is being read.
///
/// Both passes ask the same question because erasing the identifiers of such a
/// document without going on to lift it would leave it half rewritten, and in
/// the case of a recursive anchor would take away the very base URI that a
/// caller in another document resolves its recursive reference against.
///
/// No dialect the form covers spells any of these, so the question is put to
/// every subschema rather than to the profile its dialect selects. Answering it
/// on a document of an older draft that happens to carry a member of the same
/// name only leaves that document as the rules left it, which is the safe
/// direction: the rules that answer for unknown keywords have renamed it out of
/// the way long before either pass runs
constexpr std::array<std::string_view, 4> UNSUPPORTED_KEYWORDS{
    {"unevaluatedProperties", "unevaluatedItems", "$recursiveRef",
     "$recursiveAnchor"}};

/// Whether any subschema states one of those keywords
auto states_unsupported_keyword(const core::SchemaFrame &frame,
                                const sourcemeta::core::JSON &schema) -> bool {
  return frame.any_subschema(
      [&schema](const core::SchemaFrame::Location &location) -> bool {
        const auto &subschema{core::get(schema, location.pointer)};
        if (!subschema.is_object()) {
          return false;
        }

        return std::ranges::any_of(
            UNSUPPORTED_KEYWORDS,
            [&subschema](const std::string_view keyword) -> bool {
              return subschema.defines(keyword);
            });
      });
}

/// Whether the document names its own meta-schema: a dialect spelled with an
/// identifier the document itself declares, with that meta-schema embedded in
/// it. Erasing the identifiers, or moving the subschemas that carry them into
/// entries, would leave such a document unable to say what it is written in,
/// so neither pass touches one
auto names_itself(const core::SchemaFrame &frame,
                  const sourcemeta::core::JSON &schema) -> bool {
  bool found{false};
  frame.for_each_subschema(
      [&](const core::SchemaFrame::Location &location) -> void {
        if (found) {
          return;
        }

        const auto &subschema{core::get(schema, location.pointer)};
        if (!subschema.is_object() || !subschema.defines("$schema") ||
            !subschema.at("$schema").is_string()) {
          return;
        }

        // The frame has already resolved every identifier against its base,
        // so asking it where the dialect lands settles a relative `$id` too.
        // A dialect landing on the very subschema that declares it is no
        // embedded meta-schema, only an identifier that repeats its `$schema`
        const auto target{frame.traverse(subschema.at("$schema").to_string())};
        if (target.has_value() && target->get().pointer != location.pointer) {
          found = true;
        }
      });

  return found;
}

/// Whether a subschema reads these keywords as keywords at all. Only the
/// 2019-09 core vocabulary gives them meaning, so a document of another
/// dialect may carry a member of either name that this pass must read as data,
/// as may a resource of another dialect embedded in a 2019-09 one
auto reads_recursive_keywords(
    const sourcemeta::core::SchemaVocabularies &vocabularies) -> bool {
  return vocabularies.contains(
      sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE);
}

/// Whether a resource root asks that a `$recursiveRef` reaching it be resolved
/// a second time. Section 8.2.4.2.2 of JSON Schema 2019-09 reads an absent
/// keyword and a `false` one alike, so only a `true` one marks the resource
auto states_recursive_anchor(
    const sourcemeta::core::JSON &subschema,
    const sourcemeta::core::SchemaVocabularies &vocabularies) -> bool {
  if (!reads_recursive_keywords(vocabularies) || !subschema.is_object()) {
    return false;
  }

  const auto *anchor{subschema.try_at("$recursiveAnchor")};
  return anchor != nullptr && anchor->is_boolean() && anchor->to_boolean();
}

/// Whether a subschema states a reference that resolves a second time
auto states_recursive_reference(
    const sourcemeta::core::JSON &subschema,
    const sourcemeta::core::SchemaVocabularies &vocabularies) -> bool {
  return reads_recursive_keywords(vocabularies) && subschema.is_object() &&
         subschema.defines("$recursiveRef");
}

// 2019-09 resolves `$recursiveRef` against a base URI picked while an instance
// is being read, which neither the graph form nor any other static form has a
// spelling for. The choice is nonetheless decidable ahead of time, and
// eliminating it preserves the verdict and the annotations alike: Attouche,
// Baazizi, Colazzo, Ghelli, Sartiani and Scherzinger, `Validation of Modern
// JSON Schema: Formalization and Complexity`, POPL 2024,
// doi:10.1145/3632891, Theorem 12, which is stated for every closed schema and
// every instance rather than for a shape of schema.
//
// Their section 9 reads 2019-09 as the 2020-12 mechanism carrying a single
// anchor name, and that is what keeps the cost down. Their Theorem 9 counts one
// class of dynamic contexts per anchored resource where the general case counts
// a factorial of them, and their Corollary 13 states the same collapse for
// validation. The whole context reduces to one slot, the first anchored
// resource the evaluation entered, and the proof of Theorem 9 shows the slot
// latches: once set it never changes again on that branch.
//
// Rewriting a document whose slot differs between the paths that reach one
// `$recursiveRef` asks for a copy of that subschema per slot, which section 8
// of the same paper spells out and `specialise_recursive_references` carries
// out. A document that reaches each of its resources under a single slot needs
// no copy and is rewritten where it stands. Two shapes qualify, and between
// them they cover the recursion the keyword was introduced for, section
// 8.2.4.2 of the specification having the first and the 2019-09 meta-schema
// the second:
//
//   - exactly one resource carries the anchor, so the slot is either unset or
//     that resource, and a `$recursiveRef` inside it resolves to that resource
//     either way
//   - the document's own root carries it, so the slot latches on entry and
//     every path agrees on it thereafter
//
// Either way the slot is settled for this schema read as the top of a
// validation. An outer document that reached into it carrying a slot of its own
// would have settled it otherwise, which is why the result answers for the
// schema on its own rather than as a component another document references

/// The slot that holds once a resource is entered with the given one in hand.
/// Section 8.2.4.2.2 of JSON Schema 2019-09 reads the dynamic base URI off the
/// outermost anchored schema in the dynamic scope, and the proof of Theorem 9
/// of Attouche et al. has it that a slot already set stays set however much
/// further the scope grows, since entering appends to the end of the scope
/// while the lookup reads from the front
auto slot_after_entering(const std::set<std::string_view> &anchored,
                         const std::string_view resource,
                         const std::optional<std::string_view> slot)
    -> std::optional<std::string_view> {
  if (slot.has_value()) {
    return slot;
  }

  if (anchored.contains(resource)) {
    return resource;
  }

  return std::nullopt;
}

using RecursiveCopy =
    std::pair<std::string_view, std::optional<std::string_view>>;

/// Where a plain reference inside a resource leads, in the coordinates of the
/// resource it lands in rather than of the document
struct RecursiveDestination {
  std::string_view resource;
  sourcemeta::core::Pointer within;
};

/// What a copy of a resource has to say once a slot is settled on it
struct RecursiveResourcePlan {
  /// The keywords to take out, by their place inside the resource
  std::set<std::pair<sourcemeta::core::Pointer, sourcemeta::core::JSON::String>>
      erasures;
  /// The resources nested inside this one, by their place inside it
  std::map<sourcemeta::core::Pointer, std::string_view> nested;
  /// Where each plain reference inside this resource leads
  std::map<sourcemeta::core::Pointer, RecursiveDestination> plain;
  /// The subschemas inside this resource that state a recursive reference
  std::set<sourcemeta::core::Pointer> recursive;
};

/// Emit one copy of each resource per slot it can be entered under, which is
/// what section 8 of Attouche et al. does for the general case and what their
/// Theorem 9 bounds at one copy per anchored resource plus one. The copies
/// become the definitions of a fresh document root, and that move is also what
/// section 3.1 of the same paper calls resource flattening: a resource reached
/// by descending into it joins the dynamic scope just as one reached by a
/// reference does, and only a reference can tell one copy of it from another
auto specialise_recursive_references(
    sourcemeta::core::JSON &schema, const sourcemeta::core::SchemaFrame &frame,
    const std::set<std::string_view> &anchored,
    const std::map<std::string_view, std::set<std::optional<std::string_view>>>
        &slots,
    const sourcemeta::core::SchemaResolver &resolver,
    const std::string_view root_base) -> void {
  // One key per copy. They are the whole of the definitions of the document
  // this builds, so nothing the author wrote can collide with one
  std::map<RecursiveCopy, sourcemeta::core::JSON::String> keys;
  for (const auto &entry : slots) {
    for (const auto &slot : entry.second) {
      // A copy stays a resource of its own, which section 3.1 of the paper
      // keys by an absolute URI. Carrying one lets every reference below stay
      // in the form it was written in, and leaves `$anchor` and `$schema`
      // meaning inside a copy what they meant inside the resource it came from
      keys.emplace(RecursiveCopy{entry.first, slot},
                   "tag:sourcemeta.com,2026:canonicalizer:recursive:" +
                       std::to_string(keys.size()));
    }
  }

  std::map<std::string_view, sourcemeta::core::Pointer> resource_roots;
  resource_roots.emplace(root_base, sourcemeta::core::Pointer{});
  std::map<std::string_view, RecursiveResourcePlan> plans;
  frame.for_each_subschema(
      [&resource_roots, &plans, &schema, &frame, &resolver](
          const sourcemeta::core::SchemaFrame::Location &location) -> void {
        const auto pointer{sourcemeta::core::to_pointer(location.pointer)};
        if (location.type ==
            sourcemeta::core::SchemaFrame::LocationType::Resource) {
          resource_roots.insert_or_assign(location.base, pointer);

          // A resource nested in another stands in for itself with a reference
          if (location.parent.has_value()) {
            const auto parent{frame.traverse(location.parent.value())};
            if (parent.has_value() &&
                parent.value().get().base != location.base) {
              const auto host{
                  sourcemeta::core::to_pointer(parent.value().get().pointer)};
              plans[parent.value().get().base].nested.insert_or_assign(
                  pointer.resolve_from(
                      host.slice(0, parent.value().get().relative_pointer)),
                  location.base);
            }
          }
        }

        const auto &subschema{sourcemeta::core::get(schema, pointer)};
        if (!subschema.is_object()) {
          return;
        }

        const auto within{pointer.slice(location.relative_pointer)};
        auto &plan{plans[location.base]};
        const auto &vocabularies{frame.vocabularies(location, resolver)};
        if (reads_recursive_keywords(vocabularies) &&
            subschema.defines("$recursiveAnchor")) {
          plan.erasures.emplace(within, "$recursiveAnchor");
        }

        if (states_recursive_reference(subschema, vocabularies)) {
          plan.recursive.insert(within);
        }
      });

  frame.for_each_reference(
      [&plans, &frame](
          const sourcemeta::core::SchemaReferenceType,
          const sourcemeta::core::WeakPointer &origin,
          const sourcemeta::core::SchemaFrame::Reference &reference) -> void {
        assert(!origin.empty() && origin.back().is_property());
        if (origin.back().to_property() != "$ref") {
          return;
        }

        const auto source{frame.traverse(origin.initial())};
        const auto destination{frame.traverse(reference.destination)};
        if (!source.has_value() || !destination.has_value()) {
          return;
        }

        const auto &target{destination.value().get()};
        plans[source.value().get().base].plain.insert_or_assign(
            sourcemeta::core::to_pointer(origin.initial())
                .slice(source.value().get().relative_pointer),
            RecursiveDestination{
                .resource = target.base,
                .within = sourcemeta::core::to_pointer(target.pointer)
                              .slice(target.relative_pointer)});
      });

  auto definitions{sourcemeta::core::JSON::make_object()};
  for (const auto &entry : keys) {
    const auto &resource{entry.first.first};
    const auto &slot{entry.first.second};
    const auto root_match{resource_roots.find(resource)};
    assert(root_match != resource_roots.cend());
    auto copy{sourcemeta::core::get(schema, root_match->second)};
    const auto plan{plans.find(resource)};

    if (plan != plans.cend()) {
      for (const auto &item : plan->second.nested) {
        const auto target{keys.find(RecursiveCopy{
            item.second, slot_after_entering(anchored, item.second, slot)})};
        auto stub{sourcemeta::core::JSON{true}};
        if (target != keys.cend()) {
          stub = sourcemeta::core::JSON::make_object();
          stub.assign("$ref", sourcemeta::core::JSON{target->second + "#"});
        }

        if (item.first.empty()) {
          copy = std::move(stub);
        } else {
          sourcemeta::core::get(copy, item.first) = std::move(stub);
        }
      }

      for (const auto &item : plan->second.erasures) {
        sourcemeta::core::get(copy, item.first).erase(item.second);
      }

      for (const auto &item : plan->second.plain) {
        const auto target{keys.find(RecursiveCopy{
            item.second.resource,
            slot_after_entering(anchored, item.second.resource, slot)})};
        if (target == keys.cend()) {
          continue;
        }

        sourcemeta::core::get(copy, item.first)
            .assign("$ref", sourcemeta::core::JSON{target->second + "#" +
                                                   sourcemeta::core::to_string(
                                                       item.second.within)});
      }

      for (const auto &within : plan->second.recursive) {
        // A resource that carries the keyword sends the reference to the slot,
        // and one that does not leaves it pointing at its own root
        // Entering an anchored resource sets the slot, so a copy of one is
        // never emitted without a slot to send the reference to
        assert(!anchored.contains(resource) || slot.has_value());
        const auto destination{anchored.contains(resource)
                                   ? RecursiveCopy{slot.value(), slot}
                                   : RecursiveCopy{resource, slot}};
        const auto target{keys.find(destination)};
        assert(target != keys.cend());
        const sourcemeta::core::JSON::String reference{target->second + "#"};
        auto &subschema{sourcemeta::core::get(copy, within)};

        // A resource that states both keywords may have them land on the same
        // copy, and two references to one place assert what one of them does.
        // Gathering them would leave an `allOf` of a single branch, which is no
        // canonical form of anything
        if (subschema.defines("$ref") && subschema.at("$ref").is_string() &&
            subschema.at("$ref").to_string() == reference) {
          subschema.erase("$recursiveRef");
          continue;
        }

        if (subschema.defines("$ref")) {
          // Appending keeps every branch the subschema already stated, and
          // keeps each at the index it had
          auto branches{subschema.defines("allOf") &&
                                subschema.at("allOf").is_array()
                            ? subschema.at("allOf")
                            : sourcemeta::core::JSON::make_array()};
          auto stated{sourcemeta::core::JSON::make_object()};
          stated.assign("$ref", subschema.at("$ref"));
          branches.push_back(std::move(stated));
          auto resolved{sourcemeta::core::JSON::make_object()};
          resolved.assign("$ref", sourcemeta::core::JSON{reference});
          branches.push_back(std::move(resolved));
          subschema.erase("$ref");
          subschema.erase("$recursiveRef");
          subschema.assign("allOf", std::move(branches));
        } else {
          subschema.erase("$recursiveRef");
          subschema.assign("$ref", sourcemeta::core::JSON{reference});
        }
      }
    }

    copy.assign("$id", sourcemeta::core::JSON{entry.second});
    definitions.assign(std::to_string(definitions.size()), std::move(copy));
  }

  const auto entry_key{keys.find(RecursiveCopy{
      root_base, slot_after_entering(anchored, root_base, std::nullopt)})};
  assert(entry_key != keys.cend());
  auto replacement{sourcemeta::core::JSON::make_object()};
  if (schema.defines("$schema")) {
    replacement.assign("$schema", schema.at("$schema"));
  }

  auto wrapper{sourcemeta::core::JSON::make_array()};
  auto branch{sourcemeta::core::JSON::make_object()};
  branch.assign("$ref", sourcemeta::core::JSON{entry_key->second + "#"});
  wrapper.push_back(std::move(branch));
  replacement.assign("allOf", std::move(wrapper));
  replacement.assign("$defs", std::move(definitions));
  schema = std::move(replacement);
}

auto eliminate_recursive_references(
    sourcemeta::core::JSON &schema,
    const sourcemeta::core::SchemaWalker &walker,
    const sourcemeta::core::SchemaResolver &resolver,
    const std::string_view default_dialect, const std::string_view default_id)
    -> void {
  if (!schema.is_object()) {
    return;
  }

  struct ReferenceChange {
    core::JSON::String destination;
    /// Whether the subschema states a `$ref` of its own to gather this with
    bool gathers;
  };

  // A subschema that sits at more than one place in the frame is handed over
  // more than once, and a rewrite applied twice would read what the first pass
  // wrote. Keying each by where it goes states every rewrite once
  std::map<core::Pointer, ReferenceChange> reference_changes;
  std::set<core::Pointer> anchor_owners;

  {
    const core::SchemaFrame frame{core::SchemaFrame::Mode::References,
                                  schema,
                                  walker,
                                  resolver,
                                  default_dialect,
                                  default_id,
                                  core::SchemaFrame::IdentifierMode::Fallback};

    const auto root{frame.traverse(core::to_weak_pointer(core::Pointer{}))};
    if (!root.has_value()) {
      return;
    }

    // A document that says neither is left exactly as it came in, which is what
    // keeps every other dialect and every document that merely reaches out of
    // itself clear of the refusals below
    auto states_either{false};
    frame.for_each_subschema(
        [&states_either, &schema, &frame,
         &resolver](const core::SchemaFrame::Location &location) -> void {
          const auto &subschema{
              core::get(schema, core::to_pointer(location.pointer))};
          const auto &vocabularies{frame.vocabularies(location, resolver)};
          if (states_recursive_reference(subschema, vocabularies) ||
              states_recursive_anchor(subschema, vocabularies)) {
            states_either = true;
          }
        });
    if (!states_either) {
      return;
    }

    // Theorem 12 is stated for a closed schema, which their section 3.1 defines
    // as one holding every resource reachable from the top of it, and the word
    // carries its weight here. A document this one reaches out to may hold a
    // `$recursiveRef` of its own, and that reference latches onto the outermost
    // anchored resource of whatever entered it, which is to say onto this
    // document's root whenever this root carries the keyword. Taking the
    // keyword away would move that reference somewhere else without anything
    // here saying so. Nothing read from this document alone can rule it out, so
    // a document that reaches past itself is left alone and bundling it first
    // is what makes this pass answer for it
    // Nothing read from this document alone can rule out that a document it
    // reaches out to carries a `$recursiveRef` of its own, and such a reference
    // latches onto the outermost anchored resource of whatever entered it,
    // which is to say onto this root whenever this root carries the keyword.
    // Taking the keyword away would move that reference without anything here
    // saying so. The question is asked while leaving the dialect out of it,
    // since a document names that with a reference as well and was never going
    // to hold it. Bundling first is what makes this pass answer for such a
    // document
    if (!frame.standalone_ignoring_metaschemas()) {
      throw core::SchemaError(
          "Cannot canonicalise a `$recursiveRef` in a schema that reaches past "
          "itself without bundling it first");
    }

    // Section 8.2.4.2.2 reads the dynamic base URI off the outermost schema in
    // the dynamic scope that carries the keyword, and what it takes is "the
    // base URI of that schema", which every schema inherits from the resource
    // holding it. The keyword therefore speaks for the whole of its resource
    // wherever inside it the keyword sits, which is also why one resource may
    // carry no more than one of them. Nothing asks it to sit at a resource
    // root: section 8.2.4.2.2 speaks of "the containing schema object", and the
    // root-only rule that section 8.1.1 states is written for `$schema` alone
    std::set<std::string_view> anchored;
    frame.for_each_subschema(
        [&anchored, &schema, &frame,
         &resolver](const core::SchemaFrame::Location &location) -> void {
          if (states_recursive_anchor(
                  core::get(schema, core::to_pointer(location.pointer)),
                  frame.vocabularies(location, resolver))) {
            anchored.insert(location.base);
          }
        });

    if (anchored.empty()) {
      // Every reference behaves as a `$ref` already, which is what
      // `DynamicRefToStaticRef` makes of it
      return;
    }

    // Which resources can be entered from which. A reference into a resource
    // puts it in the dynamic scope, and so does descending into one that sits
    // lexically inside another, so both count as a way in
    std::map<std::string_view, std::set<std::string_view>> entries;
    frame.for_each_subschema(
        [&entries, &frame, &walker,
         &resolver](const core::SchemaFrame::Location &location) -> void {
          if (location.type != core::SchemaFrame::LocationType::Resource ||
              !location.parent.has_value()) {
            return;
          }

          const auto parent{frame.traverse(location.parent.value())};
          if (!parent.has_value() ||
              parent.value().get().base == location.base) {
            return;
          }

          const auto relative{
              location.pointer.resolve_from(location.parent.value())};
          assert(!relative.empty() && relative.at(0).is_property());

          // A reserved location holds definitions without ever descending into
          // one, so a resource sitting under it is reached by reference alone
          if (walker(relative.at(0).to_property(),
                     frame.vocabularies(parent.value().get(), resolver))
                  .type != core::SchemaKeywordType::LocationMembers) {
            entries[parent.value().get().base].insert(location.base);
          }
        });

    frame.for_each_reference(
        [&entries, &frame](
            const core::SchemaReferenceType, const core::WeakPointer &origin,
            const core::SchemaFrame::Reference &reference) -> void {
          assert(!origin.empty() && origin.back().is_property());
          const auto &keyword{origin.back().to_property()};
          if (keyword != "$ref" && keyword != "$recursiveRef") {
            return;
          }

          const auto destination{frame.traverse(reference.destination)};
          const auto source{frame.traverse(origin.initial())};
          if (destination.has_value() && source.has_value()) {
            entries[source.value().get().base].insert(
                destination.value().get().base);
          }
        });

    // Every slot each resource can be entered under, as a reachability
    // fixpoint rather than an enumeration of the contexts: Theorem 9 bounds
    // the latter at one per anchored resource plus one, and the reachable part
    // of that is normally a small fraction
    std::map<std::string_view, std::set<std::optional<std::string_view>>> slots;
    std::vector<std::pair<std::string_view, std::optional<std::string_view>>>
        pending;
    const auto &root_base{root.value().get().base};
    const auto initial{slot_after_entering(anchored, root_base, std::nullopt)};
    slots[root_base].insert(initial);
    pending.emplace_back(root_base, initial);
    while (!pending.empty()) {
      const auto current{pending.back()};
      pending.pop_back();
      const auto match{entries.find(current.first)};
      if (match == entries.cend()) {
        continue;
      }

      for (const auto &target : match->second) {
        const auto next{slot_after_entering(anchored, target, current.second)};
        if (slots[target].insert(next).second) {
          pending.emplace_back(target, next);
        }
      }
    }

    // A resource reached under one slot resolves its references to that slot
    // wherever the evaluation came from, and a document whose resources are all
    // like that is answered where it stands. One reached under several is not,
    // and telling those paths apart is what asks for a copy of it per slot
    auto resolves_by_the_path{false};
    for (const auto &entry : slots) {
      if (entry.second.size() > 1) {
        resolves_by_the_path = true;
        break;
      }
    }

    if (resolves_by_the_path) {
      specialise_recursive_references(schema, frame, anchored, slots, resolver,
                                      root.value().get().base);
      return;
    }

    std::map<std::string_view, std::string_view> resolved;
    for (const auto &entry : slots) {
      if (!anchored.contains(entry.first)) {
        continue;
      }

      // Entering an anchored resource sets the slot, so one reached at all is
      // never reached without one
      assert(entry.second.size() == 1 && entry.second.cbegin()->has_value());
      resolved.emplace(entry.first, entry.second.cbegin()->value());
    }

    frame.for_each_subschema(
        [&reference_changes, &resolved, &schema, &frame,
         &resolver](const core::SchemaFrame::Location &location) -> void {
          const auto pointer{core::to_pointer(location.pointer)};
          const auto &subschema{core::get(schema, pointer)};
          if (!states_recursive_reference(
                  subschema, frame.vocabularies(location, resolver))) {
            return;
          }

          // Section 8.2.4.2.1 resolves `#` against the current base URI and
          // examines what it finds for the keyword: a resource that does not
          // carry it leaves the reference pointing at its own root
          // A resource that carries no anchor leaves the reference pointing at
          // its own root, and so does one the evaluation never reaches, whose
          // references answer for nothing
          const auto match{resolved.find(location.base)};
          const auto target{match == resolved.cend() ? location.base
                                                     : match->second};
          auto reference{core::JSON::String{target}};
          reference.push_back('#');
          reference_changes.insert_or_assign(
              pointer, ReferenceChange{.destination = std::move(reference),
                                       .gathers = subschema.defines("$ref")});
        });
    frame.for_each_subschema(
        [&anchor_owners, &schema, &frame,
         &resolver](const core::SchemaFrame::Location &location) -> void {
          const auto pointer{core::to_pointer(location.pointer)};
          const auto &subschema{core::get(schema, pointer)};
          if (reads_recursive_keywords(
                  frame.vocabularies(location, resolver)) &&
              subschema.is_object() && subschema.defines("$recursiveAnchor")) {
            anchor_owners.insert(pointer);
          }
        });
  }

  for (const auto &[pointer, change] : reference_changes) {
    auto &subschema{core::get(schema, pointer)};

    // From 2019-09 on a reference no longer takes the place of what sits beside
    // it, so a subschema may state both keywords and mean both targets. One
    // cannot be written where the other already is, and gathering the two under
    // an `allOf` says what they said: each applies to the instance in hand, and
    // the branches of an `allOf` carry out what they annotated. Appending keeps
    // every branch already there at the index it had
    if (change.gathers) {
      auto branches{subschema.defines("allOf") &&
                            subschema.at("allOf").is_array()
                        ? subschema.at("allOf")
                        : core::JSON::make_array()};
      auto stated{core::JSON::make_object()};
      stated.assign("$ref", subschema.at("$ref"));
      branches.push_back(std::move(stated));
      auto resolved{core::JSON::make_object()};
      resolved.assign("$ref", core::JSON{change.destination});
      branches.push_back(std::move(resolved));

      subschema.erase("$ref");
      subschema.erase("$recursiveRef");
      subschema.assign("allOf", std::move(branches));
      continue;
    }

    subschema.erase("$recursiveRef");
    subschema.assign("$ref", core::JSON{change.destination});
  }

  for (const auto &owner : anchor_owners) {
    core::get(schema, owner).erase("$recursiveAnchor");
  }
}

/// Remove every identifier the dialect spells, `id` up to Draft 4 and `$id`
/// from Draft 6 on, including anchors and the identifier of the root. Every
/// reference is first resolved while the frame still knows the identifiers,
/// and rewritten into a form that does not depend on any of them: a JSON
/// Pointer into this document when the destination is local, or the absolute
/// URI when it is not. Only then are the identifiers erased, so no reference
/// can lose the base it was resolved against.
///
/// This only applies to documents that spell it the same way throughout. A
/// document of another dialect may embed such a resource and reference it by
/// its identifier from outside, with a reference this pass must not rewrite,
/// so such documents are left untouched.
///
/// Returns the name the document answered to while the identifiers were still
/// in place, which outlives them as the name every reference it keeps was
/// read against
auto eliminate_identifiers(sourcemeta::core::JSON &schema,
                           const sourcemeta::core::SchemaWalker &walker,
                           const sourcemeta::core::SchemaResolver &resolver,
                           const std::string_view default_dialect,
                           const std::string_view default_id)
    -> core::JSON::String {
  if (!schema.is_object()) {
    return core::JSON::String{default_id};
  }

  std::vector<std::pair<core::Pointer, core::JSON::String>> reference_changes;
  // Each owner is kept with the spelling its own dialect uses
  std::vector<std::pair<core::Pointer, std::string_view>> identifier_owners;
  core::JSON::String root_base{default_id};

  {
    const core::SchemaFrame frame{core::SchemaFrame::Mode::References,
                                  schema,
                                  walker,
                                  resolver,
                                  default_dialect,
                                  default_id,
                                  core::SchemaFrame::IdentifierMode::Fallback};

    const auto root{frame.traverse(core::to_weak_pointer(core::Pointer{}))};
    if (root.has_value()) {
      root_base = root.value().get().base;
    }

    if (frame.any_subschema(
            [](const core::SchemaFrame::Location &location) -> bool {
              return !has_nested_id(location.base_dialect, location.dialect);
            })) {
      return root_base;
    }

    if (names_itself(frame, schema) ||
        states_unsupported_keyword(frame, schema)) {
      return root_base;
    }

    frame.for_each_reference(
        [&](const core::SchemaReferenceType, const core::WeakPointer &origin,
            const core::SchemaFrame::Reference &reference) -> void {
          assert(!origin.empty() && origin.back().is_property());
          if (origin.back().to_property() != "$ref") {
            return;
          }

          const auto destination{frame.traverse(reference.destination)};
          reference_changes.emplace_back(
              core::to_pointer(origin),
              destination.has_value()
                  ? core::to_uri(destination->get().pointer).recompose()
                  : reference.destination);
        });

    frame.for_each_subschema(
        [&](const core::SchemaFrame::Location &location) -> void {
          // Every location got past the check above, so each one spells its
          // identifier in a way this pass is prepared to erase
          const auto keyword{
              core::schema_identifier_keyword(location.base_dialect)};
          const auto &subschema{core::get(schema, location.pointer)};
          if (!subschema.is_object()) {
            return;
          }

          if (subschema.defines(keyword)) {
            identifier_owners.emplace_back(core::to_pointer(location.pointer),
                                           keyword);
          }

          // Up to Draft 7 a name for a subschema is an identifier whose value
          // is nothing but a fragment, so erasing the identifier erases the
          // name with it. From 2019-09 on the two are separate keywords, and
          // the name has to go the same way: the references that reached for
          // it were resolved into pointers above, so nothing is left to read
          // it
          if (subschema.defines("$anchor")) {
            identifier_owners.emplace_back(core::to_pointer(location.pointer),
                                           "$anchor");
          }
        });
  }

  for (const auto &[pointer, value] : reference_changes) {
    core::set(schema, pointer, core::JSON{value});
  }

  // Rewriting a reference cannot turn a subschema into something else
  for (const auto &[pointer, keyword] : identifier_owners) {
    auto &subschema{core::get(schema, pointer)};
    assert(subschema.is_object());
    subschema.erase(keyword);
  }

  return root_base;
}

/// Order two pointers by their tokens, comparing array positions as numbers
/// rather than as text, so that `/type/2` comes before `/type/10`
auto pointer_before(const sourcemeta::core::Pointer &left,
                    const sourcemeta::core::Pointer &right) -> bool {
  for (std::size_t index = 0; index < left.size() && index < right.size();
       index++) {
    const auto &first{left.at(index)};
    const auto &second{right.at(index)};
    if (first.is_property() != second.is_property()) {
      return second.is_property();
    }

    if (first.is_property()) {
      if (first.to_property() != second.to_property()) {
        return first.to_property() < second.to_property();
      }
    } else if (first.to_index() != second.to_index()) {
      return first.to_index() < second.to_index();
    }
  }

  return left.size() < right.size();
}

/// Order two pointers the other way around, so that the deeper of two nested
/// pointers comes first
auto pointer_after(const sourcemeta::core::Pointer &left,
                   const sourcemeta::core::Pointer &right) -> bool {
  return pointer_before(right, left);
}

/// Whether the given reference points at an entry this pass produced. A
/// reference that leaves the document keeps its absolute URI instead
auto entry_number(const sourcemeta::core::JSON &reference,
                  const std::string_view prefix) -> std::optional<std::size_t> {
  if (!reference.is_string()) {
    return std::nullopt;
  }

  const auto &value{reference.to_string()};
  if (!value.starts_with(prefix)) {
    return std::nullopt;
  }

  const auto suffix{value.substr(prefix.size())};
  if (suffix.empty() ||
      suffix.find_first_not_of("0123456789") != std::string::npos) {
    return std::nullopt;
  }

  return static_cast<std::size_t>(std::stoull(suffix));
}

/// How the graph form is spelled in a given dialect: the form is the same
/// everywhere, only the keywords and what the dialect allows differ
struct Profile {
  /// The keyword a conjunction is written with
  sourcemeta::core::JSON::String wrapper;
  /// The keyword at the root that holds the entries
  sourcemeta::core::JSON::String container;
  /// How a reference to one of those entries begins, which is the container
  /// spelled as a pointer into this document
  sourcemeta::core::JSON::String entry_prefix;
  /// Keywords whose value is an object whose members are subschemas
  std::set<sourcemeta::core::JSON::String> mappings;
  /// Keywords whose value is a single subschema
  std::set<sourcemeta::core::JSON::String> singles;
  /// Keywords whose value is a subschema or an array of them
  std::set<sourcemeta::core::JSON::String> branches;
  /// Keywords whose arrays say nothing new by naming the same entry twice
  std::set<sourcemeta::core::JSON::String> unique_branches;
  /// Keywords whose array says exactly what its only entry says when it has
  /// one, whether the document arrived that way or merging entries left it so.
  /// A negation is not among them, as ruling one thing out is not what that
  /// thing says
  std::set<sourcemeta::core::JSON::String> collapsible_branches;
  /// Whether requiredness is a marker beside the subschema it applies to, as
  /// in Draft 3, rather than a list of names on the object, as from Draft 4 on
  bool property_marker;
  /// Whether a boolean standing in for a subschema can be an entry. In Draft 4
  /// the values of `definitions` have to be schemas and a boolean is not one
  /// there, so a boolean stays where it is. From Draft 6 on a boolean is a
  /// schema in its own right
  bool boolean_nodes;
  /// The schema that every instance satisfies, as this dialect spells it. A
  /// dialect whose booleans are schemas says it with one, and the rest say it
  /// with the schema that asks nothing
  sourcemeta::core::JSON tautology;
};

/// Draft 3 states a conjunction with `extends`, a disjunction as an array of
/// subschemas under `type`, and a negation with `disallow`. The form keeps a
/// one-entry `type` as it is, so only the conjunction collapses
auto draft3_profile() -> const Profile & {
  static const Profile PROFILE{
      .wrapper = "extends",
      .container = "definitions",
      .entry_prefix = "#/definitions/",
      .mappings = {"properties", "patternProperties", "dependencies"},
      .singles = {"additionalProperties", "additionalItems"},
      .branches = {"items", "type", "extends", "disallow"},
      .unique_branches = {"type", "extends", "disallow"},
      .collapsible_branches = {"extends"},
      .property_marker = true,
      .boolean_nodes = true,
      .tautology = sourcemeta::core::JSON::make_object()};
  return PROFILE;
}

/// Draft 4 replaces those three with `allOf`, `anyOf`, `oneOf` and `not`. Its
/// `type` only ever names types, so unlike Draft 3 it holds no subschema, and
/// its requiredness is a list of names on the object rather than a marker
auto draft4_profile() -> const Profile & {
  static const Profile PROFILE{
      .wrapper = "allOf",
      .container = "definitions",
      .entry_prefix = "#/definitions/",
      .mappings = {"properties", "patternProperties", "dependencies"},
      .singles = {"additionalProperties", "additionalItems", "not"},
      .branches = {"items", "allOf", "anyOf", "oneOf"},
      // `oneOf` counts how many branches match, so naming the same entry
      // twice is not the same as naming it once: two identical branches
      // never match, one always can. A choice that holds one branch still
      // asks for no more than that branch, so it collapses all the same
      .unique_branches = {"allOf", "anyOf"},
      .collapsible_branches = {"allOf", "anyOf", "oneOf"},
      .property_marker = false,
      .boolean_nodes = false,
      .tautology = sourcemeta::core::JSON::make_object()};
  return PROFILE;
}

/// Draft 6 keeps Draft 4's four logical keywords and adds two more places a
/// subschema can sit, `contains` and `propertyNames`. Unlike Draft 4 it also
/// makes a boolean a schema in its own right, so one can be an entry again
auto draft6_profile() -> const Profile & {
  static const Profile PROFILE{
      .wrapper = "allOf",
      .container = "definitions",
      .entry_prefix = "#/definitions/",
      .mappings = {"properties", "patternProperties", "dependencies"},
      .singles = {"additionalProperties", "additionalItems", "not", "contains",
                  "propertyNames"},
      .branches = {"items", "allOf", "anyOf", "oneOf"},
      .unique_branches = {"allOf", "anyOf"},
      .collapsible_branches = {"allOf", "anyOf", "oneOf"},
      .property_marker = false,
      .boolean_nodes = true,
      .tautology = sourcemeta::core::JSON{true}};
  return PROFILE;
}

/// Draft 7 keeps everything Draft 6 has and adds the conditional triple, each
/// member of which holds one subschema. A `then` or an `else` without its
/// `if` says nothing, and the rules drop it before this runs, so the three
/// are only ever lifted together
auto draft7_profile() -> const Profile & {
  static const Profile PROFILE{
      .wrapper = "allOf",
      .container = "definitions",
      .entry_prefix = "#/definitions/",
      .mappings = {"properties", "patternProperties", "dependencies"},
      .singles = {"additionalProperties", "additionalItems", "not", "contains",
                  "propertyNames", "if", "then", "else"},
      .branches = {"items", "allOf", "anyOf", "oneOf"},
      .unique_branches = {"allOf", "anyOf"},
      .collapsible_branches = {"allOf", "anyOf", "oneOf"},
      .property_marker = false,
      .boolean_nodes = true,
      .tautology = sourcemeta::core::JSON{true}};
  return PROFILE;
}

/// 2019-09 renames the container to `$defs` and splits what Draft 7 spelled
/// with `dependencies` into `dependentSchemas` and `dependentRequired`, the
/// first of which still holds subschemas. It adds `contentSchema`, which holds
/// one too, and `minContains` alongside `contains`.
///
/// The keywords this dialect adds for annotation-dependent validation, and the
/// recursive reference that goes with them, are the ones `UNSUPPORTED_KEYWORDS`
/// names, so a document stating any of them is left alone rather than rewritten
auto modern_2019_09_profile() -> const Profile & {
  static const Profile PROFILE{
      .wrapper = "allOf",
      .container = "$defs",
      .entry_prefix = "#/$defs/",
      .mappings = {"properties", "patternProperties", "dependentSchemas"},
      .singles = {"additionalProperties", "additionalItems", "not", "contains",
                  "propertyNames", "if", "then", "else", "contentSchema"},
      .branches = {"items", "allOf", "anyOf", "oneOf"},
      .unique_branches = {"allOf", "anyOf"},
      .collapsible_branches = {"allOf", "anyOf", "oneOf"},
      .property_marker = false,
      .boolean_nodes = true,
      .tautology = sourcemeta::core::JSON{true}};
  return PROFILE;
}

/// The profile for a dialect, when the graph form covers it at all. Draft 3
/// hyper-schema shares the Draft 3 profile: by the time this runs the rules
/// have dropped the keywords its vocabulary adds, none of which takes part
/// in whether an instance is valid. The Draft 4 and Draft 6 hyper-schemas
/// have no such rule yet, so their `links` would be lifted as though they
/// were subschemas. The OpenAPI 3.0 Schema Object is turned down for the
/// same reason it is above: it frames as Draft 4 without being it
auto profile_for(const core::SchemaBaseDialect base_dialect,
                 const std::string_view dialect) -> const Profile * {
  switch (base_dialect) {
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_3:
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_3_HYPER:
      return &draft3_profile();
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_4:
      return is_openapi_3_0(dialect) ? nullptr : &draft4_profile();
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_6:
      return &draft6_profile();
    case core::SchemaBaseDialect::JSON_SCHEMA_DRAFT_7:
      return &draft7_profile();
    case core::SchemaBaseDialect::JSON_SCHEMA_2019_09:
      return &modern_2019_09_profile();
    default:
      return nullptr;
  }
}

/// The reference an entry amounts to, when the entry is nothing but a
/// reference: either on its own, or behind the one-element wrapper that this
/// pass leaves in place of a lifted subschema. Such a subschema is an edge of
/// the graph rather than a node of it
auto edge_reference(const sourcemeta::core::JSON &body, const Profile &profile)
    -> const sourcemeta::core::JSON * {
  if (!body.is_object() || body.size() != 1) {
    return nullptr;
  }

  if (body.defines("$ref")) {
    return &body.at("$ref");
  }

  if (!body.defines(profile.wrapper)) {
    return nullptr;
  }

  const auto &branches{body.at(profile.wrapper)};
  if (!branches.is_array() || branches.size() != 1) {
    return nullptr;
  }

  const auto &branch{branches.at(0)};
  if (branch.is_object() && branch.size() == 1 && branch.defines("$ref")) {
    return &branch.at("$ref");
  }

  return nullptr;
}

/// Whether the given body is an edge rather than a node. Only a reference
/// that stays inside the document can reach an entry, so one that leaves it
/// becomes an entry of its own and every edge really is an edge of the graph
auto is_edge(const sourcemeta::core::JSON &body, const Profile &profile)
    -> bool {
  const auto *reference{edge_reference(body, profile)};
  return reference != nullptr && reference->is_string() &&
         reference->to_string().starts_with('#');
}

/// What a subschema says, with the keywords that carry the graph itself taken
/// out. `definitions` holds other nodes rather than part of this one, and
/// where requiredness is a marker it belongs to the parent `properties`
/// rather than to the subschema it sits on
auto without_containers(sourcemeta::core::JSON body, const Profile &profile)
    -> sourcemeta::core::JSON {
  if (body.is_object()) {
    body.erase("$schema");
    body.erase(profile.container);
    if (profile.property_marker) {
      body.erase("required");
    }
  }

  return body;
}

/// Every place inside a node body where a reference can sit, as a pointer to
/// the `$ref` itself.
///
/// Whether a `$ref` is a reference at all depends on where it sits. The value
/// of an `enum` or a `default`, and of any extension keyword, is instance data
/// rather than a schema, so an object in there that happens to have a `$ref`
/// member says nothing about references and must be left exactly as it is.
/// Looking for `$ref` anywhere in a body would rewrite such a value, or fail
/// on one that names an entry that does not exist.
///
/// Members are read in key order so that the result never depends on the order
/// an object happens to store them in
auto collect_reference_slots(const sourcemeta::core::JSON &current,
                             const sourcemeta::core::Pointer &position,
                             const Profile &profile,
                             std::vector<sourcemeta::core::Pointer> &result)
    -> void {
  if (!current.is_object()) {
    return;
  }

  std::vector<sourcemeta::core::JSON::String> keys;
  keys.reserve(current.size());
  for (const auto &member : current.as_object()) {
    keys.push_back(member.first);
  }

  std::ranges::sort(keys);
  for (const auto &key : keys) {
    const auto &value{current.at(key)};
    if (key == "$ref") {
      if (value.is_string()) {
        result.push_back(position.concat(key));
      }
    } else if (profile.mappings.contains(key) && value.is_object()) {
      std::vector<sourcemeta::core::JSON::String> names;
      names.reserve(value.size());
      for (const auto &member : value.as_object()) {
        names.push_back(member.first);
      }

      std::ranges::sort(names);
      for (const auto &name : names) {
        collect_reference_slots(
            value.at(name), position.concat(key).concat(name), profile, result);
      }
    } else if (profile.singles.contains(key)) {
      collect_reference_slots(value, position.concat(key), profile, result);
    } else if (profile.branches.contains(key)) {
      if (value.is_array()) {
        for (std::size_t index = 0; index < value.size(); index++) {
          collect_reference_slots(
              value.at(index),
              position.concat(key).concat(
                  static_cast<core::Pointer::Token::Index>(index)),
              profile, result);
        }
      } else {
        collect_reference_slots(value, position.concat(key), profile, result);
      }
    }
  }
}

auto reference_slots(const sourcemeta::core::JSON &body, const Profile &profile)
    -> std::vector<sourcemeta::core::Pointer> {
  std::vector<sourcemeta::core::Pointer> result;
  collect_reference_slots(body, core::Pointer{}, profile, result);
  return result;
}

// Survey the schema for the subschemas that become graph nodes, the edges
// that carry a container of their own, and the references that become edges,
// and say whether it can be lifted at all: every subschema has to land on one
// spelling of one form the profile covers, and the document must not name
// itself. Having no nodes at all is not nothing to do: it means every
// subschema of the document is an edge, so every reference leads to another
// edge and round again, which lifting answers for rather than this
auto survey_nodes_and_links(
    const sourcemeta::core::JSON &schema,
    const sourcemeta::core::SchemaWalker &walker,
    const sourcemeta::core::SchemaResolver &resolver,
    const std::string_view default_dialect, const Profile *&profile,
    std::vector<core::Pointer> &nodes,
    std::vector<core::Pointer> &container_edges,
    std::vector<std::pair<core::Pointer, core::Pointer>> &links) -> bool {
  // A name the caller offers alongside the document stands for the one the
  // document declares, and by now there is none left to stand for: what the
  // references name was settled while the identifiers were still there.
  // Offering it again would name this document from the outside, and a
  // reference that reaches for that name from within would come back here
  // rather than go where it went before
  const core::SchemaFrame frame{core::SchemaFrame::Mode::References, schema,
                                walker, resolver, default_dialect};

  // Every subschema has to land on the same spelling of the form, and on
  // one the form covers at all. Draft 3 and its hyper-schema share a
  // profile: by now the rules have dropped everything the hyper-schema
  // vocabulary adds, none of which takes part in whether an instance is
  // valid
  bool unsupported{false};
  frame.for_each_subschema([&profile, &unsupported, &schema](
                               const core::SchemaFrame::Location &location)
                               -> void {
    const auto *current{profile_for(location.base_dialect, location.dialect)};
    if (current == nullptr || (profile != nullptr && profile != current)) {
      unsupported = true;
    } else {
      profile = current;
    }

    // A subschema cannot be moved out of a scope that still sets a base
    // URI, and an identifier still standing means the pass before this
    // one declined to erase any of them: it also declined to settle what
    // the references name, which it alone is told the name for
    const auto &body{core::get(schema, location.pointer)};
    if (body.is_object() &&
        body.defines(core::schema_identifier_keyword(location.base_dialect))) {
      unsupported = true;
    }
  });

  if (unsupported || profile == nullptr || names_itself(frame, schema) ||
      states_unsupported_keyword(frame, schema)) {
    return false;
  }

  frame.for_each_subschema(
      [&nodes, &container_edges, &schema,
       profile](const core::SchemaFrame::Location &location) -> void {
        const auto &body{core::get(schema, location.pointer)};
        if (!profile->boolean_nodes && body.is_boolean()) {
          return;
        }

        // The test runs on what the body would be once the container
        // keywords are stripped, so that a root already in graph form is
        // recognised as the wrapper it is
        if (is_edge(without_containers(body, *profile), *profile)) {
          // What the container held is a node of its own by now, so an edge
          // that still carries one would leave a node inside a node. A
          // marker is not a container: it says something about the parent
          // that holds the edge, and belongs where it is
          if (body.is_object() && body.defines(profile->container)) {
            container_edges.push_back(core::to_pointer(location.pointer));
          }

          return;
        }

        auto pointer{core::to_pointer(location.pointer)};
        if (!std::ranges::contains(nodes, pointer)) {
          nodes.push_back(std::move(pointer));
        }
      });

  // The frame is free to enumerate subschemas in any order, so fix one here
  // and let nothing downstream depend on which order that was
  std::ranges::sort(nodes, pointer_before);

  // An edge that carries a container can sit inside another that does too,
  // and the one that holds the other is rewritten last: replacing it leaves
  // nothing of what it held to reach for
  std::ranges::sort(container_edges, pointer_after);

  frame.for_each_reference(
      [&links, &frame](const core::SchemaReferenceType,
                       const core::WeakPointer &origin,
                       const core::SchemaFrame::Reference &reference) -> void {
        assert(!origin.empty() && origin.back().is_property());
        if (origin.back().to_property() != "$ref") {
          return;
        }

        const auto destination{frame.traverse(reference.destination)};
        if (destination.has_value()) {
          links.emplace_back(
              core::to_pointer(origin),
              core::to_pointer(destination.value().get().pointer));
        }
      });

  return true;
}

/// Where a chain of collapsed entries settles
auto collapsed_destination(std::size_t index,
                           const std::map<std::size_t, std::size_t> &collapsed)
    -> std::size_t {
  for (std::size_t hop = 0; hop <= collapsed.size(); hop++) {
    const auto match{collapsed.find(index)};
    if (match == collapsed.cend()) {
      break;
    }

    index = match->second;
  }

  return index;
}

/// Point every reference a body holds at what the entry it names is called
/// once the collapsed entries are gone
auto rewrite_entry_references(
    sourcemeta::core::JSON &body,
    const std::map<std::size_t, std::size_t> &collapsed,
    const std::map<std::size_t, std::size_t> &renamed,
    const Profile *const profile) -> void {
  for (const auto &slot : reference_slots(body, *profile)) {
    const auto entry{
        entry_number(core::get(body, slot), profile->entry_prefix)};
    if (!entry.has_value()) {
      continue;
    }

    const auto target{
        renamed.at(collapsed_destination(entry.value(), collapsed))};
    core::set(
        body, slot,
        sourcemeta::core::JSON{profile->entry_prefix + std::to_string(target)});
  }
}

/// The entries a body references, in the order the slots come out in
auto entry_targets(const sourcemeta::core::JSON &body,
                   const Profile *const profile,
                   std::vector<std::size_t> &result) -> void {
  for (const auto &slot : reference_slots(body, *profile)) {
    const auto entry{
        entry_number(core::get(body, slot), profile->entry_prefix)};
    if (entry.has_value()) {
      result.push_back(entry.value());
    }
  }
}

/// What a body says with the entries it references set aside
auto entry_skeleton(const sourcemeta::core::JSON &body,
                    const Profile *const profile) -> sourcemeta::core::JSON {
  auto result{body};
  for (const auto &slot : reference_slots(result, *profile)) {
    if (entry_number(core::get(result, slot), profile->entry_prefix)
            .has_value()) {
      core::set(result, slot, sourcemeta::core::JSON{""});
    }
  }

  return result;
}

/// Collect the groups the entry point reaches, in the order it reaches them
auto walk_groups(const std::size_t group,
                 const std::vector<std::size_t> &classes,
                 const std::vector<std::vector<std::size_t>> &outgoing,
                 const std::map<std::size_t, std::size_t> &representative,
                 std::vector<std::size_t> &walked) -> void {
  if (std::ranges::contains(walked, group)) {
    return;
  }

  walked.push_back(group);
  for (const auto target : outgoing.at(representative.at(group))) {
    walk_groups(classes.at(target), classes, outgoing, representative, walked);
  }
}

/// Point every reference a body holds at the entry its group is numbered as
auto relabel_entry(const sourcemeta::core::JSON &body,
                   const std::vector<std::size_t> &classes,
                   const std::map<std::size_t, std::size_t> &position,
                   const Profile *const profile) -> sourcemeta::core::JSON {
  auto result{body};
  for (const auto &slot : reference_slots(result, *profile)) {
    const auto entry{
        entry_number(core::get(result, slot), profile->entry_prefix)};
    if (!entry.has_value()) {
      continue;
    }

    core::set(result, slot,
              sourcemeta::core::JSON{
                  profile->entry_prefix +
                  std::to_string(position.at(classes.at(entry.value())))});
  }

  return result;
}

/// Merging entries can leave a disjunction or a conjunction listing the same
/// entry twice, which says nothing new, and dropping the repeat can leave one
/// entry where the keyword meant to offer a choice. A document can also arrive
/// with such a choice already. The rules answer for all of it, but they run
/// before any of this
auto settle_branches(sourcemeta::core::JSON &body, const Profile *const profile)
    -> void {
  if (!body.is_object()) {
    return;
  }

  for (const auto &keyword : profile->unique_branches) {
    auto *entries{body.try_at(keyword)};
    if (entries == nullptr || !entries->is_array()) {
      continue;
    }

    auto result{sourcemeta::core::JSON::make_array()};
    for (const auto &entry : entries->as_array()) {
      bool seen{false};
      for (const auto &kept : result.as_array()) {
        if (kept == entry) {
          seen = true;
          break;
        }
      }

      if (!seen) {
        result.push_back(entry);
      }
    }

    body.assign(keyword, std::move(result));
  }

  // A keyword that offers a choice of one entry asks for no more than that
  // entry, whether a repeat was dropped above or the document arrived with
  // a single branch that nothing could merge away. The entry it names
  // takes its place only where it stands alone, as a reference overrides
  // whatever sits beside it
  for (const auto &keyword : profile->collapsible_branches) {
    const auto *entries{body.try_at(keyword)};
    if (entries == nullptr || !entries->is_array() || entries->size() != 1 ||
        body.size() != 1) {
      continue;
    }

    auto only{entries->at(0)};
    body.into(std::move(only));
    return;
  }
}

/// A reference can target a subschema that is itself an edge, so follow such a
/// chain through to the node it ultimately reaches
auto resolve_to_node(
    const sourcemeta::core::Pointer &start,
    const std::vector<sourcemeta::core::Pointer> &nodes,
    const std::vector<
        std::pair<sourcemeta::core::Pointer, sourcemeta::core::Pointer>> &links,
    const Profile *const profile) -> std::optional<std::size_t> {
  static const core::JSON::String REF_KEYWORD{"$ref"};

  auto target{start};
  for (std::size_t hop = 0; hop <= links.size(); hop++) {
    const auto match{std::ranges::find(nodes, target)};
    if (match != nodes.end()) {
      return static_cast<std::size_t>(match - nodes.begin());
    }

    const auto direct{
        std::ranges::find_if(links, [&target](const auto &entry) -> bool {
          return entry.first == target.concat({REF_KEYWORD});
        })};
    if (direct != links.end()) {
      target = direct->second;
      continue;
    }

    const auto wrapped{std::ranges::find_if(
        links, [&target, profile](const auto &entry) -> bool {
          return entry.first ==
                 target.concat({profile->wrapper,
                                static_cast<core::Pointer::Token::Index>(0),
                                REF_KEYWORD});
        })};
    if (wrapped != links.end()) {
      target = wrapped->second;
      continue;
    }

    break;
  }

  return std::nullopt;
}

/// The innermost node that contains the given pointer, if any
auto enclosing_node(const sourcemeta::core::Pointer &pointer,
                    const std::vector<sourcemeta::core::Pointer> &nodes)
    -> std::optional<std::size_t> {
  std::optional<std::size_t> result;
  for (std::size_t index = 0; index < nodes.size(); index++) {
    if (pointer.starts_with(nodes.at(index)) &&
        (!result.has_value() ||
         nodes.at(index).size() > nodes.at(result.value()).size())) {
      result = index;
    }
  }

  return result;
}

/// An edge as the document spells it, which on these drafts may have to carry
/// the marker its target leaves behind
auto edge_to(sourcemeta::core::JSON reference,
             const sourcemeta::core::JSON &target,
             const sourcemeta::core::Pointer &position,
             const Profile *const profile) -> sourcemeta::core::JSON {
  // A list of names on the object leaves nothing behind
  if (!profile->property_marker) {
    return reference;
  }

  // A marker is read by the parent `properties`, and these drafts ignore
  // the siblings of a `$ref`, so it can neither travel into the entry nor
  // sit next to the reference. It stays behind, wrapping it
  const auto *marker{target.is_object() ? target.try_at("required") : nullptr};
  // Anywhere but a property entry the marker means nothing at all, so
  // a subschema under `items` or `additionalProperties` loses it
  const auto under_properties{
      position.size() >= 2 && position.at(position.size() - 2).is_property() &&
      position.at(position.size() - 2).to_property() == "properties"};
  if (marker == nullptr || !under_properties) {
    return reference;
  }

  auto wrapper{sourcemeta::core::JSON::make_object()};
  wrapper.assign("required", *marker);
  auto branches{sourcemeta::core::JSON::make_array()};
  branches.push_back(std::move(reference));
  wrapper.assign(profile->wrapper, std::move(branches));
  return wrapper;
}

/// An edge that names the entry standing for the given node
auto link_to(const std::size_t index, const sourcemeta::core::JSON &target,
             const sourcemeta::core::Pointer &position,
             const Profile *const profile) -> sourcemeta::core::JSON {
  auto reference{sourcemeta::core::JSON::make_object()};
  reference.assign("$ref", sourcemeta::core::JSON{profile->entry_prefix +
                                                  std::to_string(index)});
  return edge_to(std::move(reference), target, position, profile);
}

/// Rewrite a document into its graph form: every subschema becomes an entry
/// of a single `definitions` at the root, nesting is replaced by references
/// between those entries, and the root becomes a wrapper that references the
/// entry standing for the document.
///
/// Like identifier elimination, this only applies to documents written in one
/// dialect the form covers throughout, and it runs once the rules have
/// finished reshaping the schema
// Lifting runs as a sequence of phases over one graph, and every phase
// reads and writes the same handful of tables, so the shape of it is a
// list of steps rather than a tree of calls. The two pieces that stand on
// their own are already out, and taking the rest apart would hand each
// phase six or more of those tables and bury the order they run in
// NOLINTNEXTLINE(readability-function-cognitive-complexity)
auto lift_subschemas(sourcemeta::core::JSON &schema,
                     const sourcemeta::core::SchemaWalker &walker,
                     const sourcemeta::core::SchemaResolver &resolver,
                     const std::string_view default_dialect) -> void {
  if (!schema.is_object()) {
    return;
  }

  const Profile *profile{nullptr};
  std::vector<core::Pointer> nodes;
  // The edges that carry a container of their own, which has to go once what
  // it held has been lifted
  std::vector<core::Pointer> container_edges;
  // Every reference the document declares, before edges are followed through
  std::vector<std::pair<core::Pointer, core::Pointer>> links;
  std::vector<std::pair<core::Pointer, std::size_t>> reference_targets;

  if (!survey_nodes_and_links(schema, walker, resolver, default_dialect,
                              profile, nodes, container_edges, links)) {
    return;
  }

  // A reference whose chain goes round in circles without ever reaching a
  // subschema that says anything never gets to assert anything either, so it
  // is the schema every instance satisfies written the long way round. Each one
  // is replaced by that schema, as the dialect spells it, and the pass starts
  // over, since the document it framed has changed underneath it. Every round
  // takes a reference away, so this ends
  std::vector<core::Pointer> vacuous;
  for (const auto &entry : links) {
    const auto destination{
        resolve_to_node(entry.second, nodes, links, profile)};
    if (destination.has_value()) {
      reference_targets.emplace_back(entry.first, destination.value());
    } else {
      vacuous.push_back(entry.first.initial());
    }
  }

  if (!vacuous.empty()) {
    for (const auto &pointer : vacuous) {
      core::set(schema, pointer, profile->tautology);
    }

    lift_subschemas(schema, walker, resolver, default_dialect);
    return;
  }

  const auto entry_node{
      resolve_to_node(core::Pointer{}, nodes, links, profile)};
  if (!entry_node.has_value()) {
    return;
  }

  const auto root{entry_node.value()};

  // The entries that survive are renamed below, in the order the graph is
  // walked, so the names given here never reach the result. They are simply
  // named by position
  auto definitions{sourcemeta::core::JSON::make_object()};
  for (std::size_t index = 0; index < nodes.size(); index++) {
    const auto &pointer{nodes.at(index)};
    auto body{core::get(schema, pointer)};

    for (std::size_t other = 0; other < nodes.size(); other++) {
      if (other == index || !nodes.at(other).starts_with(pointer) ||
          enclosing_node(nodes.at(other).initial(), nodes) != index) {
        continue;
      }

      const auto position{nodes.at(other).resolve_from(pointer)};
      core::set(body, position,
                link_to(other, core::get(schema, nodes.at(other)), position,
                        profile));
    }

    for (const auto &entry : reference_targets) {
      if (!entry.first.starts_with(pointer) ||
          enclosing_node(entry.first.initial(), nodes) != index) {
        continue;
      }

      core::set(body, entry.first.resolve_from(pointer),
                sourcemeta::core::JSON{profile->entry_prefix +
                                       std::to_string(entry.second)});
    }

    // An edge that carried a container of its own has had what it held lifted
    // by now, so what is left of it is the reference, spelled the way every
    // other edge of the graph is spelled
    for (const auto &edge : container_edges) {
      if (!edge.starts_with(pointer) ||
          enclosing_node(edge.initial(), nodes) != index) {
        continue;
      }

      const auto position{edge.resolve_from(pointer)};
      const auto &target{core::get(body, position)};
      const auto stripped{without_containers(target, *profile)};
      const auto *reference{edge_reference(stripped, *profile)};
      if (reference == nullptr) {
        continue;
      }

      auto bare{sourcemeta::core::JSON::make_object()};
      bare.assign("$ref", *reference);
      core::set(body, position,
                edge_to(std::move(bare), target, position, profile));
    }

    if (body.is_object()) {
      body.erase("$schema");
      if (profile->property_marker) {
        body.erase("required");
      }
      // Every entry of the container is a node of its own, so the container
      // is not part of any body. Leaving it in would make a later pass lift
      // the same entries again
      body.erase(profile->container);
    }

    definitions.assign(std::to_string(index), std::move(body));
  }

  // Collapsing an edge can leave a body that is an edge itself, and so can
  // merging two entries into one, so each step gives the other more to do.
  // Repeat them until neither changes anything, otherwise canonicalising a
  // second time would keep going where the first time stopped
  auto entry_point{root};
  for (std::size_t round = 0; round <= nodes.size(); round++) {
    const auto before{definitions};

    // A body only turns into an edge once its own children have been lifted,
    // so edges are collapsed here rather than when the nodes were chosen:
    // every reference to such an entry is pointed at whatever it referenced,
    // and the entry itself goes away
    std::map<std::size_t, std::size_t> collapsed;
    for (const auto &entry : definitions.as_object()) {
      const auto *reference{edge_reference(entry.second, *profile)};
      if (reference == nullptr) {
        continue;
      }

      const auto target{entry_number(*reference, profile->entry_prefix)};
      if (target.has_value()) {
        collapsed.emplace(std::stoull(entry.first), target.value());
      }
    }

    // A chain of edges that comes back to where it started never reaches a
    // body that says anything, so a reference into it asserts nothing: the
    // schema every instance satisfies, as the dialect spells it. The entry the
    // chain settles on becomes that schema, which both gives every reference
    // into the circle somewhere to point and leaves the circle behind
    std::vector<std::size_t> circular;
    for (const auto &entry : collapsed) {
      const auto target{collapsed_destination(entry.first, collapsed)};
      if (collapsed.contains(target) &&
          !std::ranges::contains(circular, target)) {
        circular.push_back(target);
      }
    }

    if (!circular.empty()) {
      for (const auto index : circular) {
        definitions.at(std::to_string(index)).into(profile->tautology);
      }

      continue;
    }

    // What each surviving entry is called once the collapsed ones are gone
    std::map<std::size_t, std::size_t> renamed;
    for (const auto &entry : definitions.as_object()) {
      const auto index{std::stoull(entry.first)};
      if (!collapsed.contains(index)) {
        renamed.emplace(index, renamed.size());
      }
    }

    auto surviving{sourcemeta::core::JSON::make_object()};
    for (const auto &entry : renamed) {
      auto body{definitions.at(std::to_string(entry.first))};
      rewrite_entry_references(body, collapsed, renamed, profile);
      surviving.assign(std::to_string(entry.second), std::move(body));
    }

    definitions = std::move(surviving);
    const auto collapsed_entry{
        renamed.at(collapsed_destination(entry_point, collapsed))};

    // Entries that say the same thing become one entry, which is what makes
    // this a graph rather than a tree: every empty schema, for instance, ends
    // up as a single node that everything else references.
    //
    // Two entries say the same thing when their bodies match once references
    // are set aside, and when the entries those references lead to also say the
    // same thing. That is a fixpoint, so start by assuming every body that
    // matches is the same entry, then keep splitting entries whose references
    // disagree until nothing splits any more
    std::vector<sourcemeta::core::JSON> bodies;
    bodies.reserve(definitions.size());
    for (std::size_t index = 0; index < definitions.size(); index++) {
      bodies.push_back(definitions.at(std::to_string(index)));
    }

    // The order the references come out in decides the numbering, so it must
    // not depend on the order an object happens to store its members in.
    // Reading them by sorted key gives the same answer however the object was
    // built
    // Only the references this pass produced are set aside. A reference that
    // leaves the document names no entry, so it stays part of what the body
    // says: two entries that point at different documents are not the same
    std::vector<std::vector<std::size_t>> outgoing{bodies.size()};
    std::vector<std::size_t> classes(bodies.size(), 0);
    std::vector<sourcemeta::core::JSON> shapes;
    for (std::size_t index = 0; index < bodies.size(); index++) {
      entry_targets(bodies.at(index), profile, outgoing.at(index));
      auto shape{entry_skeleton(bodies.at(index), profile)};
      const auto match{std::ranges::find(shapes, shape)};
      if (match == shapes.end()) {
        classes.at(index) = shapes.size();
        shapes.push_back(std::move(shape));
      } else {
        classes.at(index) = static_cast<std::size_t>(match - shapes.begin());
      }
    }

    while (true) {
      std::vector<std::vector<std::size_t>> signatures;
      std::vector<std::size_t> refined(bodies.size(), 0);
      for (std::size_t index = 0; index < bodies.size(); index++) {
        std::vector<std::size_t> signature{classes.at(index)};
        for (const auto target : outgoing.at(index)) {
          signature.push_back(classes.at(target));
        }

        const auto match{std::ranges::find(signatures, signature)};
        if (match == signatures.end()) {
          refined.at(index) = signatures.size();
          signatures.push_back(std::move(signature));
        } else {
          refined.at(index) =
              static_cast<std::size_t>(match - signatures.begin());
        }
      }

      if (refined == classes) {
        break;
      }

      classes = std::move(refined);
    }

    // One entry stands for each group, and the order comes from walking the
    // graph from the entry point, so that it depends on what the nodes say
    // rather than on where they happened to come from
    std::map<std::size_t, std::size_t> representative;
    for (std::size_t index = 0; index < bodies.size(); index++) {
      representative.emplace(classes.at(index), index);
    }

    std::vector<std::size_t> walked;
    // Only what the entry point reaches is part of the graph. An entry
    // nothing reaches says nothing about any instance, and keeping it would
    // leave a second pass with something to take away
    walk_groups(classes.at(collapsed_entry), classes, outgoing, representative,
                walked);

    std::map<std::size_t, std::size_t> position;
    for (std::size_t index = 0; index < walked.size(); index++) {
      position.emplace(walked.at(index), index);
    }

    // Merging entries can leave a disjunction or a conjunction listing the same
    // entry twice, which says nothing new, and dropping the repeat can leave
    // one entry where the keyword meant to offer a choice. A document can also
    // arrive with such a choice already. The rules answer for all of it, but
    // they run before any of this
    // The entries are written in the order they are numbered, so that the same
    // graph always comes out spelled the same way. Following the order the
    // groups were named in would instead follow where the nodes came from, and
    // a document already in graph form names its nodes after the entries it
    // holds, leaving `10` ahead of `2`
    auto merged{sourcemeta::core::JSON::make_object()};
    for (std::size_t index = 0; index < walked.size(); index++) {
      auto body{relabel_entry(bodies.at(representative.at(walked.at(index))),
                              classes, position, profile)};
      settle_branches(body, profile);
      merged.assign(std::to_string(index), std::move(body));
    }

    const auto next{position.at(classes.at(collapsed_entry))};
    const auto settled{next == entry_point && merged == before};
    definitions = std::move(merged);
    entry_point = next;
    if (settled) {
      break;
    }
  }

  auto result{sourcemeta::core::JSON::make_object()};
  if (schema.defines("$schema")) {
    result.assign("$schema", schema.at("$schema"));
  }

  auto wrapper{sourcemeta::core::JSON::make_array()};
  auto reference{sourcemeta::core::JSON::make_object()};
  reference.assign("$ref", sourcemeta::core::JSON{profile->entry_prefix +
                                                  std::to_string(entry_point)});
  wrapper.push_back(std::move(reference));
  result.assign(profile->wrapper, std::move(wrapper));
  result.assign(profile->container, std::move(definitions));
  schema.into(std::move(result));
}

#include "helpers.h"
#include "rules/additional_items_implicit.h"
#include "rules/allof_false_simplify.h"
#include "rules/allof_merge_compatible_branches.h"
#include "rules/anyof_false_simplify.h"
#include "rules/anyof_remove_false_schemas.h"
#include "rules/anyof_true_simplify.h"
#include "rules/comment_drop.h"
#include "rules/const_as_enum.h"
#include "rules/const_in_enum.h"
#include "rules/const_with_type.h"
#include "rules/content_media_type_without_encoding.h"
#include "rules/content_schema_without_media_type.h"
#include "rules/definitions_to_defs.h"
#include "rules/dependencies_property_tautology.h"
#include "rules/dependencies_to_any_of.h"
#include "rules/dependencies_to_extends_disallow.h"
#include "rules/dependent_required_tautology.h"
#include "rules/dependent_required_to_any_of.h"
#include "rules/dependent_schemas_to_any_of.h"
#include "rules/deprecated_false_drop.h"
#include "rules/disallow_array_to_extends.h"
#include "rules/disallow_double_negation.h"
#include "rules/disallow_extends_to_type.h"
#include "rules/disallow_narrows_type.h"
#include "rules/disallow_to_array_of_schemas.h"
#include "rules/disallow_type_union_to_extends.h"
#include "rules/divisible_by_implicit.h"
#include "rules/double_negation_elimination.h"
#include "rules/draft3_type_any.h"
#include "rules/draft_official_dialect_with_https.h"
#include "rules/draft_official_dialect_without_empty_fragment.h"
#include "rules/draft_ref_siblings.h"
#include "rules/drop_allof_empty_schemas.h"
#include "rules/drop_extends_empty_schemas.h"
#include "rules/duplicate_allof_branches.h"
#include "rules/duplicate_anyof_branches.h"
#include "rules/duplicate_disallow_entries.h"
#include "rules/duplicate_enum_values.h"
#include "rules/duplicate_required_values.h"
#include "rules/duplicate_type_entries.h"
#include "rules/dynamic_ref_to_static_ref.h"
#include "rules/else_without_if.h"
#include "rules/empty_definitions_drop.h"
#include "rules/empty_defs_drop.h"
#include "rules/empty_dependencies_drop.h"
#include "rules/empty_dependent_required_drop.h"
#include "rules/empty_dependent_schemas_drop.h"
#include "rules/empty_disallow_drop.h"
#include "rules/empty_items_to_additional_items.h"
#include "rules/empty_object_as_true.h"
#include "rules/empty_required_drop.h"
#include "rules/enum_drop_redundant_validation.h"
#include "rules/enum_filter_by_type.h"
#include "rules/enum_split_by_type.h"
#include "rules/enum_with_type.h"
#include "rules/equal_numeric_bounds_to_const.h"
#include "rules/equal_numeric_bounds_to_enum.h"
#include "rules/exclusive_bounds_false_drop.h"
#include "rules/exclusive_maximum_boolean_integer_fold.h"
#include "rules/exclusive_maximum_integer_to_maximum.h"
#include "rules/exclusive_maximum_number_and_maximum.h"
#include "rules/exclusive_minimum_boolean_integer_fold.h"
#include "rules/exclusive_minimum_integer_to_minimum.h"
#include "rules/exclusive_minimum_number_and_minimum.h"
#include "rules/extends_to_array.h"
#include "rules/false_to_negation.h"
#include "rules/flatten_nested_allof.h"
#include "rules/flatten_nested_anyof.h"
#include "rules/flatten_nested_extends.h"
#include "rules/hyper_schema_keywords_drop.h"
#include "rules/if_then_else_implicit.h"
#include "rules/if_without_then_else.h"
#include "rules/ignored_metaschema.h"
#include "rules/implicit_contains_keywords.h"
#include "rules/implicit_object_keywords.h"
#include "rules/inline_single_use_ref.h"
#include "rules/items_implicit.h"
#include "rules/max_contains_covered_by_max_items.h"
#include "rules/max_contains_without_contains.h"
#include "rules/maximum_real_for_integer.h"
#include "rules/metadata_keywords_drop.h"
#include "rules/min_contains_without_contains.h"
#include "rules/min_items_given_min_contains.h"
#include "rules/min_length_implicit.h"
#include "rules/min_properties_covered_by_required.h"
#include "rules/minimum_real_for_integer.h"
#include "rules/modern_official_dialect_with_empty_fragment.h"
#include "rules/modern_official_dialect_with_http.h"
#include "rules/multiple_of_implicit.h"
#include "rules/non_applicable_additional_items.h"
#include "rules/non_applicable_disallow_types.h"
#include "rules/non_applicable_enum_validation_keywords.h"
#include "rules/non_applicable_type_specific_keywords.h"
#include "rules/not_false.h"
#include "rules/oneof_false_simplify.h"
#include "rules/oneof_to_anyof_disjoint_types.h"
#include "rules/orphan_definitions.h"
#include "rules/recursive_anchor_false_drop.h"
#include "rules/required_properties_in_properties.h"
#include "rules/required_property_implicit.h"
#include "rules/required_to_extends.h"
#include "rules/single_branch_allof.h"
#include "rules/single_branch_anyof.h"
#include "rules/single_branch_oneof.h"
#include "rules/single_type_array.h"
#include "rules/then_without_if.h"
#include "rules/type_array_to_any_of.h"
#include "rules/type_boolean_as_enum.h"
#include "rules/type_inherit_in_place.h"
#include "rules/type_null_as_enum.h"
#include "rules/type_union_distribute_keywords.h"
#include "rules/type_union_implicit.h"
#include "rules/type_union_to_schemas.h"
#include "rules/type_with_applicator_to_allof.h"
#include "rules/type_with_applicator_to_extends.h"
#include "rules/unevaluated_items_to_items.h"
#include "rules/unevaluated_properties_to_additional_properties.h"
#include "rules/unknown_keywords_drop.h"
#include "rules/unknown_keywords_prefix.h"
#include "rules/unknown_local_ref.h"
#include "rules/unknown_type_names.h"
#include "rules/unnecessary_allof_ref_wrapper_draft.h"
#include "rules/unnecessary_extends_ref_wrapper.h"
#include "rules/unsatisfiable_drop_validation.h"
#include "rules/unsatisfiable_empty_enum.h"
#include "rules/unsatisfiable_empty_type_union.h"
#include "rules/unsatisfiable_exclusive_equal_bounds.h"
#include "rules/unsatisfiable_in_place_applicator_type.h"
#include "rules/unsatisfiable_type_and_enum.h"

#undef ONLY_CONTINUE_IF

} // namespace

auto canonicalize(sourcemeta::core::JSON &schema,
                  const sourcemeta::core::SchemaWalker &walker,
                  const sourcemeta::core::SchemaResolver &resolver,
                  const std::string_view default_dialect,
                  const std::string_view default_id) -> void {
  // A boolean document declares nothing, so the only dialect it can be read in
  // is the one the caller offers alongside. Framing one without that name
  // would ask for a base dialect that nothing settles, which is why the rules
  // below leave such a document alone rather than frame it
  if (schema.is_object() || !default_dialect.empty()) {
    const core::SchemaFrame frame{core::SchemaFrame::Mode::Locations,
                                  schema,
                                  walker,
                                  resolver,
                                  default_dialect,
                                  default_id,
                                  core::SchemaFrame::IdentifierMode::Fallback};

    // Every resource the document holds has to be one this pass covers, not
    // just the one at the top: a resource of an older draft embedded in a
    // newer document is reached by the same rules, and nothing checks what
    // they make of it. The question is put to the base dialect rather than to
    // the name the document spells, so that every spelling of the same draft
    // is caught, and caught before a rule can normalise one into another
    if (frame.any_subschema(
            [](const core::SchemaFrame::Location &location) -> bool {
              return is_older_than_draft3(location.base_dialect);
            })) {
      throw core::SchemaError(
          "Cannot canonicalise a JSON Schema older than Draft 3");
    }

    // What a reference overrides at the top of a document includes the dialect
    // the document names and the container the reference itself goes through,
    // so reading such a document means picking which of the two to honour.
    // Taking the name on trust is a guess about a document that says nothing
    // anyone may read, and dropping it leaves the reference pointing at a
    // container that is no longer there. Bundling in the dependency refuses the
    // same spelling rather than choose. The document is turned down as it came
    // in, before a rule that drops a keyword can take the last sibling away and
    // leave something that passes for a document naming nothing but a reference
    if (schema.is_object() && schema.size() > 1 && schema.defines("$ref")) {
      const auto root{frame.root_location()};
      if (root.has_value() && reference_overrides_siblings(frame.vocabularies(
                                  root.value().get(), resolver))) {
        throw core::SchemaError(
            "Cannot canonicalise a JSON Schema Draft 7 or older with a "
            "top-level `$ref` (which overrides sibling keywords) without "
            "introducing undefined behavior");
      }
    }

    // A dialect that reads one of these keywords without the vocabulary that
    // spells what it turns into leaves the pass with nothing to write, and the
    // rule that would carry it out only reaches the subschema once earlier
    // rules have rewritten what sits beside it. Asking here hands such a
    // document back as it came in
    frame.for_each_subschema(
        [&frame, &schema,
         &resolver](const core::SchemaFrame::Location &location) -> void {
          const auto &subschema{core::get(schema, location.pointer)};
          const auto &vocabularies{frame.vocabularies(location, resolver)};
          if (dependent_required_without_applicator(subschema, vocabularies)) {
            throw core::SchemaError("Cannot canonicalise `dependentRequired` "
                                    "without the Applicator vocabulary");
          }

          if (dependent_schemas_without_validation(subschema, vocabularies)) {
            throw core::SchemaError("Cannot canonicalise `dependentSchemas` "
                                    "without the Validation vocabulary");
          }
        });
  }

  std::vector<Rule> rules;
  rules.reserve(128);
  rules.push_back(make_rule<ExclusiveMinimumBooleanIntegerFold>());
  rules.push_back(make_rule<ExclusiveMaximumBooleanIntegerFold>());
  rules.push_back(make_rule<UnsatisfiableExclusiveEqualBounds>());
  rules.push_back(make_rule<CommentDrop>());
  rules.push_back(make_rule<HyperSchemaKeywordsDrop>());
  rules.push_back(make_rule<MetadataKeywordsDrop>());
  rules.push_back(make_rule<DeprecatedFalseDrop>());
  rules.push_back(make_rule<RecursiveAnchorFalseDrop>());
  rules.push_back(make_rule<UnevaluatedItemsToItems>());
  rules.push_back(make_rule<UnevaluatedPropertiesToAdditionalProperties>());
  rules.push_back(make_rule<IfThenElseImplicit>());
  rules.push_back(make_rule<ImplicitObjectKeywords>());
  rules.push_back(make_rule<ImplicitContainsKeywords>());
  rules.push_back(make_rule<ExtendsToArray>());
  rules.push_back(make_rule<DisallowToArrayOfSchemas>());
  rules.push_back(make_rule<InlineSingleUseRef>());
  rules.push_back(make_rule<AllOfMergeCompatibleBranches>());
  rules.push_back(make_rule<TypeInheritInPlace>());
  rules.push_back(make_rule<TypeUnionImplicit>());
  rules.push_back(make_rule<UnknownTypeNames>());
  rules.push_back(make_rule<TypeArrayToAnyOf>());
  rules.push_back(make_rule<DefinitionsToDefs>());
  rules.push_back(make_rule<ContentMediaTypeWithoutEncoding>());
  rules.push_back(make_rule<ContentSchemaWithoutMediaType>());
  rules.push_back(make_rule<DraftOfficialDialectWithHttps>());
  rules.push_back(make_rule<DraftOfficialDialectWithoutEmptyFragment>());
  rules.push_back(make_rule<NonApplicableTypeSpecificKeywords>());
  rules.push_back(make_rule<NonApplicableDisallowTypes>());
  rules.push_back(make_rule<DisallowNarrowsType>());
  rules.push_back(make_rule<AnyOfRemoveFalseSchemas>());
  rules.push_back(make_rule<AnyOfTrueSimplify>());
  rules.push_back(make_rule<DuplicateAllOfBranches>());
  rules.push_back(make_rule<DuplicateAnyOfBranches>());
  rules.push_back(make_rule<FlattenNestedAllOf>());
  rules.push_back(make_rule<FlattenNestedExtends>());
  rules.push_back(make_rule<FlattenNestedAnyOf>());
  rules.push_back(make_rule<Draft3TypeAny>());
  rules.push_back(make_rule<UnsatisfiableInPlaceApplicatorType>());
  rules.push_back(make_rule<AllOfFalseSimplify>());
  rules.push_back(make_rule<AnyOfFalseSimplify>());
  rules.push_back(make_rule<OneOfFalseSimplify>());
  rules.push_back(make_rule<DoubleNegationElimination>());
  rules.push_back(make_rule<OneOfToAnyOfDisjointTypes>());
  rules.push_back(make_rule<UnsatisfiableDropValidation>());
  rules.push_back(make_rule<ElseWithoutIf>());
  rules.push_back(make_rule<IfWithoutThenElse>());
  rules.push_back(make_rule<IgnoredMetaschema>());
  rules.push_back(make_rule<MaxContainsWithoutContains>());
  rules.push_back(make_rule<MinContainsWithoutContains>());
  rules.push_back(make_rule<FalseToNegation>());
  rules.push_back(make_rule<NotFalse>());
  rules.push_back(make_rule<ThenWithoutIf>());
  rules.push_back(make_rule<DependenciesPropertyTautology>());
  rules.push_back(make_rule<DependentRequiredTautology>());
  rules.push_back(make_rule<EqualNumericBoundsToEnum>());
  rules.push_back(make_rule<MaximumRealForInteger>());
  rules.push_back(make_rule<MinimumRealForInteger>());
  rules.push_back(make_rule<SingleTypeArray>());
  rules.push_back(make_rule<EnumWithType>());
  rules.push_back(make_rule<NonApplicableEnumValidationKeywords>());
  rules.push_back(make_rule<DuplicateEnumValues>());
  rules.push_back(make_rule<DuplicateRequiredValues>());
  rules.push_back(make_rule<ConstWithType>());
  rules.push_back(make_rule<ConstInEnum>());
  rules.push_back(make_rule<NonApplicableAdditionalItems>());
  rules.push_back(make_rule<ModernOfficialDialectWithEmptyFragment>());
  rules.push_back(make_rule<ModernOfficialDialectWithHttp>());
  rules.push_back(make_rule<ExclusiveMaximumNumberAndMaximum>());
  rules.push_back(make_rule<ExclusiveMinimumNumberAndMinimum>());
  rules.push_back(make_rule<ExclusiveBoundsFalseDrop>());
  rules.push_back(make_rule<DraftRefSiblings>());
  rules.push_back(make_rule<DynamicRefToStaticRef>());
  rules.push_back(make_rule<UnknownKeywordsPrefix>());
  rules.push_back(make_rule<UnknownKeywordsDrop>());
  rules.push_back(make_rule<UnknownLocalRef>());
  rules.push_back(make_rule<RequiredPropertiesInProperties>());
  rules.push_back(make_rule<OrphanDefinitions>());
  rules.push_back(make_rule<ConstAsEnum>());
  rules.push_back(make_rule<EqualNumericBoundsToConst>());
  rules.push_back(make_rule<ExclusiveMaximumIntegerToMaximum>());
  rules.push_back(make_rule<ExclusiveMinimumIntegerToMinimum>());
  rules.push_back(make_rule<TypeBooleanAsEnum>());
  rules.push_back(make_rule<TypeNullAsEnum>());
  rules.push_back(make_rule<MaxContainsCoveredByMaxItems>());
  rules.push_back(make_rule<MinItemsGivenMinContains>());
  rules.push_back(make_rule<MinPropertiesCoveredByRequired>());
  rules.push_back(make_rule<MinLengthImplicit>());
  rules.push_back(make_rule<MultipleOfImplicit>());
  rules.push_back(make_rule<DivisibleByImplicit>());
  rules.push_back(make_rule<ItemsImplicit>());
  rules.push_back(make_rule<UnnecessaryAllOfRefWrapperDraft>());
  rules.push_back(make_rule<UnnecessaryExtendsRefWrapper>());
  rules.push_back(make_rule<DropAllOfEmptySchemas>());
  rules.push_back(make_rule<DropExtendsEmptySchemas>());
  rules.push_back(make_rule<EmptyObjectAsTrue>());
  rules.push_back(make_rule<UnsatisfiableEmptyEnum>());
  rules.push_back(make_rule<UnsatisfiableEmptyTypeUnion>());
  rules.push_back(make_rule<UnsatisfiableTypeAndEnum>());
  rules.push_back(make_rule<EnumFilterByType>());
  rules.push_back(make_rule<TypeUnionToSchemas>());
  rules.push_back(make_rule<TypeUnionDistributeKeywords>());
  rules.push_back(make_rule<DependenciesToAnyOf>());
  rules.push_back(make_rule<DependenciesToExtendsDisallow>());
  rules.push_back(make_rule<DependentSchemasToAnyOf>());
  rules.push_back(make_rule<DependentRequiredToAnyOf>());
  rules.push_back(make_rule<EnumDropRedundantValidation>());
  rules.push_back(make_rule<EnumSplitByType>());
  rules.push_back(make_rule<TypeWithApplicatorToAllOf>());
  rules.push_back(make_rule<TypeWithApplicatorToExtends>());
  rules.push_back(make_rule<EmptyDefinitionsDrop>());
  rules.push_back(make_rule<EmptyDefsDrop>());
  rules.push_back(make_rule<EmptyDependenciesDrop>());
  rules.push_back(make_rule<EmptyDependentSchemasDrop>());
  rules.push_back(make_rule<EmptyDependentRequiredDrop>());
  rules.push_back(make_rule<EmptyDisallowDrop>());
  rules.push_back(make_rule<EmptyItemsToAdditionalItems>());
  rules.push_back(make_rule<EmptyRequiredDrop>());
  rules.push_back(make_rule<AdditionalItemsImplicit>());
  rules.push_back(make_rule<RequiredPropertyImplicit>());
  rules.push_back(make_rule<DuplicateDisallowEntries>());
  rules.push_back(make_rule<DuplicateTypeEntries>());
  rules.push_back(make_rule<DisallowArrayToExtends>());
  rules.push_back(make_rule<DisallowExtendsToType>());
  rules.push_back(make_rule<DisallowTypeUnionToExtends>());
  rules.push_back(make_rule<DisallowDoubleNegation>());
  rules.push_back(make_rule<RequiredToExtends>());
  rules.push_back(make_rule<SingleBranchAllOf>());
  rules.push_back(make_rule<SingleBranchAnyOf>());
  rules.push_back(make_rule<SingleBranchOneOf>());
  // A rule declines to take a keyword away while a reference points into it,
  // since taking it away then would leave the reference pointing at nothing.
  // Lifting afterwards gives what the reference asked for an entry of its own
  // and sends the reference there, which leaves the keyword saying nothing
  // with nothing pointing at it any longer. Only another round sees that, and
  // the round that sees nothing is the cheap one: every rule declines on the
  // first walk, and lifting finds the form it has already produced
  // Once, before the rules, and for the same reason the refusals above come
  // first: the slot a `$recursiveRef` resolves to is read off the identifiers
  // and the anchors, and a rule that normalises either of those away would
  // leave the question unanswerable. Doing it here also keeps the rounds below
  // free of a pass that rewrites references across the whole document
  eliminate_recursive_references(schema, walker, resolver, default_dialect,
                                 default_id);

  core::JSON::String effective_id{default_id};
  for (std::size_t round = 0; round < MAXIMUM_ROUNDS; round++) {
    auto previous{schema};

    // Every round has to read the references the way the first round read
    // them, which means seeing the document under the name it answered to
    // then: its own identifier where it had one, and the name its caller gave
    // it otherwise. Handing a later round anything else turns a reference that
    // reached outside the document into one that reaches the document itself,
    // or the other way about
    const std::string_view round_id{
        round == 0 ? default_id : std::string_view{effective_id}};

    apply(rules, schema, walker, resolver, default_dialect, round_id);

    // Identifiers are removed last, once no rule will reshape the schema
    // again. Removing them first would hand the rules references that are
    // plain JSON Pointers, which some of them do not yet preserve when they
    // move or copy the subschemas those pointers go through
    effective_id = eliminate_identifiers(schema, walker, resolver,
                                         default_dialect, round_id);

    // Lifting comes last: it depends on the identifiers being gone, since a
    // subschema cannot be moved out of a scope that still sets a base URI
    lift_subschemas(schema, walker, resolver, default_dialect);

    if (previous == schema) {
      return;
    }
  }

  // Every round but the last takes a keyword away, so a document that still
  // moves after this many has found a way to go round in circles
  assert(false);
}

} // namespace sourcemeta::blaze
