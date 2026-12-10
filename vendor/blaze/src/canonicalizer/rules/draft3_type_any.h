class Draft3TypeAny final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  Draft3TypeAny() : SchemaTransformRule{"draft3_type_any"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}) &&
        schema.is_object());

    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type);

    if (type->is_string()) {
      return type->to_string() == "any";
    }

    if (type->is_array()) {
      for (const auto &element : type->as_array()) {
        if (element.is_string() && element.to_string() == "any") {
          return true;
        }
        if (element.is_object()) {
          if (element.empty()) {
            return true;
          }
          if (element.size() == 1) {
            const auto *element_type{element.try_at("type")};
            if ((element_type != nullptr) && element_type->is_string() &&
                element_type->to_string() == "any") {
              return true;
            }
          }
        }
      }
    }

    return false;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    schema.erase("type");
  }
};
