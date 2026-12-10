class ForbidEmptyEnum final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  ForbidEmptyEnum()
      : SchemaTransformRule{"forbid_empty_enum",
                            "An empty `enum` validates nothing and is "
                            "unsatisfiable"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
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
        schema.is_object() && !schema.defines("not"));

    const auto *enum_value{schema.try_at("enum")};
    ONLY_CONTINUE_IF(enum_value && enum_value->is_array() &&
                     enum_value->empty());
    ONLY_CONTINUE_IF(!frame.has_references_through(location.pointer));
    return applies_to_keywords("enum");
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.at("enum").into(JSON::make_object());
    schema.rename("enum", "not");
  }
};
