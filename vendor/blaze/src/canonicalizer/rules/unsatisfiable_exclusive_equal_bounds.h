class UnsatisfiableExclusiveEqualBounds final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  UnsatisfiableExclusiveEqualBounds()
      : SchemaTransformRule{"unsatisfiable_exclusive_equal_bounds"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    ONLY_CONTINUE_IF(vocabularies.contains_any(
                         {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
                          SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
                          SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
                     schema.is_object());

    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(
        type && type->is_string() &&
        (type->to_string() == "number" || type->to_string() == "integer"));
    const auto *minimum{schema.try_at("minimum")};
    ONLY_CONTINUE_IF(minimum && minimum->is_number());
    const auto *maximum{schema.try_at("maximum")};
    ONLY_CONTINUE_IF(maximum && maximum->is_number() && *minimum == *maximum);

    const auto *exclusive_minimum{schema.try_at("exclusiveMinimum")};
    const bool exclusive_min{(exclusive_minimum != nullptr) &&
                             exclusive_minimum->is_boolean() &&
                             exclusive_minimum->to_boolean()};
    const auto *exclusive_maximum{schema.try_at("exclusiveMaximum")};
    const bool exclusive_max{(exclusive_maximum != nullptr) &&
                             exclusive_maximum->is_boolean() &&
                             exclusive_maximum->to_boolean()};
    ONLY_CONTINUE_IF(exclusive_min || exclusive_max);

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
