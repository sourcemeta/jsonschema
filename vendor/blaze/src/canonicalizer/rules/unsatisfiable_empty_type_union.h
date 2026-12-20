class UnsatisfiableEmptyTypeUnion final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  UnsatisfiableEmptyTypeUnion()
      : SchemaTransformRule{"unsatisfiable_empty_type_union"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    // Only Draft 3 lets the union be empty. From Draft 4 on it must carry at
    // least one entry, so there is no such document to canonicalize
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}) &&
        schema.is_object());

    // A union of no alternatives is one nothing can match
    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type && type->is_array() && type->empty());

    // Collapsing the schema takes away every keyword it had, so a subschema
    // that something reaches into would go with them. Where that is so it
    // stays as it is, refusing everything without taking the target away
    for (const auto &entry : schema.as_object()) {
      ONLY_CONTINUE_IF(!frame.has_references_through(
          location.pointer,
          sourcemeta::core::WeakPointer::Token{std::cref(entry.first)}));
    }

    ONLY_CONTINUE_IF(!is_reached_by_name(schema, frame, location));

    this->unsatisfiable_ = unsatisfiable_schema(vocabularies);
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    into_unsatisfiable(schema, this->unsatisfiable_);
  }

private:
  mutable sourcemeta::core::JSON unsatisfiable_{false};
};
