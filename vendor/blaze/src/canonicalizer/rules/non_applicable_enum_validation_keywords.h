class NonApplicableEnumValidationKeywords final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  NonApplicableEnumValidationKeywords()
      : SchemaTransformRule{"non_applicable_enum_validation_keywords"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &walker,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}) &&
        schema.is_object() && !schema.defines("type"));

    const auto *enum_value{schema.try_at("enum")};
    ONLY_CONTINUE_IF(enum_value && enum_value->is_array());

    sourcemeta::core::JSON::TypeSet enum_types;
    for (const auto &value : enum_value->as_array()) {
      enum_types.set(std::to_underlying(value.type()));
    }

    ONLY_CONTINUE_IF(enum_types.any());

    const bool is_draft3{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER})};

    std::vector<sourcemeta::core::Pointer> positions;
    for (const auto &entry : schema.as_object()) {
      const auto &metadata = walker(entry.first, vocabularies);

      // If instances is empty (none set), the keyword applies to all types
      if (metadata.instances.none()) {
        continue;
      }

      if (is_draft3 && entry.first == "required" && entry.second.is_boolean()) {
        continue;
      }

      // Check if there's any overlap between keyword's applicable types and
      // enum types
      if ((metadata.instances & enum_types).none()) {
        // Skip keywords that have references pointing to them
        if (frame.has_references_through(
                location.pointer,
                sourcemeta::core::WeakPointer::Token{std::cref(entry.first)})) {
          continue;
        }

        positions.push_back(sourcemeta::core::Pointer{entry.first});
      }
    }

    ONLY_CONTINUE_IF(!positions.empty());

    this->locations_ = std::move(positions);
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    for (const auto &location : this->locations_) {
      schema.erase(location.at(0).to_property());
    }
  }

private:
  mutable std::vector<sourcemeta::core::Pointer> locations_;
};
