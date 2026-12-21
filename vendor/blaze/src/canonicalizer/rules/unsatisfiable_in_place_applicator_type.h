class UnsatisfiableInPlaceApplicatorType final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  UnsatisfiableInPlaceApplicatorType()
      : SchemaTransformRule{"unsatisfiable_in_place_applicator_type"} {
  }

  // Taking a branch away renumbers the ones that follow it, and taking a
  // keyword away takes whatever reaches through it, so a keyword that
  // something reaches into stays as it is. Walking the frame is linear on the
  // whole document, so ask once per keyword, and only once one is about to go
  [[nodiscard]] static auto
  is_reached_into(const sourcemeta::core::SchemaFrame &frame,
                  const sourcemeta::core::SchemaFrame::Location &location,
                  const sourcemeta::core::JSON::String &keyword) -> bool {
    return frame.has_references_through(
        location.pointer,
        sourcemeta::core::WeakPointer::Token{std::cref(keyword)});
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &walker,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    ONLY_CONTINUE_IF(schema.is_object() && schema.defines("type"));
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}));
    ONLY_CONTINUE_IF(is_known_type_form(schema.at("type"), vocabularies));
    const auto parent_types{parse_schema_type(schema.at("type"))};
    ONLY_CONTINUE_IF(parent_types.any());

    std::vector<sourcemeta::core::Pointer> locations;

    for (const auto &entry : schema.as_object()) {
      const auto &keyword{entry.first};
      const auto &keyword_type{walker(keyword, vocabularies).type};

      if (keyword_type == SchemaKeywordType::ApplicatorElementsInPlace ||
          keyword_type == SchemaKeywordType::ApplicatorElementsInPlaceSome) {
        if (!entry.second.is_array()) {
          continue;
        }

        const auto &branches{entry.second};
        const auto before{locations.size()};
        for (std::size_t index = 0; index < branches.size(); ++index) {
          const auto &branch{branches.at(index)};
          if (!branch.is_object()) {
            continue;
          }
          const auto *branch_type{branch.try_at("type")};
          if ((branch_type == nullptr) ||
              !is_known_type_form(*branch_type, vocabularies)) {
            continue;
          }

          const auto branch_types{parse_schema_type(*branch_type)};
          if (branch_types.any() && (parent_types & branch_types).none()) {
            locations.push_back(sourcemeta::core::Pointer{keyword, index});
          }
        }

        if (locations.size() != before &&
            is_reached_into(frame, location, keyword)) {
          locations.resize(before);
        }
      } else if (keyword_type ==
                     SchemaKeywordType::ApplicatorValueInPlaceMaybe ||
                 keyword_type ==
                     SchemaKeywordType::ApplicatorValueInPlaceNegate) {
        if (!entry.second.is_object()) {
          continue;
        }
        const auto *branch_type{entry.second.try_at("type")};
        if ((branch_type == nullptr) ||
            !is_known_type_form(*branch_type, vocabularies)) {
          continue;
        }

        const auto branch_types{parse_schema_type(*branch_type)};
        if (branch_types.any() && (parent_types & branch_types).none() &&
            !is_reached_into(frame, location, keyword)) {
          locations.push_back(sourcemeta::core::Pointer{keyword});
        }
      }
    }

    ONLY_CONTINUE_IF(!locations.empty());
    this->locations_ = std::move(locations);
    this->unsatisfiable_ = unsatisfiable_schema(vocabularies);
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    for (const auto &location : this->locations_) {
      if (location.size() == 2) {
        const auto &keyword{location.at(0).to_property()};
        const auto index{location.at(1).to_index()};
        into_unsatisfiable(schema.at(keyword).at(index), this->unsatisfiable_);
      } else {
        assert(location.size() == 1);
        const auto &keyword{location.at(0).to_property()};
        into_unsatisfiable(schema.at(keyword), this->unsatisfiable_);
      }
    }
  }

private:
  mutable std::vector<sourcemeta::core::Pointer> locations_;
  mutable sourcemeta::core::JSON unsatisfiable_{false};
};
