class EmptyItemsToAdditionalItems final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  EmptyItemsToAdditionalItems()
      : SchemaTransformRule{"empty_items_to_additional_items"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    // Only Draft 3 lets the positional form be empty. From Draft 4 on it must
    // carry at least one entry, so there is no such document to canonicalize
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}) &&
        schema.is_object());

    const auto *items{schema.try_at("items")};
    ONLY_CONTINUE_IF(items && items->is_array() && items->empty());

    const auto *rest{schema.try_at("additionalItems")};
    this->carries_schema_ = rest != nullptr && rest->is_object();
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    const auto *rest{schema.try_at("additionalItems")};

    // With no position to speak of, what the keyword beside it says of the
    // rest is what it says of every entry. Draft 3 has no boolean schema, so
    // a refusal of the rest becomes the length it leaves behind, and an
    // acceptance of it leaves nothing to say at all
    if (rest != nullptr && rest->is_boolean()) {
      if (!rest->to_boolean()) {
        schema.assign("maxItems", sourcemeta::core::JSON{0});
      }
    } else if (rest != nullptr) {
      auto inherited{*rest};
      schema.assign("items", std::move(inherited));
    }

    if (rest == nullptr || !schema.at("items").is_object()) {
      schema.erase("items");
    }

    schema.erase("additionalItems");
  }

  // What stood for the rest of the entries now stands for all of them, so a
  // reference that pointed at it follows it to where it sits
  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    if (!this->carries_schema_) {
      return target;
    }

    const auto previous{current.concat("additionalItems")};
    if (!target.starts_with(previous)) {
      return target;
    }

    return target.rebase(previous, current.concat("items"));
  }

private:
  mutable bool carries_schema_{false};
};
