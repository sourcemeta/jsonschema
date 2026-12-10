class DoubleNegationElimination final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  DoubleNegationElimination()
      : SchemaTransformRule{"double_negation_elimination"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"not"};
    static const sourcemeta::core::JSON::String DIALECT{"$schema"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
        schema.is_object());

    const auto *outer_not{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(outer_not && outer_not->is_object());

    // Where canonicalisation arrives at the schema no instance satisfies, it
    // writes the negation of the schema every instance satisfies in place of
    // what the subschema said, and keeps the dialect that subschema named. A
    // dialect the operand already reads in says nothing about an instance, so
    // an operand carrying one asserts no more than its negation, and the
    // rewrite below drops it along with the negation it sat beside
    const auto *operand_dialect{outer_not->try_at(DIALECT)};
    ONLY_CONTINUE_IF(outer_not->size() == 1 ||
                     (outer_not->size() == 2 && operand_dialect != nullptr &&
                      operand_dialect->is_string() &&
                      operand_dialect->to_string() == location.dialect));
    const auto *inner_not{outer_not->try_at(KEYWORD)};
    ONLY_CONTINUE_IF(inner_not &&
                     !(inner_not->is_boolean() && !inner_not->to_boolean()));
    ONLY_CONTINUE_IF(
        !(vocabularies.contains_any(
              {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_UNEVALUATED,
               SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR}) &&
          (schema.defines("unevaluatedProperties") ||
           schema.defines("unevaluatedItems"))));
    ONLY_CONTINUE_IF(!frame.has_references_through(
        location.pointer,
        sourcemeta::core::WeakPointer::Token{std::cref(KEYWORD)}));

    // What the operand asserts is merged into what holds it, which says the
    // two together only where they name different keywords. Where they name
    // the same one, merging would let the operand override what the parent
    // asked rather than ask for both, so the negation stays as it is
    const auto &innermost{peel(*inner_not)};
    ONLY_CONTINUE_IF(!innermost.is_object() ||
                     std::ranges::none_of(innermost.as_object(),
                                          [&schema](const auto &entry) -> bool {
                                            return entry.first != KEYWORD &&
                                                   schema.defines(entry.first);
                                          }));
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    auto inner{peel(schema.at("not").at("not"))};
    schema.erase("not");

    if (inner.is_object()) {
      schema.merge(inner.as_object());
    }
  }

  // What a chain of double negations asserts is what sits at the end of it,
  // as each pair cancels the one before. A negation of the schema no instance
  // satisfies is not one of those pairs, as it says that every instance does
  [[nodiscard]] static auto peel(const sourcemeta::core::JSON &operand)
      -> const sourcemeta::core::JSON & {
    const auto *current{&operand};
    while (current->is_object() && current->size() == 1 &&
           current->defines("not") && current->at("not").is_object() &&
           current->at("not").size() == 1 &&
           current->at("not").defines("not") &&
           !(current->at("not").at("not").is_boolean() &&
             !current->at("not").at("not").to_boolean())) {
      current = &current->at("not").at("not");
    }

    return *current;
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    auto old_prefix{current.concat(sourcemeta::core::Pointer{"not", "not"})};
    while (target.starts_with(
        old_prefix.concat(sourcemeta::core::Pointer{"not", "not"}))) {
      old_prefix = old_prefix.concat(sourcemeta::core::Pointer{"not", "not"});
    }
    if (!target.starts_with(old_prefix)) {
      return target;
    }
    return target.rebase(old_prefix, current);
  }
};
