class SingleBranchOneOf final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  SingleBranchOneOf() : SchemaTransformRule{"single_branch_oneof"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"oneOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
        schema.is_object());

    const auto *one_of{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(one_of && one_of->is_array() && one_of->size() == 1);
    const auto &branch{one_of->at(0)};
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
    this->conjunction_ =
        (schema.defines("allOf") && schema.at("allOf").is_array())
            ? std::optional<std::size_t>{schema.at("allOf").size()}
            : std::nullopt;
    // A reference overrides whatever sits beside it, so the only branch cannot
    // take the place of a node that says anything else. Where the keyword is
    // renamed rather than merged away, the branch stays a branch and keeps
    // saying what it says
    if (!this->has_unevaluated_ && branch.is_object()) {
      ONLY_CONTINUE_IF(!branch.defines("$ref") &&
                       !branch.defines("$dynamicRef") &&
                       !branch.defines("$recursiveRef"));
    }

    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    auto &branch{schema.at("oneOf").at(0)};

    // Where the keyword decides what counts as evaluated, taking it away says
    // something the choice never said, so the branch stays a branch
    if (!this->has_unevaluated_ && branch.is_boolean()) {
      if (branch.to_boolean()) {
        schema.erase("oneOf");
      } else {
        schema.into(sourcemeta::core::JSON{false});
      }
      return;
    }

    // A choice between one option is whatever that option says. Saying so as a
    // conjunction leaves the branch whole for the rules that answer for
    // conjunctions, where taking it apart here would drop whatever the branch
    // says with the very keyword that holds it
    if (this->conjunction_.has_value()) {
      auto contents{std::move(branch)};
      schema.erase("oneOf");
      schema.at("allOf").push_back(std::move(contents));
      return;
    }

    schema.rename("oneOf", "allOf");
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    static const sourcemeta::core::JSON::String KEYWORD{"oneOf"};
    const auto prefix{current.concat(sourcemeta::core::Pointer{KEYWORD, 0})};
    if (!target.starts_with(prefix)) {
      return target;
    }

    // The branch is the last one of the conjunction it joined, and the only
    // one of the conjunction it became
    const sourcemeta::core::Pointer new_prefix{current.concat(
        {sourcemeta::core::Pointer::Token{"allOf"},
         sourcemeta::core::Pointer::Token{this->conjunction_.value_or(0)}})};
    return target.rebase(prefix, new_prefix);
  }

private:
  mutable bool has_unevaluated_{false};
  mutable std::optional<std::size_t> conjunction_;
};
