class TypeInheritInPlace final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  TypeInheritInPlace() : SchemaTransformRule{"type_inherit_in_place"} {
  }

  [[nodiscard]] auto condition(
      const sourcemeta::core::JSON &schema, const sourcemeta::core::JSON &root,
      const sourcemeta::core::SchemaVocabularies &vocabularies,
      const sourcemeta::core::SchemaFrame &frame,
      const sourcemeta::core::SchemaFrame::Location &location,
      const sourcemeta::core::SchemaWalker &walker,
      const sourcemeta::core::SchemaResolver &resolver) const -> bool override {
    ONLY_CONTINUE_IF(schema.is_object());
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}));
    ONLY_CONTINUE_IF(!schema.defines("type"));
    ONLY_CONTINUE_IF(!schema.defines("enum"));
    // A type read off a sibling or an ancestor holds where this subschema
    // sits, and says nothing about anywhere else it is reached from. Writing
    // it in would narrow the subschema for every reference that arrives with
    // surroundings of its own
    ONLY_CONTINUE_IF(!frame.has_references_to(location.pointer));
    ONLY_CONTINUE_IF(
        !vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6}) ||
        !schema.defines("const"));

    for (const auto &entry : schema.as_object()) {
      const auto &keyword_type{walker(entry.first, vocabularies).type};
      ONLY_CONTINUE_IF(keyword_type != SchemaKeywordType::Reference);
      ONLY_CONTINUE_IF(keyword_type ==
                           SchemaKeywordType::ApplicatorValueInPlaceOther ||
                       !is_in_place_applicator(keyword_type));
    }

    // Walk up through in-place applicators excluding `allOf`. In `allOf` the
    // parent's type already constrains all branches (a conjunction), and other
    // rules may want to lift type out of conjunctions
    const auto ancestor{walk_up(
        root, frame, location, walker, resolver,
        [](const SchemaKeywordType keyword_type) -> bool {
          return is_in_place_applicator(keyword_type) &&
                 keyword_type != SchemaKeywordType::ApplicatorElementsInPlace;
        },
        [](const sourcemeta::core::JSON &ancestor_schema,
           const SchemaVocabularies &) -> bool {
          return ancestor_schema.defines("type");
        })};

    if (ancestor.has_value()) {
      const auto &ancestor_type{
          sourcemeta::core::get(root, ancestor.value().get()).at("type")};
      if (ancestor_type.is_array()) {
        for (const auto &element : ancestor_type.as_array()) {
          if (!element.is_string()) {
            return false;
          }
        }
      }
      this->inherited_type_ = ancestor_type;
      return true;
    }

    auto walk_pointer{location.pointer};
    auto walk_parent{location.parent};
    while (walk_parent.has_value()) {
      const auto &walk_parent_pointer{walk_parent.value()};
      const auto walk_relative{walk_pointer.resolve_from(walk_parent_pointer)};
      if (walk_relative.empty() || !walk_relative.at(0).is_property()) {
        break;
      }
      const auto walk_entry{frame.traverse(walk_parent_pointer)};
      if (!walk_entry.has_value()) {
        break;
      }
      const auto &walk_vocabularies{
          frame.vocabularies(walk_entry.value().get(), resolver)};
      const auto walk_keyword_type{
          walker(walk_relative.at(0).to_property(), walk_vocabularies).type};

      if (!is_in_place_applicator(walk_keyword_type)) {
        break;
      }

      if (walk_keyword_type == SchemaKeywordType::ApplicatorElementsInPlace &&
          walk_relative.size() >= 2 && walk_relative.at(1).is_index()) {
        const auto branch_index{walk_relative.at(1).to_index()};
        const auto &allof_parent{
            sourcemeta::core::get(root, walk_parent_pointer)};
        const auto &keyword_name{walk_relative.at(0).to_property()};
        const auto *branches{allof_parent.is_object()
                                 ? allof_parent.try_at(keyword_name)
                                 : nullptr};
        if ((branches != nullptr) && branches->is_array()) {
          for (std::size_t index = 0; index < branches->size(); ++index) {
            if (index == branch_index) {
              continue;
            }
            const auto &sibling{branches->at(index)};
            if (!sibling.is_object()) {
              continue;
            }
            const auto *sibling_type{sibling.try_at("type")};
            if ((sibling_type != nullptr) && sibling_type->is_string()) {
              this->inherited_type_ = *sibling_type;
              return true;
            }
            const auto *sibling_enum{sibling.try_at("enum")};
            if ((sibling_enum != nullptr) && sibling_enum->is_array() &&
                !sibling_enum->empty()) {
              const auto inferred{infer_type_from_enum(*sibling_enum)};
              if (!inferred.empty()) {
                this->inherited_type_ = sourcemeta::core::JSON{inferred};
                return true;
              }
            }
            const auto *sibling_ref{sibling.try_at("$ref")};
            if ((sibling_ref != nullptr) && sibling_ref->is_string()) {
              const auto ref_target{frame.traverse(sibling_ref->to_string())};
              if (ref_target.has_value()) {
                const auto &ref_schema{sourcemeta::core::get(
                    root, ref_target.value().get().pointer)};
                const auto *ref_type{ref_schema.is_object()
                                         ? ref_schema.try_at("type")
                                         : nullptr};
                if ((ref_type != nullptr) && ref_type->is_string()) {
                  this->inherited_type_ = *ref_type;
                  return true;
                }
              }
            }
          }
        }
      }

      walk_pointer = walk_parent_pointer;
      walk_parent = walk_entry.value().get().parent;
    }

    return false;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    schema.assign("type", this->inherited_type_);
  }

private:
  static auto infer_type_from_enum(const sourcemeta::core::JSON &enum_array)
      -> std::string_view {
    using Type = sourcemeta::core::JSON::Type;
    bool all_null{true};
    bool all_boolean{true};
    bool all_integer{true};
    bool all_number{true};
    bool all_string{true};
    bool all_array{true};
    bool all_object{true};

    for (const auto &value : enum_array.as_array()) {
      const auto value_type{value.type()};
      if (value_type != Type::Null) {
        all_null = false;
      }
      if (value_type != Type::Boolean) {
        all_boolean = false;
      }
      if (value_type != Type::Integer) {
        all_integer = false;
      }
      if (value_type != Type::Integer && value_type != Type::Real) {
        all_number = false;
      }
      if (value_type != Type::String) {
        all_string = false;
      }
      if (value_type != Type::Array) {
        all_array = false;
      }
      if (value_type != Type::Object) {
        all_object = false;
      }
    }

    if (all_string) {
      return "string";
    }
    if (all_integer) {
      return "integer";
    }
    if (all_number) {
      return "number";
    }
    if (all_object) {
      return "object";
    }
    if (all_array) {
      return "array";
    }
    if (all_null) {
      return "null";
    }
    if (all_boolean) {
      return "boolean";
    }
    return "";
  }

  mutable sourcemeta::core::JSON inherited_type_{
      sourcemeta::core::JSON{nullptr}};
};
