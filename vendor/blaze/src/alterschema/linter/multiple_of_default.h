class MultipleOfDefault final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  MultipleOfDefault()
      : SchemaTransformRule{
            "multiple_of_default",
            "Setting `multipleOf` to 1 does not add any further constraint"} {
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

    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type && type->is_string() &&
                     type->to_string() == "integer");

    const auto *multiple_of{schema.try_at("multipleOf")};
    ONLY_CONTINUE_IF(
        multiple_of &&
        ((multiple_of->is_integer() && multiple_of->to_integer() == 1) ||
         (multiple_of->is_real() && multiple_of->to_real() == 1.0) ||
         (multiple_of->is_decimal() &&
          multiple_of->to_decimal() == sourcemeta::core::Decimal{1})));
    return applies_to_keywords("multipleOf");
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.erase("multipleOf");
  }
};
