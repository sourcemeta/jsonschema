class OneOfToAnyOfDisjointTypes final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  OneOfToAnyOfDisjointTypes()
      : SchemaTransformRule{
            "oneof_to_anyof_disjoint_types",
            "A `oneOf` where all branches have disjoint types can be safely "
            "converted to `anyOf`"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const
      -> SchemaTransformRule::Result override {
    static const JSON::String KEYWORD{"oneOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::OPENAPI_3_0_BASE}) &&
        schema.is_object());

    const auto *oneof_value{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(oneof_value && oneof_value->is_array() &&
                     oneof_value->size() > 1);

    const auto has_validation_vocabulary{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_2,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_1,
         SchemaVocabularies::Known::OPENAPI_3_0_BASE})};

    const auto has_const_vocabulary{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6})};

    std::vector<JSON::TypeSet> type_sets;
    type_sets.reserve(oneof_value->size());

    for (const auto &branch : oneof_value->as_array()) {
      ONLY_CONTINUE_IF(branch.is_object());

      const auto *type_value{branch.try_at("type")};
      const auto *const_value{has_const_vocabulary ? branch.try_at("const")
                                                   : nullptr};
      const auto *enum_value{has_validation_vocabulary ? branch.try_at("enum")
                                                       : nullptr};
      const auto has_enum{(enum_value != nullptr) && enum_value->is_array()};

      if (type_value != nullptr) {
        auto branch_types{parse_schema_type(*type_value)};
        ONLY_CONTINUE_IF(branch_types.any());
        if (is_nullable(branch, vocabularies)) {
          branch_types.set(std::to_underlying(JSON::Type::Null));
        }
        type_sets.push_back(branch_types);
      } else if ((const_value != nullptr) && !has_enum) {
        JSON::TypeSet branch_types;
        branch_types.set(std::to_underlying(const_value->type()));
        type_sets.push_back(branch_types);
      } else if (has_enum && (const_value == nullptr)) {
        JSON::TypeSet branch_types;
        for (const auto &item : enum_value->as_array()) {
          branch_types.set(std::to_underlying(item.type()));
        }
        type_sets.push_back(branch_types);
      } else {
        return false;
      }
    }

    for (std::size_t index = 0; index < type_sets.size(); ++index) {
      for (std::size_t other = index + 1; other < type_sets.size(); ++other) {
        ONLY_CONTINUE_IF((type_sets[index] & type_sets[other]).none());
      }
    }

    return applies_to_keywords(KEYWORD);
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.rename("oneOf", "anyOf");
  }

  [[nodiscard]] auto
  rereference(const std::string_view, const Pointer &origin [[maybe_unused]],
              const Pointer &target, const Pointer &current) const
      -> Pointer override {
    const Pointer oneof_prefix{current.concat("oneOf")};
    const Pointer anyof_prefix{current.concat("anyOf")};
    return target.rebase(oneof_prefix, anyof_prefix);
  }
};
