class TypeWithApplicatorToAllOf final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  TypeWithApplicatorToAllOf()
      : SchemaTransformRule{"type_with_applicator_to_allof"} {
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
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR}) &&
        schema.is_object());

    const bool has_not{schema.defines("not")};
    const bool has_anyof{schema.defines("anyOf")};
    const bool has_allof{schema.defines("allOf")};
    const bool has_oneof{schema.defines("oneOf")};
    const bool has_if{
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR}) &&
        schema.defines("if")};
    this->has_if_then_else_ = has_if;
    const auto *type_value{schema.try_at("type")};
    const bool has_type{(type_value != nullptr) && type_value->is_string()};
    const bool has_enum{schema.defines("enum")};
    const bool is_modern{
        vocabularies.contains(
            SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE) ||
        vocabularies.contains(
            SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE)};
    const bool has_ref{!is_modern && schema.defines("$ref")};
    this->has_modern_ref_ = is_modern && schema.defines("$ref");
    this->has_dynamic_ref_ =
        vocabularies.contains(
            SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE) &&
        schema.defines("$dynamicRef");
    this->has_recursive_ref_ =
        vocabularies.contains(
            SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE) &&
        schema.defines("$recursiveRef");
    const unsigned int applicator_count{
        (has_not ? 1U : 0U) + (has_anyof ? 1U : 0U) + (has_allof ? 1U : 0U) +
        (has_oneof ? 1U : 0U) + (has_if ? 1U : 0U) +
        (this->has_modern_ref_ ? 1U : 0U) + (this->has_dynamic_ref_ ? 1U : 0U) +
        (this->has_recursive_ref_ ? 1U : 0U)};
    const bool has_structural{has_type || has_enum || has_ref};

    bool modern_ref_needs_wrapping{false};
    this->ref_annotations_only_ = false;
    if (this->has_modern_ref_ || this->has_dynamic_ref_ ||
        this->has_recursive_ref_) {
      this->ref_annotations_only_ = true;
      for (const auto &entry : schema.as_object()) {
        if (entry.first == "$ref" || entry.first == "$dynamicRef" ||
            entry.first == "$recursiveRef") {
          continue;
        }
        const auto keyword_type{walker(entry.first, vocabularies).type};
        if (keyword_type != sourcemeta::core::SchemaKeywordType::Unknown &&
            keyword_type != sourcemeta::core::SchemaKeywordType::Annotation &&
            keyword_type != sourcemeta::core::SchemaKeywordType::Comment) {
          modern_ref_needs_wrapping = true;
          if (keyword_type != sourcemeta::core::SchemaKeywordType::Reference &&
              keyword_type != sourcemeta::core::SchemaKeywordType::Other &&
              keyword_type !=
                  sourcemeta::core::SchemaKeywordType::LocationMembers) {
            this->ref_annotations_only_ = false;
          }
        }
      }
    }

    this->has_unevaluated_ =
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_UNEVALUATED,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR}) &&
        (schema.defines("unevaluatedProperties") ||
         schema.defines("unevaluatedItems"));
    bool has_orphaned_typed_keywords{false};
    if (applicator_count >= 1 && !has_structural) {
      for (const auto &entry : schema.as_object()) {
        // The transform leaves these where they are, so counting one as a
        // keyword in need of a branch of its own asks for a move that never
        // comes, and the condition would still hold once the transform returns
        if (entry.first == "unevaluatedProperties" ||
            entry.first == "unevaluatedItems" ||
            entry.first == "dependencies" ||
            entry.first == "dependentSchemas") {
          continue;
        }
        const auto &metadata{walker(entry.first, vocabularies)};
        if (metadata.instances.any()) {
          has_orphaned_typed_keywords = true;
          break;
        }
      }
    }

    ONLY_CONTINUE_IF(
        (has_structural && applicator_count >= 1) || applicator_count >= 2 ||
        modern_ref_needs_wrapping ||
        (has_orphaned_typed_keywords && !this->ref_annotations_only_));

    this->strategy_ = Strategy::FullRestructure;
    frame.for_each_reference_from(
        location.pointer,
        [&](const sourcemeta::core::SchemaReferenceType,
            const sourcemeta::core::WeakPointer &source_pointer,
            const sourcemeta::core::SchemaFrame::Reference &reference) -> void {
          const auto relative{source_pointer.resolve_from(location.pointer)};
          if (relative.empty() || !relative.at(0).is_property()) {
            return;
          }

          const auto &first_keyword{relative.at(0).to_property()};
          const auto bit{applicator_bit(first_keyword)};
          if (bit == 0) {
            return;
          }

          const auto destination{frame.traverse(reference.destination)};
          if (destination.has_value()) {
            const auto &dest_pointer{destination->get().pointer};
            if (!dest_pointer.starts_with(location.pointer)) {
              return;
            }

            const auto relative_dest{
                dest_pointer.resolve_from(location.pointer)};
            if (!relative_dest.empty() && relative_dest.at(0).is_property() &&
                (relative_dest.at(0).to_property() == "definitions" ||
                 relative_dest.at(0).to_property() == "$defs" ||
                 relative_dest.at(0).to_property() == "dependencies" ||
                 relative_dest.at(0).to_property() == "dependentSchemas")) {
              return;
            }
          }

          this->strategy_ = Strategy::SafeExtract;
        });

    if (this->strategy_ == Strategy::SafeExtract && !has_structural) {
      if (!has_allof) {
        this->strategy_ = Strategy::FullRestructure;
        return true;
      }

      // Merging only collapses the sibling applicators into the `allOf` that
      // is already there, and the condition has to come out false as soon as
      // the transform returns. So merging is the right move only when those
      // siblings are the whole reason we are here: typed keywords with no
      // `type` to sit under, and references that need a branch of their own,
      // all survive a merge and have to go through the extraction path instead
      const bool mergeable_siblings{std::ranges::any_of(
          APPLICATORS_WITHOUT_ALLOF, [&schema](const auto *applicator) -> bool {
            return schema.defines(applicator);
          })};
      if (!mergeable_siblings || has_orphaned_typed_keywords ||
          modern_ref_needs_wrapping || this->has_modern_ref_ ||
          this->has_dynamic_ref_ || this->has_recursive_ref_) {
        return true;
      }

      const auto all_refs_fixed{!frame.any_reference_from(
          location.pointer,
          [&](const sourcemeta::core::SchemaReferenceType,
              const sourcemeta::core::WeakPointer &source_pointer,
              const sourcemeta::core::SchemaFrame::Reference &reference)
              -> bool {
            const auto relative_src{
                source_pointer.resolve_from(location.pointer)};
            if (relative_src.empty() || !relative_src.at(0).is_property()) {
              return false;
            }

            const auto &src_keyword{relative_src.at(0).to_property()};
            if (src_keyword != "not" && src_keyword != "anyOf" &&
                src_keyword != "oneOf" &&
                !(this->has_if_then_else_ &&
                  (src_keyword == "if" || src_keyword == "then" ||
                   src_keyword == "else"))) {
              return false;
            }

            const auto destination{frame.traverse(reference.destination)};
            if (!destination.has_value()) {
              return true;
            }

            const auto relative_dest{
                destination->get().pointer.resolve_from(location.pointer)};
            return relative_dest.empty() ||
                   !relative_dest.at(0).is_property() ||
                   relative_dest.at(0).to_property() != "allOf";
          })};

      if (all_refs_fixed) {
        this->strategy_ = Strategy::MergeIntoAllOf;
      } else {
        return false;
      }
    }

    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    this->typed_keywords_.clear();
    this->moved_applicator_indices_.fill(NOT_MOVED);

    if (this->strategy_ == Strategy::MergeIntoAllOf) {
      this->merge_applicators_into_allof(schema);
      return;
    }

    auto typed_branch{sourcemeta::core::JSON::make_object()};
    for (const auto &entry : schema.as_object()) {
      if (entry.first == "not" || entry.first == "anyOf" ||
          entry.first == "allOf" || entry.first == "oneOf" ||
          entry.first == "$schema" || entry.first == "id" ||
          entry.first == "$id" || entry.first == "definitions" ||
          entry.first == "$defs" || entry.first == "$anchor" ||
          entry.first == "$dynamicAnchor" ||
          entry.first == "$recursiveAnchor" || entry.first == "$vocabulary" ||
          entry.first == "dependencies" || entry.first == "dependentSchemas" ||
          (this->has_if_then_else_ &&
           (entry.first == "if" || entry.first == "then" ||
            entry.first == "else")) ||
          (this->has_modern_ref_ && entry.first == "$ref") ||
          (this->has_dynamic_ref_ && entry.first == "$dynamicRef") ||
          (this->has_recursive_ref_ && entry.first == "$recursiveRef") ||
          (this->has_unevaluated_ && (entry.first == "unevaluatedProperties" ||
                                      entry.first == "unevaluatedItems"))) {
        continue;
      }
      typed_branch.assign(entry.first, entry.second);
      this->typed_keywords_.emplace_back(entry.first);
    }

    for (const auto &key : this->typed_keywords_) {
      schema.erase(key);
    }

    if (this->strategy_ == Strategy::SafeExtract) {
      this->extract_typed_branch(schema, typed_branch);
      return;
    }

    auto new_allof{sourcemeta::core::JSON::make_array()};
    this->applicator_indices_ = 0;

    if (this->has_modern_ref_ && schema.defines("$ref")) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("$ref", schema.at("$ref"));
      if (this->ref_annotations_only_ && !this->typed_keywords_.empty()) {
        for (const auto &entry : typed_branch.as_object()) {
          branch.assign(entry.first, entry.second);
        }
        this->typed_keywords_.clear();
      }
      new_allof.push_back(std::move(branch));
    }
    if (this->has_dynamic_ref_ && schema.defines("$dynamicRef")) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("$dynamicRef", schema.at("$dynamicRef"));
      if (this->ref_annotations_only_ && !this->typed_keywords_.empty()) {
        for (const auto &entry : typed_branch.as_object()) {
          branch.assign(entry.first, entry.second);
        }
        this->typed_keywords_.clear();
      }
      new_allof.push_back(std::move(branch));
    }
    if (this->has_recursive_ref_ && schema.defines("$recursiveRef")) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("$recursiveRef", schema.at("$recursiveRef"));
      if (this->ref_annotations_only_ && !this->typed_keywords_.empty()) {
        for (const auto &entry : typed_branch.as_object()) {
          branch.assign(entry.first, entry.second);
        }
        this->typed_keywords_.clear();
      }
      new_allof.push_back(std::move(branch));
    }

    for (const auto &applicator : APPLICATORS) {
      if (!schema.defines(applicator)) {
        continue;
      }
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign(applicator, schema.at(applicator));
      if (std::string_view{applicator} == "if" && this->has_if_then_else_) {
        if (schema.defines("then")) {
          branch.assign("then", schema.at("then"));
        }
        if (schema.defines("else")) {
          branch.assign("else", schema.at("else"));
        }
      }
      new_allof.push_back(std::move(branch));
      this->applicator_indices_ |= applicator_bit(applicator);
    }

    if (!this->typed_keywords_.empty()) {
      new_allof.push_back(std::move(typed_branch));
    }

    auto new_schema{sourcemeta::core::JSON::make_object()};
    if (schema.defines("$schema")) {
      new_schema.assign("$schema", schema.at("$schema"));
    }
    if (schema.defines("id")) {
      new_schema.assign("id", schema.at("id"));
    }
    if (schema.defines("$id")) {
      new_schema.assign("$id", schema.at("$id"));
    }
    if (schema.defines("definitions")) {
      new_schema.assign("definitions", schema.at("definitions"));
    }
    if (schema.defines("$defs")) {
      new_schema.assign("$defs", schema.at("$defs"));
    }
    if (schema.defines("$anchor")) {
      new_schema.assign("$anchor", schema.at("$anchor"));
    }
    if (schema.defines("$dynamicAnchor")) {
      new_schema.assign("$dynamicAnchor", schema.at("$dynamicAnchor"));
    }
    if (schema.defines("$recursiveAnchor")) {
      new_schema.assign("$recursiveAnchor", schema.at("$recursiveAnchor"));
    }
    if (schema.defines("$vocabulary")) {
      new_schema.assign("$vocabulary", schema.at("$vocabulary"));
    }
    if (schema.defines("dependencies")) {
      new_schema.assign("dependencies", schema.at("dependencies"));
    }
    if (schema.defines("dependentSchemas")) {
      new_schema.assign("dependentSchemas", schema.at("dependentSchemas"));
    }
    if (this->has_unevaluated_) {
      if (schema.defines("unevaluatedProperties")) {
        new_schema.assign("unevaluatedProperties",
                          schema.at("unevaluatedProperties"));
      }
      if (schema.defines("unevaluatedItems")) {
        new_schema.assign("unevaluatedItems", schema.at("unevaluatedItems"));
      }
    }
    new_schema.assign("allOf", std::move(new_allof));
    schema.into(std::move(new_schema));
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    const auto relative{target.resolve_from(current)};
    if (relative.empty() || !relative.at(0).is_property()) {
      return target;
    }

    const auto &keyword{relative.at(0).to_property()};
    static const sourcemeta::core::JSON::String ALLOF_KEYWORD{"allOf"};

    for (const auto &typed_kw : this->typed_keywords_) {
      if (typed_kw == keyword) {
        const sourcemeta::core::Pointer old_prefix{current.concat(keyword)};
        if (this->strategy_ == Strategy::SafeExtract) {
          const sourcemeta::core::Pointer new_prefix{current.concat(
              {ALLOF_KEYWORD, this->typed_branch_index_, keyword})};
          return target.rebase(old_prefix, new_prefix);
        }
        const std::size_t typed_index{
            (this->has_modern_ref_ ? 1U : 0U) +
            (this->has_dynamic_ref_ ? 1U : 0U) +
            (this->has_recursive_ref_ ? 1U : 0U) +
            static_cast<std::size_t>(std::popcount(this->applicator_indices_))};
        const sourcemeta::core::Pointer new_prefix{
            current.concat({ALLOF_KEYWORD, typed_index, keyword})};
        return target.rebase(old_prefix, new_prefix);
      }
    }

    if (this->strategy_ != Strategy::FullRestructure) {
      for (std::size_t slot{0}; slot < APPLICATORS_WITHOUT_ALLOF.size();
           slot++) {
        if (this->moved_applicator_indices_.at(slot) == NOT_MOVED) {
          continue;
        }

        const std::string_view applicator{APPLICATORS_WITHOUT_ALLOF.at(slot)};
        if (keyword == applicator ||
            (this->has_if_then_else_ && applicator == "if" &&
             (keyword == "then" || keyword == "else"))) {
          const sourcemeta::core::Pointer old_prefix{current.concat(keyword)};
          const sourcemeta::core::Pointer new_prefix{current.concat(
              {ALLOF_KEYWORD, this->moved_applicator_indices_.at(slot),
               keyword})};
          return target.rebase(old_prefix, new_prefix);
        }
      }
    }

    if (this->strategy_ == Strategy::FullRestructure) {
      std::size_t index{0};
      if (this->has_modern_ref_) {
        index++;
      }
      if (this->has_dynamic_ref_) {
        index++;
      }
      if (this->has_recursive_ref_) {
        index++;
      }

      for (const auto &applicator : APPLICATORS) {
        if (keyword == applicator ||
            (this->has_if_then_else_ && std::string_view{applicator} == "if" &&
             (keyword == "then" || keyword == "else"))) {
          const sourcemeta::core::Pointer old_prefix{current.concat(keyword)};
          const sourcemeta::core::Pointer new_prefix{
              current.concat({ALLOF_KEYWORD, index, keyword})};
          return target.rebase(old_prefix, new_prefix);
        }
        if ((this->applicator_indices_ & applicator_bit(applicator)) != 0) {
          index++;
        }
      }
    }

    return target;
  }

private:
  // The typed keywords move into a branch of their own, which leaves every
  // applicator beside it judging the value without a type narrowing what
  // they see
  auto extract_typed_branch(sourcemeta::core::JSON &schema,
                            sourcemeta::core::JSON &typed_branch) const
      -> void {
    if (schema.defines("allOf") && schema.at("allOf").is_array()) {
      this->typed_branch_index_ = schema.at("allOf").size();
      schema.at("allOf").push_back(std::move(typed_branch));
    } else {
      this->typed_branch_index_ = 0;
      auto new_allof{sourcemeta::core::JSON::make_array()};
      new_allof.push_back(std::move(typed_branch));
      schema.assign("allOf", std::move(new_allof));
    }

    if (this->has_modern_ref_ && schema.defines("$ref")) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("$ref", schema.at("$ref"));
      schema.at("allOf").push_back(std::move(branch));
      schema.erase("$ref");
    }
    if (this->has_dynamic_ref_ && schema.defines("$dynamicRef")) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("$dynamicRef", schema.at("$dynamicRef"));
      schema.at("allOf").push_back(std::move(branch));
      schema.erase("$dynamicRef");
    }
    if (this->has_recursive_ref_ && schema.defines("$recursiveRef")) {
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign("$recursiveRef", schema.at("$recursiveRef"));
      schema.at("allOf").push_back(std::move(branch));
      schema.erase("$recursiveRef");
    }

    for (std::size_t slot{0}; slot < APPLICATORS_WITHOUT_ALLOF.size(); slot++) {
      const auto *applicator{APPLICATORS_WITHOUT_ALLOF.at(slot)};
      if (!schema.defines(applicator)) {
        continue;
      }
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign(applicator, schema.at(applicator));
      if (std::string_view{applicator} == "if" && this->has_if_then_else_) {
        if (schema.defines("then")) {
          branch.assign("then", schema.at("then"));
        }
        if (schema.defines("else")) {
          branch.assign("else", schema.at("else"));
        }
      }
      this->moved_applicator_indices_.at(slot) = schema.at("allOf").size();
      schema.at("allOf").push_back(std::move(branch));
      schema.erase(applicator);
      if (std::string_view{applicator} == "if" && this->has_if_then_else_) {
        if (schema.defines("then")) {
          schema.erase("then");
        }
        if (schema.defines("else")) {
          schema.erase("else");
        }
      }
    }
  }

  // Every applicator beside `allOf` becomes a branch of it, so that what
  // follows only has one shape to think about. An `if` carries its own
  // `then` and `else` across with it
  auto merge_applicators_into_allof(sourcemeta::core::JSON &schema) const
      -> void {
    for (std::size_t slot{0}; slot < APPLICATORS_WITHOUT_ALLOF.size(); slot++) {
      const auto *applicator{APPLICATORS_WITHOUT_ALLOF.at(slot)};
      if (!schema.defines(applicator)) {
        continue;
      }
      auto branch{sourcemeta::core::JSON::make_object()};
      branch.assign(applicator, schema.at(applicator));
      if (std::string_view{applicator} == "if" && this->has_if_then_else_) {
        if (schema.defines("then")) {
          branch.assign("then", schema.at("then"));
        }
        if (schema.defines("else")) {
          branch.assign("else", schema.at("else"));
        }
      }
      this->moved_applicator_indices_.at(slot) = schema.at("allOf").size();
      schema.at("allOf").push_back(std::move(branch));
      schema.erase(applicator);
    }
    if (this->has_if_then_else_) {
      if (schema.defines("then")) {
        schema.erase("then");
      }
      if (schema.defines("else")) {
        schema.erase("else");
      }
    }
  }

  static constexpr std::array<const char *, 5> APPLICATORS{
      {"not", "anyOf", "allOf", "oneOf", "if"}};
  static constexpr std::array<const char *, 4> APPLICATORS_WITHOUT_ALLOF{
      {"not", "anyOf", "oneOf", "if"}};
  static constexpr auto NOT_MOVED{std::numeric_limits<std::size_t>::max()};

  static constexpr auto applicator_bit(std::string_view keyword)
      -> std::uint8_t {
    if (keyword == "not") {
      return 1;
    }
    if (keyword == "anyOf") {
      return 2;
    }
    if (keyword == "allOf") {
      return 4;
    }
    if (keyword == "oneOf") {
      return 8;
    }
    if (keyword == "if" || keyword == "then" || keyword == "else") {
      return 16;
    }
    return 0;
  }

  enum class Strategy : std::uint8_t {
    FullRestructure,
    SafeExtract,
    MergeIntoAllOf
  };
  mutable Strategy strategy_{Strategy::FullRestructure};
  mutable bool has_if_then_else_{false};
  mutable bool has_modern_ref_{false};
  mutable bool has_dynamic_ref_{false};
  mutable bool has_recursive_ref_{false};
  mutable bool has_unevaluated_{false};
  mutable bool ref_annotations_only_{false};
  mutable std::vector<std::string> typed_keywords_;
  mutable std::uint8_t applicator_indices_{0};
  mutable std::size_t typed_branch_index_{0};
  mutable std::array<std::size_t, APPLICATORS_WITHOUT_ALLOF.size()>
      moved_applicator_indices_{};
};
