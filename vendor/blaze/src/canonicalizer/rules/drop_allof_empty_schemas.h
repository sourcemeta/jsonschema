class DropAllOfEmptySchemas final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  DropAllOfEmptySchemas() : SchemaTransformRule{"drop_allof_empty_schemas"} {
  }

  [[nodiscard]] auto condition(const sourcemeta::core::JSON &schema,
                               const sourcemeta::core::JSON &,
                               const SchemaVocabularies &vocabularies,
                               const SchemaFrame &frame,
                               const SchemaFrame::Location &location,
                               const SchemaWalker &,
                               const SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"allOf"};
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}));
    ONLY_CONTINUE_IF(schema.is_object());
    const auto *all_of{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(all_of && all_of->is_array() && !all_of->empty());
    ONLY_CONTINUE_IF(std::ranges::any_of(all_of->as_array(), is_empty_schema));

    // Taking a branch away renumbers the ones after it, and a reference that
    // names a branch by its position would come to mean another one
    auto keyword_pointer{location.pointer};
    keyword_pointer.push_back(std::cref(KEYWORD));
    ONLY_CONTINUE_IF(!frame.has_references_through(keyword_pointer));
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    auto new_allof{sourcemeta::core::JSON::make_array()};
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
