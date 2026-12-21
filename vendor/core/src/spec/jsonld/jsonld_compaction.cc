#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonpointer.h>

#include "jsonld_algorithms.h"
#include "jsonld_keywords.h"

#include <algorithm> // std::ranges::find, std::ranges::sort
#include <cassert>   // assert
#include <cstddef>   // std::size_t
#include <map>       // std::map
#include <optional>  // std::optional, std::nullopt
#include <utility>   // std::move, std::pair
#include <vector>    // std::vector

namespace sourcemeta::core {

namespace {

auto definition_for(const ActiveContext &active_context,
                    const std::optional<JSON::String> &active_property)
    -> const TermDefinition * {
  if (!active_property.has_value()) {
    return nullptr;
  }
  const auto iterator{active_context.terms.find(active_property.value())};
  return iterator == active_context.terms.cend() ? nullptr : &iterator->second;
}

auto container_includes(const TermDefinition *const definition,
                        const JSON::StringView keyword) -> bool {
  return definition != nullptr &&
         std::ranges::find(definition->container, keyword) !=
             definition->container.cend();
}

// Append a compacted value under a key, growing it into an array as needed and
// forcing an array when the term requires one.
auto add_value(JSON &result, const JSON::String &key, JSON &&value,
               const bool as_array) -> void {
  if (!result.defines(key)) {
    if (as_array) {
      auto array{JSON::make_array()};
      array.push_back(std::move(value));
      result.assign_assume_new(key, std::move(array));
    } else {
      result.assign_assume_new(key, std::move(value));
    }
    return;
  }
  auto &existing{result.at(key)};
  if (!existing.is_array()) {
    auto array{JSON::make_array()};
    array.push_back(existing);
    existing = std::move(array);
  }
  existing.push_back(std::move(value));
}

// A graph object stops at its graph, its name and its label: "node objects
// may have an @graph entry, but are not considered graph objects if they
// include any other entries" (JSON-LD 1.1 API Section 1.4)
auto is_graph_object(const JSON &item) -> bool {
  assert(item.is_object());
  if (!item.defines(KEYWORD_GRAPH, KEYWORD_GRAPH_HASH)) {
    return false;
  }

  for (const auto &entry : item.as_object()) {
    if (entry.first != KEYWORD_GRAPH && entry.first != KEYWORD_ID &&
        entry.first != KEYWORD_INDEX) {
      return false;
    }
  }

  return true;
}

// A keyword entry written under its compacted alias. Under the 1.0
// processing mode a term of IRI form may stand for a keyword, so a property
// can compact onto the very name the alias takes. The 1.1 mode refuses such a
// context outright, which the core specification flags as "a change to the
// original 1.0 algorithm" (JSON-LD 1.1 API Section 4.2.2 step 14.2.4,
// JSON-LD 1.1 Section 4.1.5), so the collision is reachable only in 1.0,
// where these steps read "add an entry alias to result" and offer no answer
// for a name already taken. Assigning twice leaves one name standing over two
// entries, which no JSON document can carry, so the keyword joins what stands
// there, the way the type and graph keywords already do by naming add value
// (JSON-LD 1.1 API Section 6.1.2 steps 12.2.5 and 12.8.8.4.4)
auto add_keyword_value(JSON &result, const JSON::String &alias, JSON &&value)
    -> void {
  if (value.is_array() && result.defines(alias)) {
    for (auto &member : value.as_array()) {
      add_value(result, alias, JSON{member}, true);
    }
    return;
  }
  add_value(result, alias, std::move(value), false);
}

// Where the map a keyed container step initialized lives: the whole entry
// when nothing else claimed the name, and a recorded place in the array they
// share otherwise
using MapSlots = std::map<std::pair<JSON::String, JSON::String>,
                          std::optional<JSON::Array::size_type>>;

// Every keyed container step reads its map out of the entry, "initializing it
// to a new empty map, if necessary" (JSON-LD 1.1 API Section 6.1.2 steps
// 12.8.8.1.1, 12.8.8.2.1 and 12.8.9.1). A graph object matching none of the
// keyed cases is wrapped onto that same entry instead (step 12.8.8.4), so the
// keyed writes follow the map the step initialized rather than whatever
// stands under the name, which is otherwise an array by the time the next key
// arrives. No step says what to do when one entry has to carry both, and
// nothing in the grammar can hold them together, so the arrangement here is
// chosen to keep every member rather than to round-trip
auto resolve_map_object(MapSlots &map_slots, JSON &target,
                        const TermDefinition *const item_definition,
                        const JSON::String &item_property) -> JSON & {
  // Every route into the map cases turns on the term gathering its values
  // into one, which a property standing without a term never asks for
  assert(item_definition != nullptr);
  const std::pair<JSON::String, JSON::String> slot_key{
      item_definition->nest.has_value() ? item_definition->nest.value()
                                        : JSON::String{},
      item_property};
  if (!target.defines(item_property)) {
    target.assign_assume_new(item_property, JSON::make_object());
    map_slots.insert_or_assign(slot_key, std::nullopt);
    return target.at(item_property);
  }
  auto &existing{target.at(item_property)};
  const auto slot{map_slots.find(slot_key)};
  if (slot == map_slots.cend()) {
    // Other values claimed the name first, so the map joins them at the back
    // of the array they share
    if (!existing.is_array()) {
      auto array{JSON::make_array()};
      array.push_back(std::move(existing));
      existing = std::move(array);
    }
    existing.push_back(JSON::make_object());
    map_slots.insert_or_assign(slot_key, existing.size() - 1);
    return existing.at(existing.size() - 1);
  }
  if (!slot->second.has_value()) {
    if (existing.is_array()) {
      // A value added beside a lone map wrapped it into an array first, so
      // the map rides at the front of what they share
      slot->second = 0;
      return existing.at(0);
    }
    return existing;
  }
  return existing.at(slot->second.value());
}

// The object a property is written into: the result itself, or a nesting
// container when the term carries an @nest mapping.
auto nest_target(JSON &result, const TermDefinition *const definition,
                 const ActiveContext &active_context,
                 const JSON &inverse_context) -> JSON & {
  if (definition == nullptr || !definition->nest.has_value()) {
    return result;
  }
  JSON::String key{definition->nest.value()};
  if (key == KEYWORD_NEST) {
    key = compact_iri(active_context, inverse_context,
                      JSON::String{KEYWORD_NEST}, nullptr, true, false);
  } else {
    // A non-@nest nest value must reference a term that expands to @nest.
    const auto iterator{active_context.terms.find(key)};
    if (iterator == active_context.terms.cend() ||
        !iterator->second.iri.has_value() ||
        iterator->second.iri.value() != KEYWORD_NEST) {
      throw JSONLDError("Invalid @nest value", EMPTY_WEAK_POINTER);
    }
  }
  if (!result.defines(key)) {
    result.assign_assume_new(key, JSON::make_object());
  } else if (!result.at(key).is_object()) {
    // An ordinary property reaches the nest name through a vocabulary, so
    // what stands there is not always a map, and the nest takes the name
    // from whatever got there first (JSON-LD 1.1 API Section 6.1.2 step
    // 12.8.2)
    result.assign(key, JSON::make_object());
  }
  return result.at(key);
}

// The @graph container case of placing an item into the compacted
// result (JSON-LD 1.1 API Section 6.1.2)
auto compact_graph_container(ExpansionState &state,
                             const ActiveContext &node_context,
                             const JSON &node_inverse,
                             const bool compact_arrays, const JSON &item,
                             const JSON::String &item_property,
                             const TermDefinition *const item_definition,
                             JSON &target, MapSlots &map_slots) -> void {
  const bool graph_as_array{container_includes(item_definition, KEYWORD_SET) ||
                            !compact_arrays};
  // The three keyed cases each open with "if container includes @graph", so
  // without that container every graph object falls to the last case and is
  // wrapped back into one (JSON-LD 1.1 API Section 6.1.2 steps 12.8.8.1 to
  // 12.8.8.4)
  const bool has_graph{container_includes(item_definition, KEYWORD_GRAPH)};
  const bool by_id{has_graph &&
                   container_includes(item_definition, KEYWORD_ID)};
  const bool by_index{has_graph &&
                      container_includes(item_definition, KEYWORD_INDEX)};
  const bool simple_graph{!item.defines(KEYWORD_ID, KEYWORD_ID_HASH)};
  auto compacted{compact(state, node_context, node_inverse, item_property,
                         item.at(KEYWORD_GRAPH, KEYWORD_GRAPH_HASH),
                         compact_arrays)};
  const auto none_key{compact_iri(node_context, node_inverse,
                                  JSON::String{KEYWORD_NONE}, nullptr, true,
                                  false)};
  if (by_id || (by_index && simple_graph)) {
    JSON &map_object{
        resolve_map_object(map_slots, target, item_definition, item_property)};
    JSON::String key{none_key};
    if (by_id && item.defines(KEYWORD_ID, KEYWORD_ID_HASH)) {
      key = compact_iri(node_context, node_inverse,
                        item.at(KEYWORD_ID, KEYWORD_ID_HASH).to_string(),
                        nullptr, false, false);
    } else if (by_index && item.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH)) {
      key = item.at(KEYWORD_INDEX, KEYWORD_INDEX_HASH).to_string();
    }
    // The graph value is already compacted to an array when the term has
    // an @set container or compactArrays is false, so it is added as-is.
    add_value(map_object, key, std::move(compacted), false);
    return;
  }
  if (has_graph && simple_graph) {
    // "If compacted item is an array with more than one value, it cannot be
    // directly represented, as multiple objects would be interpreted as
    // different named graphs", so only then is an included block made: an
    // empty array is no such array, and an included block holding nothing is
    // no included block either (JSON-LD 1.1 API Section 6.1.2 step
    // 12.8.8.3.1, Section 1.4)
    if (compacted.is_array() && compacted.size() > 1) {
      const auto included_alias{compact_iri(node_context, node_inverse,
                                            JSON::String{KEYWORD_INCLUDED},
                                            nullptr, true, false)};
      auto wrapper{JSON::make_object()};
      wrapper.assign_assume_new(included_alias, std::move(compacted));
      compacted = std::move(wrapper);
    } else if (compacted.is_array() && compacted.size() == 1) {
      auto single{compacted.front()};
      compacted = std::move(single);
    } else if (compacted.is_array()) {
      // Adding each of no members leaves the entry alone, save that a term
      // asking for an array is left holding an empty one (JSON-LD 1.1 API
      // Section 6.1.2 step 12.8.8.3.2, add value)
      if (graph_as_array && !target.defines(item_property)) {
        target.assign_assume_new(item_property, JSON::make_array());
      }
      return;
    }
    add_value(target, item_property, std::move(compacted), graph_as_array);
    return;
  }
  // Wrap the graph object back into one. The name and the label are each
  // added only "if expanded item contains" them, which a simple graph object
  // reaching this case does not (JSON-LD 1.1 API Section 6.1.2 steps
  // 12.8.8.4.1 to 12.8.8.4.3)
  const auto graph_alias{compact_iri(node_context, node_inverse,
                                     JSON::String{KEYWORD_GRAPH}, nullptr, true,
                                     false)};
  auto wrapper{JSON::make_object()};
  if (item.defines(KEYWORD_ID, KEYWORD_ID_HASH)) {
    const auto id_alias{compact_iri(node_context, node_inverse,
                                    JSON::String{KEYWORD_ID}, nullptr, true,
                                    false)};
    wrapper.assign_assume_new(
        id_alias,
        JSON{compact_iri(node_context, node_inverse,
                         item.at(KEYWORD_ID, KEYWORD_ID_HASH).to_string(),
                         nullptr, false, false)});
  }
  if (item.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH)) {
    const auto index_alias{compact_iri(node_context, node_inverse,
                                       JSON::String{KEYWORD_INDEX}, nullptr,
                                       true, false)};
    wrapper.assign_assume_new(index_alias,
                              JSON{item.at(KEYWORD_INDEX, KEYWORD_INDEX_HASH)});
  }
  wrapper.assign_assume_new(graph_alias, std::move(compacted));
  add_value(target, item_property, std::move(wrapper), graph_as_array);
}

// The @list container case of placing an item into the compacted
// result (JSON-LD 1.1 API Section 6.1.2)
auto compact_list_container(ExpansionState &state,
                            const ActiveContext &node_context,
                            const JSON &node_inverse, const bool compact_arrays,
                            const JSON &item, const JSON::String &item_property,
                            const TermDefinition *const item_definition,
                            JSON &target) -> std::optional<JSON> {
  const auto &list_value{item.at(KEYWORD_LIST, KEYWORD_LIST_HASH)};
  // A list holds its members in an array in expanded form, which the entry
  // point holds the input to
  assert(list_value.is_array());
  // JSON-LD 1.0 forbids a list of lists.
  if (state.processing_1_0) {
    for (const auto &member : list_value.as_array()) {
      // As above, a list holds maps
      assert(member.is_object());
      if (member.defines(KEYWORD_LIST, KEYWORD_LIST_HASH)) {
        throw JSONLDError("Compaction to list of lists", EMPTY_WEAK_POINTER);
      }
    }
  }
  auto compacted{compact(state, node_context, node_inverse, item_property,
                         list_value, compact_arrays)};
  if (!compacted.is_array()) {
    auto array{JSON::make_array()};
    array.push_back(std::move(compacted));
    compacted = std::move(array);
  }
  if (container_includes(item_definition, KEYWORD_LIST)) {
    // JSON-LD 1.0 refuses a second list on the same term outright: "item
    // active property must not be a key in result because there cannot be
    // two list objects associated with an active property that has a
    // container mapping; a compaction to list of lists error has been
    // detected and processing is aborted" (JSON-LD 1.0 API Section 8.1).
    // Both that step and its error code went in 1.1, which instead sets the
    // entry, so a later list replaces an earlier one rather than joining it
    // or being turned away (JSON-LD 1.1 API Section 6.1.2 step 12.8.7.3)
    if (state.processing_1_0 && target.defines(item_property)) {
      throw JSONLDError("Compaction to list of lists", EMPTY_WEAK_POINTER);
    }
    target.assign(item_property, std::move(compacted));
    return std::nullopt;
  }
  {
    const auto list_alias{compact_iri(node_context, node_inverse,
                                      JSON::String{KEYWORD_LIST}, nullptr, true,
                                      false)};
    auto list_object{JSON::make_object()};
    list_object.assign_assume_new(list_alias, std::move(compacted));
    if (item.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH)) {
      const auto index_alias{compact_iri(node_context, node_inverse,
                                         JSON::String{KEYWORD_INDEX}, nullptr,
                                         true, false)};
      list_object.assign_assume_new(
          index_alias, JSON{item.at(KEYWORD_INDEX, KEYWORD_INDEX_HASH)});
    }
    // The list object the step built is what the container steps below place,
    // so a term gathering by index, language, identifier or type keys this
    // list the way it keys any other member. The grammar names a list object
    // among the values an index map may hold (JSON-LD 1.1 API Section 6.1.2
    // steps 12.8.7.2 and 12.8.9, JSON-LD 1.1 Section 9.9)
    return list_object;
  }
}

// The @language container case of placing an item into the compacted
// result (JSON-LD 1.1 API Section 6.1.2)
auto compact_language_container(
    const JSON &item, const JSON::String &item_property, JSON &target,
    JSON &&compacted, const bool as_array, const JSON::String &none_key,
    MapSlots &map_slots, const TermDefinition *const item_definition) -> void {
  JSON &map_object{
      resolve_map_object(map_slots, target, item_definition, item_property)};
  // "If container includes @language and expanded item contains a @value
  // entry, then set compacted item to the value associated with its @value
  // entry. Set map key to the value of @language in expanded item, if any"
  // (JSON-LD 1.1 API Section 6.1.2 step 12.8.9.4). The reduction waits on
  // that entry, while entering the branch does not, so a member carrying no
  // value stands whole under the none label (step 12.8.9.9)
  const JSON::String key{
      item.defines(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH)
          ? item.at(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH).to_string()
          : none_key};
  auto value{item.defines(KEYWORD_VALUE, KEYWORD_VALUE_HASH)
                 ? JSON{item.at(KEYWORD_VALUE, KEYWORD_VALUE_HASH)}
                 : std::move(compacted)};
  add_value(map_object, key, std::move(value), as_array);
}

// The @index container case of placing an item into the compacted
// result (JSON-LD 1.1 API Section 6.1.2)
auto compact_index_container(const ActiveContext &node_context,
                             const JSON &node_inverse,
                             const bool compact_arrays, const JSON &item,
                             const JSON::String &item_property,
                             const TermDefinition *const item_definition,
                             JSON &target, JSON &&compacted,
                             const bool as_array, const JSON::String &none_key,
                             MapSlots &map_slots) -> void {
  JSON &map_object{
      resolve_map_object(map_slots, target, item_definition, item_property)};
  // The container test above answers false for a definition that is
  // not there, so one stands here
  assert(item_definition != nullptr);
  const bool property_index{item_definition->index_iri.has_value()};
  std::optional<JSON::String> key;
  if (property_index) {
    // The index key is the expanded index mapping, compacted to match the
    // corresponding property of the compacted item (Section 6.1.2).
    const auto container_key{compact_iri(node_context, node_inverse,
                                         item_definition->index_iri.value(),
                                         nullptr, true, false)};
    if (compacted.is_object() && compacted.defines(container_key)) {
      auto &values{compacted.at(container_key)};
      if (values.is_array() && !values.empty() && values.front().is_string()) {
        key = values.front().to_string();
        if (values.size() == 1) {
          compacted.erase(container_key);
        } else {
          values.erase(values.as_array().cbegin());
          // A lone remaining value collapses to a scalar only when arrays
          // are being compacted.
          if (compact_arrays && values.size() == 1) {
            auto remaining{values.front()};
            values = std::move(remaining);
          }
        }
      } else if (!values.is_array() && values.is_string()) {
        key = values.to_string();
        compacted.erase(container_key);
      } else if (values.is_array() && values.empty()) {
        // "Otherwise, remove that entry from compacted item" (JSON-LD 1.1 API
        // Section 6.1.2 step 12.8.9.6.3). An entry holding nothing offers no
        // first value to key by and leaves no remaining values either, so it
        // goes and the member stands under the none label (step 12.8.9.9)
        compacted.erase(container_key);
      }
    }
  } else if (item.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH)) {
    key = item.at(KEYWORD_INDEX, KEYWORD_INDEX_HASH).to_string();
    if (compacted.is_object()) {
      compacted.erase(compact_iri(node_context, node_inverse,
                                  JSON::String{KEYWORD_INDEX}, nullptr, true,
                                  false));
    }
  }
  add_value(map_object, key.value_or(none_key), std::move(compacted), as_array);
}

// The @id container case of placing an item into the compacted
// result (JSON-LD 1.1 API Section 6.1.2)
auto compact_id_container(const ActiveContext &node_context,
                          const JSON &node_inverse,
                          const JSON::String &item_property, JSON &target,
                          JSON &&compacted, const bool as_array,
                          const JSON::String &none_key, MapSlots &map_slots,
                          const TermDefinition *const item_definition) -> void {
  JSON &map_object{
      resolve_map_object(map_slots, target, item_definition, item_property)};
  const auto id_alias{compact_iri(node_context, node_inverse,
                                  JSON::String{KEYWORD_ID}, nullptr, true,
                                  false)};
  JSON::String key{none_key};
  if (compacted.is_object()) {
    // The alias is spelled with the context in force here, while the member
    // compacted under the scoped context its term carries, which can retire
    // that spelling or hand it to another property. The step reads the entry
    // it names and nothing else, and a member whose key stayed unset lands
    // under the none label (JSON-LD 1.1 API Section 6.1.2 step 12.8.9.7 and
    // step 12.8.9.9)
    const auto *identifier{compacted.try_at(id_alias)};
    if (identifier != nullptr && identifier->is_string()) {
      key = identifier->to_string();
      compacted.erase(id_alias);
    }
  }
  add_value(map_object, key, std::move(compacted), as_array);
}

// The @type container case of placing an item into the compacted
// result (JSON-LD 1.1 API Section 6.1.2)
auto compact_type_container(ExpansionState &state,
                            const ActiveContext &node_context,
                            const JSON &node_inverse, const bool compact_arrays,
                            const JSON &item, const JSON::String &item_property,
                            JSON &target, JSON &&compacted, const bool as_array,
                            const JSON::String &none_key, MapSlots &map_slots,
                            const TermDefinition *const item_definition)
    -> void {
  JSON &map_object{
      resolve_map_object(map_slots, target, item_definition, item_property)};
  JSON::String key{none_key};
  if (compacted.is_object()) {
    // "Set map key to the first value of container key in compacted item, if
    // any", where the container key is the compacted spelling of the type
    // keyword, so the key is read from the compacted member rather than from
    // the expanded one, and is spelled with whatever context that member
    // compacted under (JSON-LD 1.1 API Section 6.1.2 steps 12.8.9.2 and
    // 12.8.9.8.1)
    const auto type_alias{compact_iri(node_context, node_inverse,
                                      JSON::String{KEYWORD_TYPE}, nullptr, true,
                                      false)};
    if (compacted.defines(type_alias)) {
      auto &types{compacted.at(type_alias)};
      // A type names an IRI, so the entry holds a string or an array opening
      // with one. Anything else is some other property that compacted onto
      // the same name, and it keeps its place under the none label rather
      // than being consumed as a key, which the step read literally would
      // make of it
      const bool empty_types{types.is_array() && types.empty()};
      const bool keyed{
          types.is_string() ||
          (types.is_array() && !types.empty() && types.front().is_string())};
      if (keyed) {
        key = types.is_string() ? types.to_string() : types.front().to_string();
      }
      // "If there are remaining values in compacted item for container key,
      // use add value to add those remaining values to the container key in
      // compacted item. Otherwise, remove that entry from compacted item"
      // (JSON-LD 1.1 API Section 6.1.2 steps 12.8.9.8.2 and 12.8.9.8.3). An
      // entry holding nothing leaves no remaining values either, so it goes
      // the same way
      if (keyed || empty_types) {
        if (!types.is_array() || types.size() <= 1) {
          compacted.erase(type_alias);
        } else {
          types.erase(types.as_array().cbegin());
          // A lone remaining type collapses to a scalar only when arrays
          // are being compacted.
          if (compact_arrays && types.size() == 1) {
            auto remaining{types.front()};
            types = std::move(remaining);
          }
        }
      }
    }
    // "If compacted item contains a single entry with a key expanding to
    // @id, set compacted item to the result of using this algorithm
    // recursively, passing active context, item active property for active
    // property, and a map composed of the single entry for @id from expanded
    // item for element" (JSON-LD 1.1 API Section 6.1.2 step 12.8.9.8.4). The
    // reduction asks for a key expanding to the identifier keyword, which a
    // property-scoped context can take away by redefining the alias, so the
    // item must carry the identifier itself. Recursing is what spells the
    // identifier with the context the term carries, rather than the one
    // standing outside it
    const auto id_alias{compact_iri(node_context, node_inverse,
                                    JSON::String{KEYWORD_ID}, nullptr, true,
                                    false)};
    if (compacted.object_size() == 1 && compacted.defines(id_alias) &&
        item.defines(KEYWORD_ID, KEYWORD_ID_HASH)) {
      auto reference{JSON::make_object()};
      reference.assign_assume_new(JSON::String{KEYWORD_ID},
                                  JSON{item.at(KEYWORD_ID, KEYWORD_ID_HASH)},
                                  KEYWORD_ID_HASH);
      compacted = compact(state, node_context, node_inverse, item_property,
                          reference, compact_arrays);
    }
  }
  add_value(map_object, key, std::move(compacted), as_array);
}

// The loop that places each item a property holds into the compacted
// result, one case per container the term declares (JSON-LD 1.1 API
// Section 6.1.2)
auto compact_property_items(ExpansionState &state,
                            const ActiveContext &node_context,
                            const JSON &node_inverse, const bool compact_arrays,
                            const JSON::String &expanded_property,
                            const JSON &expanded_value,
                            const bool inside_reverse, JSON &result) -> void {
  // The keyed container steps share one map per entry, and a member matching
  // no keyed case lands on the same entry, so where each map lives is
  // remembered across the items of this property
  MapSlots map_slots;
  for (const auto &item : expanded_value.as_array()) {
    // What a property holds in expanded form is maps, which the entry point
    // holds the input to before any of this runs
    assert(item.is_object());
    const auto item_property{compact_iri(node_context, node_inverse,
                                         expanded_property, &item, true,
                                         inside_reverse)};
    const auto *item_definition{definition_for(node_context, item_property)};
    const bool is_list{item.defines(KEYWORD_LIST, KEYWORD_LIST_HASH)};
    const bool item_is_graph_object{is_graph_object(item)};
    JSON &target{
        nest_target(result, item_definition, node_context, node_inverse)};

    // The graph steps open with "if expanded item is a graph object", naming
    // no container, and the map containers below are their "otherwise", so a
    // graph object never reaches those (JSON-LD 1.1 API Section 6.1.2 steps
    // 12.8.8 and 12.8.9)
    if (item_is_graph_object) {
      compact_graph_container(state, node_context, node_inverse, compact_arrays,
                              item, item_property, item_definition, target,
                              map_slots);
      continue;
    }

    // "If expanded item is a list object" names no container, so an ordinary
    // value under a term that collects lists is no list object and takes the
    // plain path below (JSON-LD 1.1 API Section 6.1.2 step 12.8.7)
    std::optional<JSON> list_wrapper;
    if (is_list) {
      list_wrapper = compact_list_container(state, node_context, node_inverse,
                                            compact_arrays, item, item_property,
                                            item_definition, target);
      // A term gathering lists places the list itself, leaving nothing for
      // the container steps to key (JSON-LD 1.1 API Section 6.1.2 step
      // 12.8.7.3)
      if (!list_wrapper.has_value()) {
        continue;
      }
    }

    // "Initialize as array to true if container includes @set, or if item
    // active property is @graph or @list, otherwise the negation of
    // compactArrays" (JSON-LD 1.1 API Section 6.1.2 step 12.8.5). The
    // keywords are weighed on the expanded property, so an alias of either
    // keeps its array too, which is how jsonld.js reads the same step. A named
    // graph is taken by the step that reads that keyword off the node, so the
    // list keyword is the only one of the two to reach here
    assert(expanded_property != KEYWORD_GRAPH);
    const bool as_array{container_includes(item_definition, KEYWORD_SET) ||
                        expanded_property == KEYWORD_LIST || !compact_arrays};

    const auto none_key{compact_iri(node_context, node_inverse,
                                    JSON::String{KEYWORD_NONE}, nullptr, true,
                                    false)};

    // The member is compacted once, here, for whichever case places it. A
    // list object arrives already wrapped by the list step above
    auto compacted{list_wrapper.has_value()
                       ? std::move(list_wrapper.value())
                       : compact(state, node_context, node_inverse,
                                 item_property, item, compact_arrays)};

    // The language map takes every member the term gathers, the value entry
    // deciding only what the member reduces to (JSON-LD 1.1 API Section
    // 6.1.2 steps 12.8.9 and 12.8.9.4)
    if (container_includes(item_definition, KEYWORD_LANGUAGE)) {
      compact_language_container(item, item_property, target,
                                 std::move(compacted), as_array, none_key,
                                 map_slots, item_definition);
      continue;
    }

    // @index map container: index by the item's @index, or for a
    // property-valued index by the value of that property in the compacted
    // item (Section 6.1.2).
    if (container_includes(item_definition, KEYWORD_INDEX)) {
      compact_index_container(node_context, node_inverse, compact_arrays, item,
                              item_property, item_definition, target,
                              std::move(compacted), as_array, none_key,
                              map_slots);
      continue;
    }

    // @id map container: the key is the identifier the member carries once
    // compacted, which is where the step reads it from, so a member that
    // compacted to anything other than a map carries no identifier to key
    // by and stands under the none label (Section 6.1.2)
    if (container_includes(item_definition, KEYWORD_ID)) {
      compact_id_container(node_context, node_inverse, item_property, target,
                           std::move(compacted), as_array, none_key, map_slots,
                           item_definition);
      continue;
    }

    // @type map container: index node objects by their first type.
    if (container_includes(item_definition, KEYWORD_TYPE)) {
      compact_type_container(state, node_context, node_inverse, compact_arrays,
                             item, item_property, target, std::move(compacted),
                             as_array, none_key, map_slots, item_definition);
      continue;
    }

    // A compacted JSON literal may itself be an array, in which case its
    // members are added individually rather than nesting another array.
    if (compacted.is_array()) {
      if (compacted.empty()) {
        // An empty array is the value of its property rather than no values
        // to add. Read literally, add value adds each of no members and
        // leaves the property out of the compacted document altogether,
        // which loses a JSON literal that was written as an empty array and
        // does not expand back to its input. Keeping it is what jsonld.js
        // does, and what the step asks for outright once a term calls for an
        // array (JSON-LD 1.1 API Section 6.1.2 step 12.8.10, add value)
        if (!target.defines(item_property)) {
          target.assign_assume_new(item_property, JSON::make_array());
        }
      } else {
        for (const auto &member : compacted.as_array()) {
          add_value(target, item_property, JSON{member}, as_array);
        }
      }
    } else {
      add_value(target, item_property, std::move(compacted), as_array);
    }
  }
}
} // namespace

auto compact(ExpansionState &state, const ActiveContext &active_context,
             const JSON &inverse_context,
             const std::optional<JSON::String> &active_property,
             const JSON &element, const bool compact_arrays) -> JSON {
  const NestingDepthScope scope{state.depth};
  if (state.depth > ExpansionState::MAXIMUM_DEPTH) {
    throw JSONLDError("Maximum nesting depth exceeded", EMPTY_WEAK_POINTER);
  }

  // Compaction walks an expanded document, where a scalar only ever stands as
  // what a value object holds, which never reaches here on its own
  assert(element.is_object() || element.is_array());

  const auto *definition{definition_for(active_context, active_property)};

  if (element.is_array()) {
    auto result{JSON::make_array()};
    for (const auto &item : element.as_array()) {
      // The step that drops a null item (JSON-LD 1.1 API Section 6.1.2: "If
      // compacted item is not null, then append it to result") has nothing to
      // act on here. The only null an expanded item compacts to is the one a
      // JSON literal holds, which is data rather than absence, and dropping it
      // would silently lose the literal
      result.push_back(compact(state, active_context, inverse_context,
                               active_property, item, compact_arrays));
    }
    // The step naming what stays an array names the graph keyword alongside
    // the set one, but a graph object carrying no name of its own lets its
    // lone node stand on its own, which three suite entries require, so only
    // the set keyword is weighed here and a named graph is given its array
    // back where it is compacted (JSON-LD 1.1 API Section 6.1.2 step 3, suite
    // entries #t0090, #t0092 and #t0094)
    // "or active property is either @graph or @set, or container mapping for
    // active property in active context includes either @list or @set"
    // (JSON-LD 1.1 API Section 6.1.2 step 3.3). Both keywords do arrive here:
    // a graph entry hands its nodes down under the graph keyword, and a set
    // object carrying a list hands that list down under the set keyword
    const bool force_array{!compact_arrays ||
                           (active_property.has_value() &&
                            (active_property.value() == KEYWORD_SET ||
                             active_property.value() == KEYWORD_GRAPH)) ||
                           container_includes(definition, KEYWORD_SET) ||
                           container_includes(definition, KEYWORD_LIST)};
    if (result.size() == 1 && !force_array) {
      return result.front();
    }
    return result;
  }

  // A non-propagating (type-scoped) context does not apply when processing a
  // new node object (JSON-LD 1.1 API Section 6.1.2 step 3.1): revert it unless
  // the element is a value object or a sole @id reference.
  ActiveContext reverted;
  JSON reverted_inverse{JSON::make_object()};
  const bool did_revert{static_cast<bool>(active_context.previous) &&
                        !element.defines(KEYWORD_VALUE, KEYWORD_VALUE_HASH) &&
                        (element.object_size() != 1 ||
                         !element.defines(KEYWORD_ID, KEYWORD_ID_HASH))};
  if (did_revert) {
    reverted = *active_context.previous;
    reverted_inverse = create_inverse_context(reverted);
  }
  const ActiveContext &base{did_revert ? reverted : active_context};
  const JSON &base_inverse{did_revert ? reverted_inverse : inverse_context};
  definition = definition_for(base, active_property);

  // A property-scoped context applies while compacting this position. Its term
  // definition is taken from the active context as it was on entry so that
  // reverting a non-propagating type-scoped context does not discard the local
  // context of the term being compacted (Section 6.1.2 step 3.2).
  const auto *scoped_definition{
      definition_for(active_context, active_property)};
  ActiveContext scoped{base};
  JSON scoped_inverse{base_inverse};
  bool scoped_changed{false};
  if (scoped_definition != nullptr && scoped_definition->context.has_value()) {
    // The step hands over "base URL from the term definition for active
    // property in active context", the base recorded beside the context when
    // the term was made, so a relative reference inside a remote scoped
    // context loads beside the document that defined it rather than beside
    // the caller's base (JSON-LD 1.1 API Section 6.1.2 step 6.1, Section
    // 4.2.2 step 21.4)
    const ContextBaseScope context_origin{state,
                                          scoped_definition->context_base};
    // A property-scoped context may legally override protected terms.
    const bool saved_override{state.protected_override};
    const bool saved_context_protected{state.context_protected};
    state.protected_override = true;
    process_context(state, scoped, scoped_definition->context.value(),
                    EMPTY_WEAK_POINTER);
    state.protected_override = saved_override;
    state.context_protected = saved_context_protected;
    scoped_inverse = create_inverse_context(scoped);
    scoped_changed = true;
    definition = definition_for(scoped, active_property);
  }
  const ActiveContext &context{scoped_changed ? scoped : base};
  const JSON &inverse{scoped_changed ? scoped_inverse : base_inverse};

  // A value object is fully handled by value compaction.
  if (element.defines(KEYWORD_VALUE, KEYWORD_VALUE_HASH)) {
    return compact_value(context, inverse, active_property, element);
  }
  // A node reference compacts to a scalar when the term so dictates, otherwise
  // it is treated as a node below. Value compaction's node branch opens with
  // "if value has an @id entry and has no other entries other than @index"
  // (JSON-LD 1.1 API Section 6.3.2 step 5), so a node carrying properties of
  // its own is never handed to it: its entries compact beside their values
  // further down, and handing it over would copy the whole subtree at every
  // level only for the answer to be thrown away
  if (element.defines(KEYWORD_ID, KEYWORD_ID_HASH) &&
      element.object_size() ==
          (element.defines(KEYWORD_INDEX, KEYWORD_INDEX_HASH)
               ? std::size_t{2}
               : std::size_t{1})) {
    // Value compaction answers with a compacted name, with what the value
    // held, or with the map it was handed, never with an array
    auto compacted{compact_value(context, inverse, active_property, element)};
    assert(!compacted.is_array());
    if (!compacted.is_object()) {
      return compacted;
    }
  }

  // A list object whose property coerces @list compacts to a bare array, which
  // also yields nested arrays for a list of lists (Section 6.1.2 step 3.3).
  if (element.defines(KEYWORD_LIST, KEYWORD_LIST_HASH) &&
      container_includes(definition_for(context, active_property),
                         KEYWORD_LIST)) {
    return compact(state, context, inverse, active_property,
                   element.at(KEYWORD_LIST, KEYWORD_LIST_HASH), compact_arrays);
  }

  const bool inside_reverse{active_property.has_value() &&
                            active_property.value() == KEYWORD_REVERSE};
  auto result{JSON::make_object()};

  // A type-scoped context from the node's types applies to the remaining
  // properties.
  ActiveContext typed{context};
  JSON typed_inverse{inverse};
  bool typed_changed{false};
  if (element.defines(KEYWORD_TYPE, KEYWORD_TYPE_HASH)) {
    // The type-scoped context is keyed by the compacted type term, applied in
    // lexicographical order of those terms.
    std::vector<JSON::String> types;
    for (const auto &item :
         element.at(KEYWORD_TYPE, KEYWORD_TYPE_HASH).as_array()) {
      types.push_back(compact_iri(context, inverse, item.to_string(), nullptr,
                                  true, false));
    }
    std::ranges::sort(types);
    for (const auto &type : types) {
      const auto iterator{context.terms.find(type)};
      if (iterator != context.terms.cend() &&
          iterator->second.context.has_value()) {
        // As above, the step hands over "base URL from the term definition
        // for term in type-scoped context" (JSON-LD 1.1 API Section 6.1.2
        // step 11.1)
        const ContextBaseScope context_origin{state,
                                              iterator->second.context_base};
        process_context(state, typed, iterator->second.context.value(),
                        EMPTY_WEAK_POINTER, false);
        typed_changed = true;
      }
    }
    if (typed_changed) {
      typed_inverse = create_inverse_context(typed);
    }
  }
  const ActiveContext &node_context{typed_changed ? typed : context};
  const JSON &node_inverse{typed_changed ? typed_inverse : inverse};

  for (const auto &entry : element.as_object()) {
    const auto &expanded_property{entry.first};
    const auto &expanded_value{entry.second};

    if (entry.key_equals(KEYWORD_ID, KEYWORD_ID_HASH)) {
      const auto alias{compact_iri(node_context, node_inverse,
                                   JSON::String{KEYWORD_ID}, nullptr, true,
                                   false)};
      add_keyword_value(
          result, alias,
          JSON{compact_iri(node_context, node_inverse,
                           expanded_value.to_string(), nullptr, false, false)});
      continue;
    }

    if (entry.key_equals(KEYWORD_TYPE, KEYWORD_TYPE_HASH)) {
      const auto alias{compact_iri(node_context, node_inverse,
                                   JSON::String{KEYWORD_TYPE}, nullptr, true,
                                   false)};
      // Type values are compacted against the context before type-scoping.
      auto compacted{JSON::make_array()};
      for (const auto &item : expanded_value.as_array()) {
        compacted.push_back(JSON{compact_iri(context, inverse, item.to_string(),
                                             nullptr, true, false)});
      }
      const auto *type_definition{definition_for(node_context, alias)};
      // A @set container forces @type to an array only in JSON-LD 1.1.
      const bool type_as_array{
          !state.processing_1_0 &&
          container_includes(type_definition, KEYWORD_SET)};
      // As with the identifier, a legacy alias may take a property's
      // compacted name, and each type joins what already stands under it
      if (compacted.size() == 1 && compact_arrays && !type_as_array) {
        add_keyword_value(result, alias, JSON{compacted.front()});
      } else {
        add_keyword_value(result, alias, std::move(compacted));
      }
      continue;
    }

    if (entry.key_equals(KEYWORD_REVERSE, KEYWORD_REVERSE_HASH)) {
      auto compacted{compact(state, node_context, node_inverse,
                             JSON::String{KEYWORD_REVERSE}, expanded_value,
                             compact_arrays)};
      auto reverse_map{JSON::make_object()};
      for (const auto &reverse : compacted.as_object()) {
        const auto reverse_definition{node_context.terms.find(reverse.first)};
        if (reverse_definition != node_context.terms.cend() &&
            reverse_definition->second.reverse) {
          // The compacted value already reflects the term's @set container.
          // Where a property has already compacted onto the same name, the
          // members join it one by one rather than nesting: the step adds the
          // value through add value (JSON-LD 1.1 API Section 6.1.2 step
          // 12.3.2.1.2), and that macro splices an array it is handed, "if
          // value is an array, then for each element v in value, use add
          // value recursively to add v to key in entry". The splice belongs
          // here rather than in the shared helper, which is also handed
          // values that are themselves single arrays, a compacted list among
          // them
          if (reverse.second.is_array() && result.defines(reverse.first)) {
            for (const auto &member : reverse.second.as_array()) {
              add_value(result, reverse.first, JSON{member}, true);
            }
          } else {
            add_value(result, reverse.first, JSON{reverse.second}, false);
          }
        } else {
          reverse_map.assign(reverse.first, reverse.second);
        }
      }
      if (!reverse_map.empty()) {
        const auto alias{compact_iri(node_context, node_inverse,
                                     JSON::String{KEYWORD_REVERSE}, nullptr,
                                     true, false)};
        // As with the identifier, a legacy alias may take a property's
        // compacted name, and the map joins what stands there
        add_keyword_value(result, alias, std::move(reverse_map));
      }
      continue;
    }

    if (entry.key_equals(KEYWORD_INDEX, KEYWORD_INDEX_HASH) &&
        container_includes(definition, KEYWORD_INDEX)) {
      continue;
    }

    // The algorithm names four keywords together here, of which only the
    // index arrives: anything carrying a value was handed to value compaction
    // further up, and a language or a direction belongs to a value object, so
    // a node carrying one is not expanded form and the entry point holds the
    // input to that (JSON-LD 1.1 API Section 6.1.2)
    assert(!entry.key_equals(KEYWORD_VALUE, KEYWORD_VALUE_HASH) &&
           !entry.key_equals(KEYWORD_LANGUAGE, KEYWORD_LANGUAGE_HASH) &&
           !entry.key_equals(KEYWORD_DIRECTION, KEYWORD_DIRECTION_HASH));
    if (entry.key_equals(KEYWORD_INDEX, KEYWORD_INDEX_HASH)) {
      const auto alias{compact_iri(node_context, node_inverse,
                                   expanded_property, nullptr, true, false)};
      // As with the identifier, a legacy alias may take a property's
      // compacted name, and the index joins what stands there
      add_keyword_value(result, alias, JSON{expanded_value});
      continue;
    }

    // A node's named graph compacts to an array of compacted node objects.
    if (entry.key_equals(KEYWORD_GRAPH, KEYWORD_GRAPH_HASH)) {
      const auto alias{compact_iri(node_context, node_inverse,
                                   JSON::String{KEYWORD_GRAPH}, nullptr, true,
                                   false)};
      auto compacted{compact(state, node_context, node_inverse,
                             JSON::String{KEYWORD_GRAPH}, expanded_value,
                             compact_arrays)};
      // The graph keyword is an active property that keeps an array, so the
      // recursion above already handed one back (JSON-LD 1.1 API Section
      // 6.1.2 step 3.3)
      assert(compacted.is_array());
      // As with the identifier, a legacy alias may take a property's
      // compacted name, and the graph nodes join what stands there
      add_keyword_value(result, alias, std::move(compacted));
      continue;
    }

    // As above, a property holds an array
    assert(expanded_value.is_array());
    if (expanded_value.empty()) {
      const auto item_property{compact_iri(node_context, node_inverse,
                                           expanded_property, &expanded_value,
                                           true, inside_reverse)};
      // An empty array stays empty, landing in the nest its term names and
      // joining whatever already stands under the same compacted name, as
      // two properties can settle on one name through a legacy mapping or a
      // reverse alias (JSON-LD 1.1 API Section 6.1.2 step 12.7.4)
      const auto *empty_definition{definition_for(node_context, item_property)};
      JSON &empty_target{
          nest_target(result, empty_definition, node_context, node_inverse)};
      if (!empty_target.defines(item_property)) {
        empty_target.assign_assume_new(item_property, JSON::make_array());
      } else if (auto &standing{empty_target.at(item_property)};
                 !standing.is_array()) {
        auto array{JSON::make_array()};
        array.push_back(standing);
        standing = std::move(array);
      }
      continue;
    }

    compact_property_items(state, node_context, node_inverse, compact_arrays,
                           expanded_property, expanded_value, inside_reverse,
                           result);
  }

  return result;
}

} // namespace sourcemeta::core
