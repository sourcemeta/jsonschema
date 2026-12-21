class OneOfToAnyOfDisjointTypes final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  OneOfToAnyOfDisjointTypes()
      : SchemaTransformRule{"oneof_to_anyof_disjoint_types"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"oneOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
        schema.is_object());

    const auto *oneof_value{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(oneof_value && oneof_value->is_array() &&
                     oneof_value->size() > 1);

    const auto has_validation_vocabulary{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4})};

    const auto has_const_vocabulary{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6})};

    std::vector<sourcemeta::core::JSON::TypeSet> type_sets;
    type_sets.reserve(oneof_value->size());

    // A branch that names the values it accepts is read by those values
    // rather than by their types, which is finer: two branches that name
    // different numbers share no instance even where the types do. Empty
    // where the branch names types instead
    std::vector<std::vector<const sourcemeta::core::JSON *>> value_sets;
    value_sets.reserve(oneof_value->size());

    for (const auto &branch : oneof_value->as_array()) {
      ONLY_CONTINUE_IF(branch.is_object());

      const auto *type_value{branch.try_at("type")};
      const auto *const_value{has_const_vocabulary ? branch.try_at("const")
                                                   : nullptr};
      const auto *enum_value{has_validation_vocabulary ? branch.try_at("enum")
                                                       : nullptr};
      const auto has_enum{(enum_value != nullptr) && enum_value->is_array()};

      if (type_value != nullptr) {
        const auto branch_types{parse_schema_type(*type_value)};
        ONLY_CONTINUE_IF(branch_types.any());
        type_sets.push_back(branch_types);
        value_sets.emplace_back();
      } else if ((const_value != nullptr) && !has_enum) {
        type_sets.emplace_back();
        value_sets.push_back({const_value});
      } else if (has_enum && (const_value == nullptr)) {
        std::vector<const sourcemeta::core::JSON *> branch_values;
        branch_values.reserve(enum_value->size());
        for (const auto &item : enum_value->as_array()) {
          branch_values.push_back(&item);
        }
        ONLY_CONTINUE_IF(!branch_values.empty());
        type_sets.emplace_back();
        value_sets.push_back(std::move(branch_values));
      } else {
        return false;
      }
    }

    for (std::size_t index = 0; index < type_sets.size(); ++index) {
      for (std::size_t other = index + 1; other < type_sets.size(); ++other) {
        ONLY_CONTINUE_IF(are_disjoint(type_sets[index], value_sets[index],
                                      type_sets[other], value_sets[other]));
      }
    }

    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    schema.rename("oneOf", "anyOf");
  }

  // Whether no instance at all can match both branches, which is what lets
  // the exclusive choice be read as a plain one
  [[nodiscard]] static auto
  are_disjoint(const sourcemeta::core::JSON::TypeSet &first_types,
               const std::vector<const sourcemeta::core::JSON *> &first_values,
               const sourcemeta::core::JSON::TypeSet &second_types,
               const std::vector<const sourcemeta::core::JSON *> &second_values)
      -> bool {
    if (!first_values.empty() && !second_values.empty()) {
      return std::ranges::none_of(
          first_values, [&second_values](const auto *left) -> bool {
            return std::ranges::any_of(
                second_values,
                [left](const auto *right) -> bool { return *left == *right; });
          });
    }

    if (!first_values.empty()) {
      return std::ranges::none_of(first_values,
                                  [&second_types](const auto *value) -> bool {
                                    return type_can_equal(second_types, *value);
                                  });
    }

    if (!second_values.empty()) {
      return std::ranges::none_of(second_values,
                                  [&first_types](const auto *value) -> bool {
                                    return type_can_equal(first_types, *value);
                                  });
    }

    return (first_types & second_types).none();
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &origin
                                 [[maybe_unused]],
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    const sourcemeta::core::Pointer oneof_prefix{current.concat("oneOf")};
    const sourcemeta::core::Pointer anyof_prefix{current.concat("anyOf")};
    return target.rebase(oneof_prefix, anyof_prefix);
  }
};
