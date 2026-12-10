class AllOfFalseSimplify final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  AllOfFalseSimplify() : SchemaTransformRule{"allof_false_simplify"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"allOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6}) &&
        schema.is_object() && !schema.defines("not"));

    const auto *all_of{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(all_of && all_of->is_array());

    for (std::size_t index = 0; index < all_of->size(); ++index) {
      const auto &entry{all_of->at(index)};
      if (says_nothing_satisfies(entry, vocabularies)) {
        ONLY_CONTINUE_IF(!frame.has_references_through(
            location.pointer,
            sourcemeta::core::WeakPointer::Token{std::cref(KEYWORD)}));
        return true;
      }
    }

    return false;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    schema.at("allOf").into(sourcemeta::core::JSON{true});
    schema.rename("allOf", "not");
  }
};
