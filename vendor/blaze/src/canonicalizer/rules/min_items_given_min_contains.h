class MinItemsGivenMinContains final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  MinItemsGivenMinContains()
      : SchemaTransformRule{"min_items_given_min_contains"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION}) &&
        schema.is_object() && schema.defines("contains"));

    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type && type->is_string() && type->to_string() == "array");

    static const sourcemeta::core::JSON ZERO{0};
    const auto *minimum_contains{schema.try_at("minContains")};
    ONLY_CONTINUE_IF(minimum_contains && minimum_contains->is_integral() &&
                     *minimum_contains > ZERO);

    const auto *minimum_items{schema.try_at("minItems")};
    ONLY_CONTINUE_IF(
        minimum_items == nullptr ||
        (minimum_items->is_integral() && *minimum_items < *minimum_contains));
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    schema.assign("minItems", schema.at("minContains"));
  }
};
