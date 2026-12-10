class AnyOfTrueSimplify final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  AnyOfTrueSimplify()
      : SchemaTransformRule{
            "anyof_true_simplify",
            "An `anyOf` with a `true` or `{}` branch always succeeds"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &root,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const
      -> SchemaTransformRule::Result override {
    static const JSON::String KEYWORD{"anyOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::OPENAPI_3_0_BASE}) &&
        schema.is_object() && schema.defines(KEYWORD) &&
        schema.at(KEYWORD).is_array());

    // When unevaluated keywords are present at this level or any
    // ancestor, `anyOf` annotations are semantically meaningful even
    // if one branch always succeeds
    if (vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR})) {
      auto cursor{std::cref(location)};
      while (true) {
        const auto &current_schema{
            sourcemeta::core::get(root, cursor.get().pointer)};
        if (current_schema.is_object() &&
            (current_schema.defines("unevaluatedItems") ||
             current_schema.defines("unevaluatedProperties"))) {
          return false;
        }
        if (!cursor.get().parent.has_value()) {
          break;
        }
        const auto parent_location{frame.traverse(cursor.get().parent.value())};
        if (!parent_location.has_value()) {
          break;
        }
        cursor = parent_location.value();
      }
    }

    const auto &anyof{schema.at(KEYWORD)};
    for (std::size_t index = 0; index < anyof.size(); ++index) {
      const auto &entry{anyof.at(index)};
      if ((entry.is_boolean() && entry.to_boolean()) ||
          (entry.is_object() && entry.empty())) {
        ONLY_CONTINUE_IF(!frame.has_references_through(
            location.pointer, WeakPointer::Token{std::cref(KEYWORD)}));
        return applies_to_pointers({Pointer{KEYWORD, index}});
      }
    }

    return false;
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.erase("anyOf");
  }
};
