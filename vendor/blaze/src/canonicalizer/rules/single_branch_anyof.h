class SingleBranchAnyOf final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  SingleBranchAnyOf() : SchemaTransformRule{"single_branch_anyof"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"anyOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
        schema.is_object());

    const auto *any_of{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(any_of && any_of->is_array() && any_of->size() == 1);
    const auto &branch{any_of->at(0)};
    ONLY_CONTINUE_IF(branch.is_object() || branch.is_boolean());
    // A reference that lands on the only branch is answered by the graph form,
    // which gives every subschema an entry of its own, so merging the branch
    // away costs that reference nothing. Where there is no graph form the
    // branch has to stay where it is for a reference to go on naming it
    if (vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR})) {
      ONLY_CONTINUE_IF(!frame.has_references_through(
          location.pointer,
          sourcemeta::core::WeakPointer::Token{std::cref(KEYWORD)}));
    }
    this->has_unevaluated_ =
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_UNEVALUATED,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR}) &&
        (schema.defines("unevaluatedProperties") ||
         schema.defines("unevaluatedItems"));
    // A reference overrides whatever sits beside it, so the only branch cannot
    // take the place of a node that says anything else. Where the keyword is
    // renamed rather than merged away, the branch stays a branch and keeps
    // saying what it says
    if (!this->has_unevaluated_ && branch.is_object()) {
      ONLY_CONTINUE_IF(!branch.defines("$ref") &&
                       !branch.defines("$dynamicRef") &&
                       !branch.defines("$recursiveRef"));
      // Merging the branch in writes over the keyword that holds it, taking
      // away what the branch says with that keyword along with the branch
      // itself. The rule reaches the inner one where it sits, and answers for
      // this one once there is nothing left to collide
      ONLY_CONTINUE_IF(!branch.defines(KEYWORD));
    }

    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    if (this->has_unevaluated_) {
      schema.rename("anyOf", "allOf");
      return;
    }

    auto &branch{schema.at("anyOf").at(0)};
    if (branch.is_boolean()) {
      if (branch.to_boolean()) {
        schema.erase("anyOf");
      } else {
        schema.into(sourcemeta::core::JSON{false});
      }
      return;
    }

    schema.merge(branch.as_object());
    schema.erase("anyOf");
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    static const sourcemeta::core::JSON::String KEYWORD{"anyOf"};
    if (this->has_unevaluated_) {
      const auto old_prefix{current.concat(KEYWORD)};
      const sourcemeta::core::Pointer new_prefix{current.concat("allOf")};
      return target.rebase(old_prefix, new_prefix);
    }
    const auto prefix{current.concat(sourcemeta::core::Pointer{KEYWORD, 0})};
    if (!target.starts_with(prefix)) {
      return target;
    }
    const auto relative{target.resolve_from(prefix)};
    if (relative.empty()) {
      return current;
    }
    const sourcemeta::core::Pointer new_prefix{
        current.concat({relative.at(0)})};
    return target.rebase(prefix.concat({relative.at(0)}), new_prefix);
  }

private:
  mutable bool has_unevaluated_{false};
};
