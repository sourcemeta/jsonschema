class TypeArrayToAnyOf final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  TypeArrayToAnyOf() : SchemaTransformRule{"type_array_to_any_of"} {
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
        ((vocabularies.contains(
              SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION) &&
          vocabularies.contains(
              SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR)) ||
         (vocabularies.contains(
              SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION) &&
          vocabularies.contains(
              SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR)) ||
         vocabularies.contains_any(
             {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
              SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
              SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4})) &&
        schema.is_object());

    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type && type->is_array());

    this->keyword_instances_.clear();

    for (const auto &entry : schema.as_object()) {
      if (entry.first == "type") {
        continue;
      }

      const auto &metadata{walker(entry.first, vocabularies)};
      if (metadata.instances.any() &&
          !(vocabularies.contains_any(
                {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_UNEVALUATED,
                 SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR}) &&
            (entry.first == "unevaluatedProperties" ||
             entry.first == "unevaluatedItems"))) {
        // A keyword that none of the types answers for is taken away rather
        // than copied into a branch, so one that something reaches into stays
        // where it is, saying nothing about the types that are left
        if (!answers_for_any(*type, metadata.instances) &&
            frame.has_references_through(
                location.pointer,
                sourcemeta::core::WeakPointer::Token{std::cref(entry.first)})) {
          continue;
        }

        this->keyword_instances_.emplace_back(entry.first, metadata.instances);
      }
    }

    return true;
  }

  [[nodiscard]] static auto
  answers_for_any(const sourcemeta::core::JSON &type,
                  const sourcemeta::core::JSON::TypeSet &instances) -> bool {
    for (const auto &entry : type.as_array()) {
      if ((instances & parse_schema_type(entry)).any()) {
        return true;
      }
    }

    return false;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    this->keyword_branch_index_.clear();
    auto disjunctors{sourcemeta::core::JSON::make_array()};
    std::size_t branch_index{0};
    bool carried_format_assertion{false};
    for (const auto &type : schema.at("type").as_array()) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("type", type);
      const auto current_type_set{parse_schema_type(type)};
      for (const auto &[keyword, instances] : this->keyword_instances_) {
        if ((instances & current_type_set).any()) {
          branch.assign(keyword, schema.at(keyword));
          if (!this->keyword_branch_index_.contains(keyword)) {
            this->keyword_branch_index_[keyword] = branch_index;
          }
        }
      }

      carried_format_assertion =
          move_format_assertion(schema, branch) || carried_format_assertion;
      disjunctors.push_back(std::move(branch));
      branch_index++;
    }

    for (const auto &[keyword, instances] : this->keyword_instances_) {
      schema.erase(keyword);
    }

    if (carried_format_assertion) {
      schema.erase("x-format-assertion");
    }

    static const std::string ANYOF_KEYWORD{"anyOf"};
    static const std::string ALLOF_KEYWORD{"allOf"};
    if (schema.defines("anyOf")) {
      auto first_branch{sourcemeta::core::JSON::make_object()};
      first_branch.assign("anyOf", schema.at("anyOf"));
      auto second_branch{sourcemeta::core::JSON::make_object()};
      second_branch.assign("anyOf", std::move(disjunctors));
      schema.erase("anyOf");

      if (schema.defines("allOf")) {
        const auto allof_index{schema.at("allOf").size() + 1};
        schema.at("allOf").push_back(std::move(first_branch));
        schema.at("allOf").push_back(std::move(second_branch));
        schema.erase("type");
        this->disjunctors_prefix_ = {ALLOF_KEYWORD, allof_index, ANYOF_KEYWORD};
        this->moved_anyof_prefix_ = {ALLOF_KEYWORD, allof_index - 1,
                                     ANYOF_KEYWORD};
      } else {
        auto allof_wrapper{sourcemeta::core::JSON::make_array()};
        allof_wrapper.push_back(std::move(first_branch));
        allof_wrapper.push_back(std::move(second_branch));
        schema.at("type").into(std::move(allof_wrapper));
        schema.rename("type", "allOf");
        this->disjunctors_prefix_ = {ALLOF_KEYWORD, 1, ANYOF_KEYWORD};
        this->moved_anyof_prefix_ = {ALLOF_KEYWORD, 0, ANYOF_KEYWORD};
      }
    } else {
      schema.at("type").into(std::move(disjunctors));
      schema.rename("type", "anyOf");
      this->disjunctors_prefix_ = {ANYOF_KEYWORD};
      this->moved_anyof_prefix_ = sourcemeta::core::Pointer{};
    }
  }

  [[nodiscard]] auto rereference(const std::string_view reference,
                                 const sourcemeta::core::Pointer &origin,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    static const sourcemeta::core::JSON::String ANYOF_KEYWORD{"anyOf"};
    const auto relative{target.resolve_from(current)};
    if (relative.empty() || !relative.at(0).is_property()) {
      return target;
    }

    const auto &keyword{relative.at(0).to_property()};
    // A disjunction the node already had becomes a branch of its own, which
    // leaves anything that reached into it reaching into that branch instead
    if (keyword == ANYOF_KEYWORD && !this->moved_anyof_prefix_.empty()) {
      return target.rebase(current.concat(ANYOF_KEYWORD),
                           current.concat(this->moved_anyof_prefix_));
    }

    const auto match{this->keyword_branch_index_.find(keyword)};
    if (match == this->keyword_branch_index_.end()) {
      return SchemaTransformRule::rereference(reference, origin, target,
                                              current);
    }

    const sourcemeta::core::Pointer old_prefix{current.concat(keyword)};
    const sourcemeta::core::Pointer new_prefix{
        current.concat(this->disjunctors_prefix_)
            .concat(sourcemeta::core::Pointer{match->second, keyword})};
    return target.rebase(old_prefix, new_prefix);
  }

private:
  mutable std::vector<std::pair<std::string, sourcemeta::core::JSON::TypeSet>>
      keyword_instances_;
  mutable std::unordered_map<std::string, std::size_t> keyword_branch_index_;
  mutable sourcemeta::core::Pointer disjunctors_prefix_;
  mutable sourcemeta::core::Pointer moved_anyof_prefix_;
};
