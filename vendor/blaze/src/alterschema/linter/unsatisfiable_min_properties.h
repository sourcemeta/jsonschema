class UnsatisfiableMinProperties final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  UnsatisfiableMinProperties()
      : SchemaTransformRule{
            "unsatisfiable_min_properties",
            "Setting `minProperties` to a number less than `required` does "
            "not add any further constraint"} {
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
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::OPENAPI_3_0_BASE}) &&
        schema.is_object());

    const auto *min_properties{schema.try_at("minProperties")};
    ONLY_CONTINUE_IF(min_properties && min_properties->is_integer());
    const auto *required{schema.try_at("required")};
    ONLY_CONTINUE_IF(required && required->is_array() && required->unique() &&
                     std::cmp_greater_equal(required->size(),
                                            static_cast<std::uint64_t>(
                                                min_properties->to_integer())));
    return applies_to_keywords("minProperties", "required");
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.erase("minProperties");
  }
};
