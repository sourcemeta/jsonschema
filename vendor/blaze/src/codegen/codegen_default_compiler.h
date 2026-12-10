#ifndef SOURCEMETA_BLAZE_CODEGEN_DEFAULT_COMPILER_H_
#define SOURCEMETA_BLAZE_CODEGEN_DEFAULT_COMPILER_H_

#include <sourcemeta/blaze/codegen.h>
#include <sourcemeta/core/jsonschema.h>
#include <sourcemeta/core/regex.h>
#include <sourcemeta/core/uri.h>

#include <cassert>       // assert
#include <string_view>   // std::string_view
#include <unordered_set> // std::unordered_set

// We do not check vocabularies here because the canonicaliser ensures
// we never get an official keyword when its vocabulary is not present
// Every shape already allows `$defs`. `definitions` is the same container
// under the spelling Drafts 4 to 7 use, so allow it everywhere too
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage)
#define ONLY_WHITELIST_KEYWORDS(schema, subschema, pointer, ...)               \
  {                                                                            \
    static const std::unordered_set<std::string_view> allowed{__VA_ARGS__};    \
    for (const auto &entry : (subschema).as_object()) {                        \
      if (entry.first != "definitions" && !allowed.contains(entry.first)) {    \
        throw sourcemeta::blaze::CodegenUnsupportedKeywordError(               \
            (schema), (pointer), entry.first,                                  \
            "Unsupported keyword in subschema");                               \
      }                                                                        \
    }                                                                          \
  }

namespace sourcemeta::blaze {

// The graph form moves every subschema out of the document and leaves an edge
// in its place, so a subschema that nothing can satisfy says so from the entry
// the edge names, and says it with the negation keyword where the dialect has
// no boolean to say it with. What a keyword needs here is the verdict, not
// where it ended up being written
inline auto boolean_verdict(const sourcemeta::core::JSON &schema,
                            const sourcemeta::core::SchemaFrame &frame,
                            const sourcemeta::core::JSON &subschema,
                            const sourcemeta::core::Pointer &pointer,
                            const std::size_t depth = 0)
    -> std::optional<bool> {
  // An edge leads to an entry, and an entry may negate another edge, so a
  // handful of steps is every shape the form can put between the two
  if (depth > 4 || !subschema.is_object()) {
    return subschema.is_boolean() ? std::optional<bool>{subschema.to_boolean()}
                                  : std::nullopt;
  }

  if (subschema.size() != 1) {
    return std::nullopt;
  }

  if (subschema.defines("not")) {
    auto negated_pointer{pointer};
    negated_pointer.push_back("not");
    const auto negated{boolean_verdict(schema, frame, subschema.at("not"),
                                       negated_pointer, depth + 1)};
    return negated.has_value() ? std::optional<bool>{!negated.value()}
                               : std::nullopt;
  }

  if (!subschema.defines("$ref")) {
    return std::nullopt;
  }

  auto reference_pointer{pointer};
  reference_pointer.push_back("$ref");
  const auto reference{
      frame.reference(sourcemeta::core::SchemaReferenceType::Static,
                      sourcemeta::core::to_weak_pointer(reference_pointer))};
  if (!reference.has_value()) {
    return std::nullopt;
  }

  const auto target{frame.traverse(reference.value().get().destination)};
  if (!target.has_value()) {
    return std::nullopt;
  }

  const auto target_pointer{
      sourcemeta::core::to_pointer(target.value().get().pointer)};
  return boolean_verdict(schema, frame,
                         sourcemeta::core::get(schema, target_pointer),
                         target_pointer, depth + 1);
}

inline auto
handle_impossible(const sourcemeta::core::JSON &,
                  const sourcemeta::core::SchemaFrame &frame,
                  const sourcemeta::core::SchemaFrame::Location &location,
                  const sourcemeta::core::SchemaVocabularies &,
                  const sourcemeta::core::SchemaResolver &,
                  const sourcemeta::core::JSON &) -> CodegenIRImpossible {
  return CodegenIRImpossible{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)}};
}

inline auto handle_any(const sourcemeta::core::JSON &,
                       const sourcemeta::core::SchemaFrame &frame,
                       const sourcemeta::core::SchemaFrame::Location &location,
                       const sourcemeta::core::SchemaVocabularies &,
                       const sourcemeta::core::SchemaResolver &,
                       const sourcemeta::core::JSON &) -> CodegenIRAny {
  return CodegenIRAny{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)}};
}

inline auto
handle_string(const sourcemeta::core::JSON &schema,
              const sourcemeta::core::SchemaFrame &frame,
              const sourcemeta::core::SchemaFrame::Location &location,
              const sourcemeta::core::SchemaVocabularies &,
              const sourcemeta::core::SchemaResolver &,
              const sourcemeta::core::JSON &subschema) -> CodegenIRScalar {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema",
                           "$id",
                           "$anchor",
                           "$dynamicAnchor",
                           "$defs",
                           "$vocabulary",
                           "type",
                           "minLength",
                           "maxLength",
                           "pattern",
                           "format",
                           "title",
                           "description",
                           "default",
                           "deprecated",
                           "readOnly",
                           "writeOnly",
                           "examples",
                           "contentEncoding",
                           "contentMediaType",
                           "contentSchema"});
  return CodegenIRScalar{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      CodegenIRScalarType::String};
}

inline auto
handle_object(const sourcemeta::core::JSON &schema,
              const sourcemeta::core::SchemaFrame &frame,
              const sourcemeta::core::SchemaFrame::Location &location,
              const sourcemeta::core::SchemaVocabularies &,
              const sourcemeta::core::SchemaResolver &,
              const sourcemeta::core::JSON &subschema) -> CodegenIRObject {
  ONLY_WHITELIST_KEYWORDS(
      schema, subschema, location.pointer,
      {"$defs", "$schema", "$id", "$anchor", "$dynamicAnchor", "$vocabulary",
       "type", "properties", "required",
       // Note that most programming languages CANNOT represent the idea
       // of additional properties, mainly if they differ from the types of the
       // other properties. Therefore, we whitelist this, but we consider it to
       // be the responsability of the validator
       "additionalProperties", "minProperties", "maxProperties",
       "propertyNames", "patternProperties", "title", "description", "default",
       "deprecated", "readOnly", "writeOnly", "examples"});

  std::vector<std::pair<sourcemeta::core::JSON::String, CodegenIRObjectValue>>
      members;

  // Guaranteed by canonicalisation
  assert(subschema.defines("properties"));

  const auto &properties{subschema.at("properties")};
  if (!properties.is_object()) {
    throw CodegenUnsupportedKeywordValueError(
        schema, location.pointer, "properties", "Expected an object value");
  }

  std::unordered_set<std::string_view> required_set;
  if (subschema.defines("required")) {
    const auto &required{subschema.at("required")};
    if (!required.is_array()) {
      throw CodegenUnsupportedKeywordValueError(
          schema, location.pointer, "required", "Expected an array value");
    }

    for (const auto &item : required.as_array()) {
      if (!item.is_string()) {
        throw CodegenUnsupportedKeywordValueError(
            schema, location.pointer, "required",
            "Expected an array of string values");
      }

      // Canonicalisation adds a required property that the schema leaves
      // unconstrained, but it cannot do so for an object that forbids it
      if (!properties.defines(item.to_string())) {
        throw CodegenUnexpectedSchemaError(
            schema, location.pointer,
            "This schema requires a property that it does not allow");
      }

      required_set.insert(item.to_string());
    }
  }

  for (const auto &entry : properties.as_object()) {
    auto property_pointer{sourcemeta::core::to_pointer(location.pointer)};
    property_pointer.push_back("properties");
    property_pointer.push_back(entry.first);

    const auto property_location{
        frame.traverse(sourcemeta::core::to_weak_pointer(property_pointer))};
    assert(property_location.has_value());

    CodegenIRObjectValue member_value{
        {.pointer = std::move(property_pointer),
         .symbol = symbol(frame, property_location.value().get())},
        required_set.contains(entry.first),
        false};

    members.emplace_back(entry.first, std::move(member_value));
  }

  std::variant<bool, CodegenIRType> additional{true};
  if (subschema.defines("additionalProperties")) {
    const auto &additional_schema{subschema.at("additionalProperties")};
    auto verdict_pointer{sourcemeta::core::to_pointer(location.pointer)};
    verdict_pointer.push_back("additionalProperties");
    const auto verdict{
        boolean_verdict(schema, frame, additional_schema, verdict_pointer)};
    if (verdict.has_value()) {
      // Whether the object is closed is what the keyword says here, and the
      // form can say it from behind an edge
      additional = verdict.value();
    } else {
      auto additional_pointer{std::move(verdict_pointer)};

      const auto additional_location{frame.traverse(
          sourcemeta::core::to_weak_pointer(additional_pointer))};
      assert(additional_location.has_value());

      additional = CodegenIRType{
          .pointer = std::move(additional_pointer),
          .symbol = symbol(frame, additional_location.value().get())};
    }
  }

  std::vector<CodegenIRObjectPatternProperty> pattern;
  if (subschema.defines("patternProperties")) {
    const auto &pattern_props{subschema.at("patternProperties")};
    if (!pattern_props.is_object()) {
      throw CodegenUnsupportedKeywordValueError(schema, location.pointer,
                                                "patternProperties",
                                                "Expected an object value");
    }

    for (const auto &entry : pattern_props.as_object()) {
      auto pattern_pointer{sourcemeta::core::to_pointer(location.pointer)};
      pattern_pointer.push_back("patternProperties");
      pattern_pointer.push_back(entry.first);

      const auto pattern_location{
          frame.traverse(sourcemeta::core::to_weak_pointer(pattern_pointer))};
      assert(pattern_location.has_value());

      std::optional<std::string> prefix{std::nullopt};
      const auto regex{sourcemeta::core::to_regex(entry.first)};
      if (regex.has_value() &&
          std::holds_alternative<sourcemeta::core::RegexTypePrefix>(
              regex.value())) {
        prefix = std::get<sourcemeta::core::RegexTypePrefix>(regex.value());
      }

      pattern.push_back(CodegenIRObjectPatternProperty{
          {.pointer = std::move(pattern_pointer),
           .symbol = symbol(frame, pattern_location.value().get())},
          std::move(prefix)});
    }
  }

  return CodegenIRObject{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(members),
      std::move(additional),
      std::move(pattern)};
}

inline auto
handle_integer(const sourcemeta::core::JSON &schema,
               const sourcemeta::core::SchemaFrame &frame,
               const sourcemeta::core::SchemaFrame::Location &location,
               const sourcemeta::core::SchemaVocabularies &,
               const sourcemeta::core::SchemaResolver &,
               const sourcemeta::core::JSON &subschema) -> CodegenIRScalar {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema", "$id", "$anchor", "$dynamicAnchor",
                           "$defs", "$vocabulary", "type", "minimum", "maximum",
                           "exclusiveMinimum", "exclusiveMaximum", "multipleOf",
                           "title", "description", "default", "deprecated",
                           "readOnly", "writeOnly", "examples"});
  return CodegenIRScalar{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      CodegenIRScalarType::Integer};
}

inline auto
handle_number(const sourcemeta::core::JSON &schema,
              const sourcemeta::core::SchemaFrame &frame,
              const sourcemeta::core::SchemaFrame::Location &location,
              const sourcemeta::core::SchemaVocabularies &,
              const sourcemeta::core::SchemaResolver &,
              const sourcemeta::core::JSON &subschema) -> CodegenIRScalar {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema", "$id", "$anchor", "$dynamicAnchor",
                           "$defs", "$vocabulary", "type", "minimum", "maximum",
                           "exclusiveMinimum", "exclusiveMaximum", "multipleOf",
                           "title", "description", "default", "deprecated",
                           "readOnly", "writeOnly", "examples"});
  return CodegenIRScalar{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      CodegenIRScalarType::Number};
}

inline auto
handle_array(const sourcemeta::core::JSON &schema,
             const sourcemeta::core::SchemaFrame &frame,
             const sourcemeta::core::SchemaFrame::Location &location,
             const sourcemeta::core::SchemaVocabularies &vocabularies,
             const sourcemeta::core::SchemaResolver &,
             const sourcemeta::core::JSON &subschema) -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema",        "$id",         "$anchor",
                           "$dynamicAnchor", "$defs",       "$vocabulary",
                           "type",           "items",       "minItems",
                           "maxItems",       "uniqueItems", "contains",
                           "minContains",    "maxContains", "additionalItems",
                           "prefixItems",    "title",       "description",
                           "default",        "deprecated",  "readOnly",
                           "writeOnly",      "examples"});

  if (vocabularies.contains(sourcemeta::core::SchemaVocabularies::Known::
                                JSON_SCHEMA_2020_12_APPLICATOR) &&
      subschema.defines("prefixItems")) {
    const auto &prefix_items{subschema.at("prefixItems")};
    if (!prefix_items.is_array()) {
      throw CodegenUnsupportedKeywordValueError(
          schema, location.pointer, "prefixItems", "Expected an array value");
    }

    std::vector<CodegenIRType> tuple_items;
    for (std::size_t index = 0; index < prefix_items.size(); ++index) {
      auto item_pointer{sourcemeta::core::to_pointer(location.pointer)};
      item_pointer.push_back("prefixItems");
      item_pointer.push_back(index);

      const auto item_location{
          frame.traverse(sourcemeta::core::to_weak_pointer(item_pointer))};
      assert(item_location.has_value());

      tuple_items.push_back(
          {.pointer = std::move(item_pointer),
           .symbol = symbol(frame, item_location.value().get())});
    }

    std::optional<CodegenIRType> additional{std::nullopt};
    if (subschema.defines("items")) {
      auto additional_pointer{sourcemeta::core::to_pointer(location.pointer)};
      additional_pointer.push_back("items");

      const auto additional_location{frame.traverse(
          sourcemeta::core::to_weak_pointer(additional_pointer))};
      assert(additional_location.has_value());

      additional = CodegenIRType{
          .pointer = std::move(additional_pointer),
          .symbol = symbol(frame, additional_location.value().get())};
    }

    return CodegenIRTuple{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        std::move(tuple_items),
        std::move(additional)};
  }

  if (vocabularies.contains_any(
          {sourcemeta::core::SchemaVocabularies::Known::
               JSON_SCHEMA_2019_09_APPLICATOR,
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
           sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3}) &&
      subschema.defines("items") && subschema.at("items").is_array()) {
    const auto &items_array{subschema.at("items")};

    std::vector<CodegenIRType> tuple_items;
    for (std::size_t index = 0; index < items_array.size(); ++index) {
      auto item_pointer{sourcemeta::core::to_pointer(location.pointer)};
      item_pointer.push_back("items");
      item_pointer.push_back(index);

      const auto item_location{
          frame.traverse(sourcemeta::core::to_weak_pointer(item_pointer))};
      assert(item_location.has_value());

      tuple_items.push_back(
          {.pointer = std::move(item_pointer),
           .symbol = symbol(frame, item_location.value().get())});
    }

    std::optional<CodegenIRType> additional{std::nullopt};
    if (subschema.defines("additionalItems")) {
      auto additional_pointer{sourcemeta::core::to_pointer(location.pointer)};
      additional_pointer.push_back("additionalItems");

      const auto additional_location{frame.traverse(
          sourcemeta::core::to_weak_pointer(additional_pointer))};
      assert(additional_location.has_value());

      additional = CodegenIRType{
          .pointer = std::move(additional_pointer),
          .symbol = symbol(frame, additional_location.value().get())};
    }

    return CodegenIRTuple{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        std::move(tuple_items),
        std::move(additional)};
  }

  std::optional<CodegenIRType> items_type{std::nullopt};
  if (subschema.defines("items")) {
    auto items_pointer{sourcemeta::core::to_pointer(location.pointer)};
    items_pointer.push_back("items");

    const auto items_location{
        frame.traverse(sourcemeta::core::to_weak_pointer(items_pointer))};
    assert(items_location.has_value());

    items_type =
        CodegenIRType{.pointer = std::move(items_pointer),
                      .symbol = symbol(frame, items_location.value().get())};
  }

  return CodegenIRArray{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(items_type)};
}

inline auto handle_enum(const sourcemeta::core::JSON &schema,
                        const sourcemeta::core::SchemaFrame &frame,
                        const sourcemeta::core::SchemaFrame::Location &location,
                        const sourcemeta::core::SchemaVocabularies &,
                        const sourcemeta::core::SchemaResolver &,
                        const sourcemeta::core::JSON &subschema)
    -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema", "$id", "$anchor", "$dynamicAnchor",
                           "$defs", "$vocabulary", "enum", "title",
                           "description", "default", "deprecated", "readOnly",
                           "writeOnly", "examples"});
  const auto &enum_json{subschema.at("enum")};
  if (!enum_json.is_array()) {
    throw CodegenUnsupportedKeywordValueError(schema, location.pointer, "enum",
                                              "Expected an array value");
  }

  // Boolean and null special cases
  if (enum_json.size() == 1 && enum_json.at(0).is_null()) {
    return CodegenIRScalar{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        CodegenIRScalarType::Null};
  }
  if (enum_json.size() == 2) {
    const auto &first{enum_json.at(0)};
    const auto &second{enum_json.at(1)};
    if ((first.is_boolean() && second.is_boolean()) &&
        (first.to_boolean() != second.to_boolean())) {
      return CodegenIRScalar{
          {.pointer = sourcemeta::core::to_pointer(location.pointer),
           .symbol = symbol(frame, location)},
          CodegenIRScalarType::Boolean};
    }
  }

  std::vector<sourcemeta::core::JSON> values{enum_json.as_array().cbegin(),
                                             enum_json.as_array().cend()};
  return CodegenIREnumeration{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(values)};
}

inline auto
handle_anyof(const sourcemeta::core::JSON &schema,
             const sourcemeta::core::SchemaFrame &frame,
             const sourcemeta::core::SchemaFrame::Location &location,
             const sourcemeta::core::SchemaVocabularies &,
             const sourcemeta::core::SchemaResolver &,
             const sourcemeta::core::JSON &subschema) -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(
      schema, subschema, location.pointer,
      {"$schema", "$id", "$anchor", "$dynamicAnchor", "$defs", "$vocabulary",
       "anyOf", "title", "description", "default", "deprecated", "readOnly",
       "writeOnly", "examples", "unevaluatedProperties", "unevaluatedItems"});

  const auto &any_of{subschema.at("anyOf")};
  if (!any_of.is_array() || any_of.empty()) {
    throw CodegenUnsupportedKeywordValueError(
        schema, location.pointer, "anyOf", "Expected a non-empty array value");
  }

  std::vector<CodegenIRType> branches;
  for (std::size_t index = 0; index < any_of.size(); ++index) {
    auto branch_pointer{sourcemeta::core::to_pointer(location.pointer)};
    branch_pointer.push_back("anyOf");
    branch_pointer.push_back(index);

    const auto branch_location{
        frame.traverse(sourcemeta::core::to_weak_pointer(branch_pointer))};
    assert(branch_location.has_value());

    branches.push_back(
        {.pointer = std::move(branch_pointer),
         .symbol = symbol(frame, branch_location.value().get())});
  }

  // Where every entry of a graph that says the same thing becomes one entry, a
  // keyword that offered a choice can come out offering one branch, and the
  // entry holding it stays where it has something of its own to say beside it.
  // A choice of one is what that branch leads to
  if (branches.size() == 1) {
    return CodegenIRReference{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        std::move(branches.front())};
  }

  return CodegenIRUnion{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(branches)};
}

inline auto
handle_oneof(const sourcemeta::core::JSON &schema,
             const sourcemeta::core::SchemaFrame &frame,
             const sourcemeta::core::SchemaFrame::Location &location,
             const sourcemeta::core::SchemaVocabularies &,
             const sourcemeta::core::SchemaResolver &,
             const sourcemeta::core::JSON &subschema) -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(
      schema, subschema, location.pointer,
      {"$schema", "$id", "$anchor", "$dynamicAnchor", "$defs", "$vocabulary",
       "oneOf", "title", "description", "default", "deprecated", "readOnly",
       "writeOnly", "examples", "unevaluatedProperties", "unevaluatedItems"});

  const auto &one_of{subschema.at("oneOf")};
  if (!one_of.is_array() || one_of.empty()) {
    throw CodegenUnsupportedKeywordValueError(
        schema, location.pointer, "oneOf", "Expected a non-empty array value");
  }

  std::vector<CodegenIRType> branches;
  for (std::size_t index = 0; index < one_of.size(); ++index) {
    auto branch_pointer{sourcemeta::core::to_pointer(location.pointer)};
    branch_pointer.push_back("oneOf");
    branch_pointer.push_back(index);

    const auto branch_location{
        frame.traverse(sourcemeta::core::to_weak_pointer(branch_pointer))};
    assert(branch_location.has_value());

    branches.push_back(
        {.pointer = std::move(branch_pointer),
         .symbol = symbol(frame, branch_location.value().get())});
  }

  // A `oneOf` of one branch asks for exactly what that branch asks for, so it
  // leads to that branch rather than standing for a union of one. Such a
  // `oneOf` survives canonicalisation where what the branch names is reached
  // from elsewhere too, and in any dialect the graph form does not cover
  if (branches.size() == 1) {
    return CodegenIRReference{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        std::move(branches.front())};
  }

  return CodegenIRUnion{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(branches)};
}

inline auto handle_ref(const sourcemeta::core::JSON &schema,
                       const sourcemeta::core::SchemaFrame &frame,
                       const sourcemeta::core::SchemaFrame::Location &location,
                       const sourcemeta::core::SchemaVocabularies &,
                       const sourcemeta::core::SchemaResolver &,
                       const sourcemeta::core::JSON &subschema)
    -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema", "$id", "$anchor", "$dynamicAnchor",
                           "$defs", "$vocabulary", "$ref", "title",
                           "description", "default", "deprecated", "readOnly",
                           "writeOnly", "examples"});

  auto ref_pointer{sourcemeta::core::to_pointer(location.pointer)};
  ref_pointer.push_back("$ref");
  const auto ref_weak_pointer{sourcemeta::core::to_weak_pointer(ref_pointer)};

  const auto reference{frame.reference(
      sourcemeta::core::SchemaReferenceType::Static, ref_weak_pointer)};
  assert(reference.has_value());

  const auto &destination{reference.value().get().destination};
  const auto target{frame.traverse(destination)};
  if (!target.has_value()) {
    throw CodegenUnexpectedSchemaError(
        schema, location.pointer, "Could not resolve reference destination");
  }

  const auto &target_location{target.value().get()};

  return CodegenIRReference{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      {.pointer = sourcemeta::core::to_pointer(target_location.pointer),
       .symbol = symbol(frame, target_location)}};
}

inline auto
handle_dynamic_ref(const sourcemeta::core::JSON &schema,
                   const sourcemeta::core::SchemaFrame &frame,
                   const sourcemeta::core::SchemaFrame::Location &location,
                   const sourcemeta::core::SchemaVocabularies &,
                   const sourcemeta::core::SchemaResolver &,
                   const sourcemeta::core::JSON &subschema) -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema", "$id", "$anchor", "$dynamicAnchor",
                           "$defs", "$vocabulary", "$dynamicRef", "title",
                           "description", "default", "deprecated", "readOnly",
                           "writeOnly", "examples"});

  auto ref_pointer{sourcemeta::core::to_pointer(location.pointer)};
  ref_pointer.push_back("$dynamicRef");
  const auto ref_weak_pointer{sourcemeta::core::to_weak_pointer(ref_pointer)};

  // Note: The frame internally converts single-target dynamic references to
  // static reference
  const auto static_reference{frame.reference(
      sourcemeta::core::SchemaReferenceType::Static, ref_weak_pointer)};
  if (static_reference.has_value()) {
    const auto &destination{static_reference.value().get().destination};
    const auto target{frame.traverse(destination)};
    if (!target.has_value()) {
      throw CodegenUnexpectedSchemaError(
          schema, location.pointer, "Could not resolve reference destination");
    }

    const auto &target_location{target.value().get()};

    return CodegenIRReference{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        {.pointer = sourcemeta::core::to_pointer(target_location.pointer),
         .symbol = symbol(frame, target_location)}};
  }

  // Multi-target dynamic reference: find all dynamic anchors with the matching
  // fragment and emit a union of all possible targets
  const auto dynamic_reference{frame.reference(
      sourcemeta::core::SchemaReferenceType::Dynamic, ref_weak_pointer)};
  assert(dynamic_reference.has_value());
  assert(dynamic_reference.value().get().fragment.has_value());
  const auto &fragment{dynamic_reference.value().get().fragment.value()};

  std::vector<CodegenIRType> branches;
  frame.for_each_anchor(
      sourcemeta::core::SchemaReferenceType::Dynamic,
      [&](const std::string_view uri,
          const sourcemeta::core::SchemaFrame::Location &entry) -> void {
        const sourcemeta::core::URI anchor_uri{
            sourcemeta::core::JSON::String{uri}};
        const auto anchor_fragment{anchor_uri.fragment()};
        if (!anchor_fragment.has_value() ||
            anchor_fragment.value() != fragment) {
          return;
        }

        branches.push_back(
            {.pointer = sourcemeta::core::to_pointer(entry.pointer),
             .symbol = symbol(frame, entry)});
      });

  assert(!branches.empty());
  return CodegenIRUnion{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(branches)};
}

inline auto
handle_allof(const sourcemeta::core::JSON &schema,
             const sourcemeta::core::SchemaFrame &frame,
             const sourcemeta::core::SchemaFrame::Location &location,
             const sourcemeta::core::SchemaVocabularies &,
             const sourcemeta::core::SchemaResolver &,
             const sourcemeta::core::JSON &subschema) -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(
      schema, subschema, location.pointer,
      {"$schema", "$id", "$anchor", "$dynamicAnchor", "$defs", "$vocabulary",
       "allOf", "title", "description", "default", "deprecated", "readOnly",
       "writeOnly", "examples", "unevaluatedProperties", "unevaluatedItems"});

  const auto &all_of{subschema.at("allOf")};
  if (!all_of.is_array() || all_of.empty()) {
    throw CodegenUnsupportedKeywordValueError(
        schema, location.pointer, "allOf", "Expected a non-empty array value");
  }

  if (all_of.size() == 1) {
    auto target_pointer{sourcemeta::core::to_pointer(location.pointer)};
    target_pointer.push_back("allOf");
    target_pointer.push_back(static_cast<std::size_t>(0));

    const auto target_location{
        frame.traverse(sourcemeta::core::to_weak_pointer(target_pointer))};
    assert(target_location.has_value());

    return CodegenIRReference{
        {.pointer = sourcemeta::core::to_pointer(location.pointer),
         .symbol = symbol(frame, location)},
        {.pointer = std::move(target_pointer),
         .symbol = symbol(frame, target_location.value().get())}};
  }

  std::vector<CodegenIRType> branches;
  for (std::size_t index = 0; index < all_of.size(); ++index) {
    auto branch_pointer{sourcemeta::core::to_pointer(location.pointer)};
    branch_pointer.push_back("allOf");
    branch_pointer.push_back(index);

    const auto branch_location{
        frame.traverse(sourcemeta::core::to_weak_pointer(branch_pointer))};
    assert(branch_location.has_value());

    branches.push_back(
        {.pointer = std::move(branch_pointer),
         .symbol = symbol(frame, branch_location.value().get())});
  }

  return CodegenIRIntersection{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      std::move(branches)};
}

inline auto
handle_if_then_else(const sourcemeta::core::JSON &schema,
                    const sourcemeta::core::SchemaFrame &frame,
                    const sourcemeta::core::SchemaFrame::Location &location,
                    const sourcemeta::core::SchemaVocabularies &,
                    const sourcemeta::core::SchemaResolver &,
                    const sourcemeta::core::JSON &subschema)
    -> CodegenIREntity {
  ONLY_WHITELIST_KEYWORDS(schema, subschema, location.pointer,
                          {"$schema", "$id", "$anchor", "$dynamicAnchor",
                           "$defs", "$vocabulary", "if", "then", "else",
                           "title", "description", "default", "deprecated",
                           "readOnly", "writeOnly", "examples",
                           "unevaluatedProperties", "unevaluatedItems"});

  assert(subschema.defines("if"));
  assert(subschema.defines("then"));
  assert(subschema.defines("else"));

  auto if_pointer{sourcemeta::core::to_pointer(location.pointer)};
  if_pointer.push_back("if");
  const auto if_location{
      frame.traverse(sourcemeta::core::to_weak_pointer(if_pointer))};
  assert(if_location.has_value());

  auto then_pointer{sourcemeta::core::to_pointer(location.pointer)};
  then_pointer.push_back("then");
  const auto then_location{
      frame.traverse(sourcemeta::core::to_weak_pointer(then_pointer))};
  assert(then_location.has_value());

  auto else_pointer{sourcemeta::core::to_pointer(location.pointer)};
  else_pointer.push_back("else");
  const auto else_location{
      frame.traverse(sourcemeta::core::to_weak_pointer(else_pointer))};
  assert(else_location.has_value());

  return CodegenIRConditional{
      {.pointer = sourcemeta::core::to_pointer(location.pointer),
       .symbol = symbol(frame, location)},
      {.pointer = std::move(if_pointer),
       .symbol = symbol(frame, if_location.value().get())},
      {.pointer = std::move(then_pointer),
       .symbol = symbol(frame, then_location.value().get())},
      {.pointer = std::move(else_pointer),
       .symbol = symbol(frame, else_location.value().get())}};
}

// This is the module's public definition, so it keeps external linkage, and
// the header it sits in is included by that module's one translation unit
// NOLINTNEXTLINE(misc-definitions-in-headers)
auto default_compiler(const sourcemeta::core::JSON &schema,
                      const sourcemeta::core::SchemaFrame &frame,
                      const sourcemeta::core::SchemaFrame::Location &location,
                      const sourcemeta::core::SchemaResolver &resolver,
                      const sourcemeta::core::JSON &subschema)
    -> CodegenIREntity {
  const auto &vocabularies{frame.vocabularies(location, resolver)};
  assert(!vocabularies.empty());

  // Be strict with vocabulary support
  static const std::unordered_set<sourcemeta::core::SchemaVocabularies::URI>
      SUPPORTED{
          sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_APPLICATOR,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_VALIDATION,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_UNEVALUATED,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_CONTENT,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_META_DATA,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_FORMAT_ANNOTATION,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2020_12_FORMAT_ASSERTION,
          sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2019_09_APPLICATOR,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2019_09_VALIDATION,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2019_09_CONTENT,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2019_09_META_DATA,
          sourcemeta::core::SchemaVocabularies::Known::
              JSON_SCHEMA_2019_09_FORMAT,
          sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
          sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
          sourcemeta::core::SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4};
  vocabularies.throw_if_any_unsupported(SUPPORTED,
                                        "Unsupported required vocabulary");

  // The canonicaliser ensures that every subschema schema is only in one of the
  // following shapes

  if (subschema.is_boolean()) {
    if (subschema.to_boolean()) {
      return handle_any(schema, frame, location, vocabularies, resolver,
                        subschema);
    }
    return handle_impossible(schema, frame, location, vocabularies, resolver,
                             subschema);
  }
  if (subschema.defines("type")) {
    const auto &type_value{subschema.at("type")};
    if (!type_value.is_string()) {
      throw CodegenUnsupportedKeywordValueError(
          schema, location.pointer, "type", "Expected a string value");
    }

    const auto &type_string{type_value.to_string()};

    // The canonicaliser transforms any other type
    if (type_string == "string") {
      return handle_string(schema, frame, location, vocabularies, resolver,
                           subschema);
    }
    if (type_string == "object") {
      return handle_object(schema, frame, location, vocabularies, resolver,
                           subschema);
    }
    if (type_string == "integer") {
      return handle_integer(schema, frame, location, vocabularies, resolver,
                            subschema);
    }
    if (type_string == "number") {
      return handle_number(schema, frame, location, vocabularies, resolver,
                           subschema);
    }
    if (type_string == "array") {
      return handle_array(schema, frame, location, vocabularies, resolver,
                          subschema);
    }
    throw CodegenUnsupportedKeywordValueError(schema, location.pointer, "type",
                                              "Unsupported type value");
  }
  if (subschema.defines("enum")) {
    return handle_enum(schema, frame, location, vocabularies, resolver,
                       subschema);
  }
  if (subschema.defines("anyOf")) {
    return handle_anyof(schema, frame, location, vocabularies, resolver,
                        subschema);
    // This is usually a good enough approximation. We usually can't check that
    // the other types DO NOT match, but that is in a way a validation concern
  }
  if (subschema.defines("oneOf")) {
    return handle_oneof(schema, frame, location, vocabularies, resolver,
                        subschema);
  }
  if (subschema.defines("allOf")) {
    return handle_allof(schema, frame, location, vocabularies, resolver,
                        subschema);
  }
  if (subschema.defines("$dynamicRef")) {
    return handle_dynamic_ref(schema, frame, location, vocabularies, resolver,
                              subschema);
  }
  if (subschema.defines("$ref")) {
    return handle_ref(schema, frame, location, vocabularies, resolver,
                      subschema);
  }
  if (subschema.defines("if")) {
    return handle_if_then_else(schema, frame, location, vocabularies, resolver,
                               subschema);
  }
  if (subschema.defines("not")) {
    // Negating the schema every instance satisfies is how a dialect whose
    // booleans are not entries of the graph says that nothing satisfies this
    const auto verdict{
        boolean_verdict(schema, frame, subschema,
                        sourcemeta::core::to_pointer(location.pointer))};
    if (verdict.has_value() && !verdict.value()) {
      return handle_impossible(schema, frame, location, vocabularies, resolver,
                               subschema);
    }

    throw CodegenUnsupportedKeywordError(schema, location.pointer, "not",
                                         "Unsupported keyword in subschema");
  }
  throw CodegenUnexpectedSchemaError(schema, location.pointer,
                                     "Unsupported schema");
}

} // namespace sourcemeta::blaze

#endif
