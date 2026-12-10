class ItemsSchemaDefault final : public SchemaTransformRule {
private:
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const std::string KEYWORD{"items"};

public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  ItemsSchemaDefault()
      : SchemaTransformRule{"items_schema_default",
                            "Setting the `items` keyword to the true schema "
                            "does not add any further constraint"} {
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
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_2,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_2_HYPER,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_1,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_1_HYPER,
             SchemaVocabularies::Known::OPENAPI_3_0_BASE}) &&
        schema.is_object() && schema.defines(KEYWORD) &&
        ((schema.at(KEYWORD).is_boolean() && schema.at(KEYWORD).to_boolean()) ||
         (schema.at(KEYWORD).is_object() && schema.at(KEYWORD).empty())));
    ONLY_CONTINUE_IF(!frame.has_references_through(
        location.pointer, WeakPointer::Token{std::cref(KEYWORD)}));

    // OpenAPI 3.0 asks that `items` be present whenever `type` names `array`,
    // so the keyword has to stay however little it constrains
    if (vocabularies.contains(SchemaVocabularies::Known::OPENAPI_3_0_BASE)) {
      const auto *type{schema.try_at("type")};
      ONLY_CONTINUE_IF(!(type != nullptr && type->is_string() &&
                         type->to_string() == "array"));
    }

    return applies_to_keywords(KEYWORD);
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.erase(KEYWORD);
  }
};
