class DuplicateAnyOfBranches final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  DuplicateAnyOfBranches() : SchemaTransformRule{"duplicate_anyof_branches"} {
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
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
        schema.is_object());

    const auto *any_of{schema.try_at("anyOf")};
    ONLY_CONTINUE_IF(any_of && any_of->is_array() && !any_of->unique());
    // TODO: Highlight which specific entries in `anyOf` are duplicated
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    this->index_mapping_.clear();
    const auto &original{schema.at("anyOf")};

    std::unordered_map<
        std::reference_wrapper<const sourcemeta::core::JSON>, std::size_t,
        sourcemeta::core::HashJSON<
            std::reference_wrapper<const sourcemeta::core::JSON>>,
        sourcemeta::core::EqualJSON<
            std::reference_wrapper<const sourcemeta::core::JSON>>>
        seen;
    auto result{sourcemeta::core::JSON::make_array()};

    for (std::size_t index = 0; index < original.size(); ++index) {
      const auto &value{original.at(index)};
      const auto match{seen.find(std::cref(value))};

      if (match == seen.end()) {
        this->index_mapping_[index] = seen.size();
        seen.emplace(std::cref(value), seen.size());
        result.push_back(value);
      } else {
        this->index_mapping_[index] = match->second;
      }
    }

    schema.assign("anyOf", std::move(result));
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    const auto anyof_prefix{current.concat("anyOf")};
    if (!target.starts_with(anyof_prefix)) {
      return target;
    }

    const auto relative{target.resolve_from(anyof_prefix)};
    if (relative.empty() || !relative.at(0).is_index()) {
      return target;
    }

    const auto old_index{relative.at(0).to_index()};
    const auto match{this->index_mapping_.find(old_index)};
    if (match == this->index_mapping_.cend()) {
      return target;
    }

    const sourcemeta::core::Pointer old_prefix{anyof_prefix.concat(old_index)};
    const sourcemeta::core::Pointer new_prefix{
        anyof_prefix.concat(match->second)};
    return target.rebase(old_prefix, new_prefix);
  }

private:
  mutable std::unordered_map<std::size_t, std::size_t> index_mapping_;
};
