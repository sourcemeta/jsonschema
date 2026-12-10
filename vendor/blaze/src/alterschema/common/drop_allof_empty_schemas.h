class DropAllOfEmptySchemas final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  DropAllOfEmptySchemas()
      : SchemaTransformRule{"drop_allof_empty_schemas",
                            "Empty schemas in `allOf` are redundant and can be "
                            "removed"} {
  }

  [[nodiscard]] auto condition(
      const JSON &schema, const JSON &, const SchemaVocabularies &vocabularies,
      const SchemaFrame &, const SchemaFrame::Location &, const SchemaWalker &,
      const SchemaResolver &) const -> SchemaTransformRule::Result override {
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::OPENAPI_3_0_BASE}));
    ONLY_CONTINUE_IF(schema.is_object());
    const auto *all_of{schema.try_at("allOf")};
    ONLY_CONTINUE_IF(all_of && all_of->is_array() && !all_of->empty());
    ONLY_CONTINUE_IF(std::ranges::any_of(all_of->as_array(), is_empty_schema));
    return applies_to_keywords("allOf");
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    auto new_allof{JSON::make_array()};
    for (const auto &entry : schema.at("allOf").as_array()) {
      if (!is_empty_schema(entry)) {
        new_allof.push_back(entry);
      }
    }

    if (new_allof.empty()) {
      schema.erase("allOf");
    } else {
      // Re-assign instead of the deleting in place to invalid memory addresses
      // and avoid confusing the transformer
      schema.assign("allOf", std::move(new_allof));
    }
  }
};
