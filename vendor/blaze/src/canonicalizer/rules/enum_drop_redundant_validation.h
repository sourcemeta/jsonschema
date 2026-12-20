
class EnumDropRedundantValidation final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  EnumDropRedundantValidation()
      : SchemaTransformRule{"enum_drop_redundant_validation"} {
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
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION}) &&
        schema.is_object());

    const auto *enum_value{schema.try_at("enum")};
    ONLY_CONTINUE_IF(enum_value && enum_value->is_array());

    // `enum_with_type` takes away a `type` the options already imply, so one
    // that is still here says something they do not, and belongs in a branch
    // of its own rather than beside them
    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type == nullptr || !type_is_implied_by_enum(
                                            *type, *enum_value, vocabularies));

    this->keywords_.clear();
    this->wrap_keywords_.clear();
    this->is_pre_draft4_ = vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER});
    // Where the wrapper keyword is already here, the new branches join what it
    // holds, so it waits until it reads as a conjunction rather than a single
    // schema of its own
    const auto *const wrapper{this->is_pre_draft4_ ? "extends" : "allOf"};
    ONLY_CONTINUE_IF(!schema.defines(wrapper) || schema.at(wrapper).is_array());

    this->has_boolean_bounds_ = vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4});
    this->has_if_group_ =
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR}) &&
        schema.defines("if");
    for (const auto &entry : schema.as_object()) {
      if (entry.first == "enum") {
        continue;
      }

      if (this->has_if_group_ &&
          (entry.first == "then" || entry.first == "else")) {
        continue;
      }

      const auto &metadata{walker(entry.first, vocabularies)};
      // The canonical form keeps most of what only describes an instance
      // beside the values it describes, but these three it keeps on a typed
      // node, so leaving one here leaves it where the form does not admit it.
      // Moving it into a branch of its own says the same thing: the values
      // stand on one side, and on the other what is said about them together
      // with the type it is said of
      const auto belongs_on_a_typed_node{entry.first == "format" ||
                                         entry.first == "contentEncoding" ||
                                         entry.first == "contentMediaType"};

      if (!belongs_on_a_typed_node &&
          (metadata.type == sourcemeta::core::SchemaKeywordType::Unknown ||
           metadata.type == sourcemeta::core::SchemaKeywordType::Annotation ||
           metadata.type == sourcemeta::core::SchemaKeywordType::Other ||
           metadata.type == sourcemeta::core::SchemaKeywordType::Comment ||
           metadata.type ==
               sourcemeta::core::SchemaKeywordType::LocationMembers)) {
        continue;
      }

      // In Draft 3, `required` is a property-presence flag read by the parent
      // object validator, not a value assertion that an `enum` could make
      // redundant
      if (entry.first == "required" &&
          vocabularies.contains_any(
              {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
               SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER})) {
        continue;
      }

      // Before Draft 6, an exclusive bound is a flag on the bound beside it
      // rather than an assertion of its own, so the two go into a branch
      // together and neither reads as saying nothing on its own
      if (this->has_boolean_bounds_ &&
          ((entry.first == "exclusiveMaximum" && schema.defines("maximum")) ||
           (entry.first == "exclusiveMinimum" && schema.defines("minimum")))) {
        continue;
      }

      // Only a keyword that takes a schema says nothing when it is set to one
      // that accepts everything. Where the value is itself what the keyword
      // asserts, as with `const` and `uniqueItems`, the same spelling says
      // something of its own
      const auto takes_schema{metadata.type !=
                              sourcemeta::core::SchemaKeywordType::Assertion};

      // A condition that accepts everything still decides that what sits
      // beside it applies, so the three move into a branch together. Taking
      // the condition alone would leave the other two behind, where they say
      // nothing at all
      const auto holds_group{
          this->has_if_group_ && entry.first == "if" &&
          (schema.defines("then") || schema.defines("else"))};

      if (takes_schema && !holds_group && entry.second.is_boolean() &&
          entry.second.to_boolean()) {
        if (!this->is_referenced(frame, location, schema, entry.first)) {
          this->keywords_.emplace_back(entry.first);
        }
        continue;
      }

      if (takes_schema && !holds_group && entry.second.is_object() &&
          entry.second.empty()) {
        this->keywords_.emplace_back(entry.first);
        continue;
      }

      if (!this->is_referenced(frame, location, schema, entry.first)) {
        this->wrap_keywords_.emplace_back(entry.first);
      }
    }

    ONLY_CONTINUE_IF(!this->keywords_.empty() || !this->wrap_keywords_.empty());
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    for (const auto &keyword : this->keywords_) {
      schema.erase(keyword);
    }

    if (this->wrap_keywords_.empty()) {
      return;
    }

    auto new_allof{sourcemeta::core::JSON::make_array()};
    for (const auto &keyword : this->wrap_keywords_) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign(keyword, schema.at(keyword));
      const auto *const companion{
          this->has_boolean_bounds_ ? exclusive_flag_for(keyword) : nullptr};
      if (companion != nullptr && schema.defines(*companion)) {
        branch.assign(*companion, schema.at(*companion));
      }

      if (keyword == "if" && this->has_if_group_) {
        if (schema.defines("then")) {
          branch.assign("then", schema.at("then"));
        }
        if (schema.defines("else")) {
          branch.assign("else", schema.at("else"));
        }
      }
      new_allof.push_back(std::move(branch));
      schema.erase(keyword);
      if (companion != nullptr && schema.defines(*companion)) {
        schema.erase(*companion);
      }

      if (keyword == "if" && this->has_if_group_) {
        if (schema.defines("then")) {
          schema.erase("then");
        }
        if (schema.defines("else")) {
          schema.erase("else");
        }
      }
    }

    auto enum_branch{sourcemeta::core::JSON::make_object()};
    enum_branch.assign("enum", schema.at("enum"));
    schema.erase("enum");
    new_allof.push_back(std::move(enum_branch));

    const auto *const wrapper_keyword{this->is_pre_draft4_ ? "extends"
                                                           : "allOf"};
    // A conjunction that stays behind holds what a reference points at, so the
    // new branches join it rather than take its place. Joining at the end also
    // leaves the branches already there at the positions they had
    if (schema.defines(wrapper_keyword) &&
        schema.at(wrapper_keyword).is_array()) {
      for (auto &branch : new_allof.as_array()) {
        schema.at(wrapper_keyword).push_back(std::move(branch));
      }
    } else {
      schema.assign(wrapper_keyword, std::move(new_allof));
    }
  }

  // What an `if` holds moves together with what sits in its `then` and its
  // `else`, so a reference into any one of the three answers for all of them
  [[nodiscard]] auto
  is_referenced(const sourcemeta::core::SchemaFrame &frame,
                const sourcemeta::core::SchemaFrame::Location &location,
                const sourcemeta::core::JSON &schema,
                const sourcemeta::core::JSON::String &keyword) const -> bool {
    static const sourcemeta::core::JSON::String THEN{"then"};
    static const sourcemeta::core::JSON::String ELSE{"else"};
    if (frame.has_references_through(
            location.pointer,
            sourcemeta::core::WeakPointer::Token{std::cref(keyword)})) {
      return true;
    }

    if (!this->has_if_group_ || keyword != "if") {
      return false;
    }

    return (schema.defines(THEN) &&
            frame.has_references_through(
                location.pointer,
                sourcemeta::core::WeakPointer::Token{std::cref(THEN)})) ||
           (schema.defines(ELSE) &&
            frame.has_references_through(
                location.pointer,
                sourcemeta::core::WeakPointer::Token{std::cref(ELSE)}));
  }

  [[nodiscard]] static auto
  exclusive_flag_for(const sourcemeta::core::JSON::String &keyword)
      -> const sourcemeta::core::JSON::String * {
    static const sourcemeta::core::JSON::String EXCLUSIVE_MAXIMUM{
        "exclusiveMaximum"};
    static const sourcemeta::core::JSON::String EXCLUSIVE_MINIMUM{
        "exclusiveMinimum"};
    if (keyword == "maximum") {
      return &EXCLUSIVE_MAXIMUM;
    }

    if (keyword == "minimum") {
      return &EXCLUSIVE_MINIMUM;
    }

    return nullptr;
  }

private:
  mutable std::vector<sourcemeta::core::JSON::String> keywords_;
  mutable std::vector<sourcemeta::core::JSON::String> wrap_keywords_;
  mutable bool has_if_group_{false};
  mutable bool has_boolean_bounds_{false};
  mutable bool is_pre_draft4_{false};
};
