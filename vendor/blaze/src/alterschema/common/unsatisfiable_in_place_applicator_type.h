class UnsatisfiableInPlaceApplicatorType final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  UnsatisfiableInPlaceApplicatorType()
      : SchemaTransformRule{
            "unsatisfiable_in_place_applicator_type",
            "An in-place applicator branch that defines a `type` with no "
            "overlap with the parent `type` can never be satisfied"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &walker,
            const sourcemeta::core::SchemaResolver &) const
      -> SchemaTransformRule::Result override {
    ONLY_CONTINUE_IF(schema.is_object() && schema.defines("type"));
    // The OpenAPI 3.0 Schema Object is deliberately absent, as the branch this
    // rewrites to the `false` schema has no spelling in that dialect
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_2,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_1,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_0}));
    ONLY_CONTINUE_IF(is_known_type_form(schema.at("type"), vocabularies));
    const auto parent_types{parse_schema_type(schema.at("type"))};
    ONLY_CONTINUE_IF(parent_types.any());

    std::vector<Pointer> locations;

    for (const auto &entry : schema.as_object()) {
      const auto &keyword{entry.first};
      const auto &keyword_type{walker(keyword, vocabularies).type};

      if (keyword_type == SchemaKeywordType::ApplicatorElementsInPlace ||
          keyword_type == SchemaKeywordType::ApplicatorElementsInPlaceSome) {
        if (!entry.second.is_array()) {
          continue;
        }

        const auto &branches{entry.second};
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
            locations.push_back(Pointer{keyword, index});
          }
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
        if (branch_types.any() && (parent_types & branch_types).none()) {
          locations.push_back(Pointer{keyword});
        }
      }
    }

    ONLY_CONTINUE_IF(!locations.empty());
    return applies_to_pointers(std::move(locations));
  }

  auto transform(JSON &schema, const Result &result) const -> void override {
    for (const auto &location : result.locations) {
      if (location.size() == 2) {
        const auto &keyword{location.at(0).to_property()};
        const auto index{location.at(1).to_index()};
        schema.at(keyword).at(index).into(JSON{false});
      } else {
        assert(location.size() == 1);
        const auto &keyword{location.at(0).to_property()};
        schema.at(keyword).into(JSON{false});
      }
    }
  }
};
