class AllOfMergeCompatibleBranches final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  AllOfMergeCompatibleBranches()
      : SchemaTransformRule{"allof_merge_compatible_branches"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &walker,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    static const sourcemeta::core::JSON::String KEYWORD{"allOf"};
    ONLY_CONTINUE_IF(
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}) &&
        schema.is_object());

    const auto *all_of{schema.try_at(KEYWORD)};
    ONLY_CONTINUE_IF(all_of && all_of->is_array() && all_of->size() >= 2);

    ONLY_CONTINUE_IF(!frame.has_references_through(
        location.pointer,
        sourcemeta::core::WeakPointer::Token{std::cref(KEYWORD)}));

    // Merging a pair can leave another pair mergeable, and a rule that stops
    // after one is handed the same schema again, so every pair is settled
    // here. What the dialect and the walker say is only to hand in the
    // condition, so the pairs are found here and replayed in the transform,
    // against a copy that leaves the schema as it stands until then. Most
    // schemas hold no pair at all, so the first one is looked for without
    // copying anything
    const auto first{find_mergeable_pair(*all_of, walker, vocabularies)};
    ONLY_CONTINUE_IF(first.has_value());

    auto branches{*all_of};
    merge_branch(branches, first->first, first->second);
    std::vector<std::pair<std::size_t, std::size_t>> merges{first.value()};
    while (true) {
      const auto pair{find_mergeable_pair(branches, walker, vocabularies)};
      if (!pair.has_value()) {
        break;
      }

      merge_branch(branches, pair->first, pair->second);
      merges.push_back(pair.value());
    }

    this->merges_ = std::move(merges);
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    static const sourcemeta::core::JSON::String KEYWORD{"allOf"};
    for (const auto &merge : this->merges_) {
      merge_branch(schema.at(KEYWORD), merge.first, merge.second);
    }
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    static const sourcemeta::core::JSON::String KEYWORD{"allOf"};
    const auto relative{target.resolve_from(current)};
    if (relative.size() < 2 || !relative.at(0).is_property() ||
        relative.at(0).to_property() != KEYWORD || !relative.at(1).is_index()) {
      return target;
    }

    const auto index{relative.at(1).to_index()};
    auto moved{index};
    for (const auto &merge : this->merges_) {
      if (moved == merge.second) {
        moved = merge.first;
      } else if (moved > merge.second) {
        moved -= 1;
      }
    }

    if (moved == index) {
      return target;
    }

    const sourcemeta::core::Pointer old_prefix{
        current.concat(sourcemeta::core::Pointer{KEYWORD, index})};
    const sourcemeta::core::Pointer new_prefix{
        current.concat(sourcemeta::core::Pointer{KEYWORD, moved})};
    return target.rebase(old_prefix, new_prefix);
  }

private:
  static auto merge_branch(sourcemeta::core::JSON &branches,
                           const std::size_t into, const std::size_t from)
      -> void {
    branches.at(into).merge(branches.at(from).as_object());
    branches.erase(std::next(branches.as_array().begin(),
                             static_cast<std::ptrdiff_t>(from)));
  }

  [[nodiscard]] static auto
  find_mergeable_pair(const sourcemeta::core::JSON &branches,
                      const sourcemeta::core::SchemaWalker &walker,
                      const sourcemeta::core::SchemaVocabularies &vocabularies)
      -> std::optional<std::pair<std::size_t, std::size_t>> {
    for (std::size_t index_a = 0; index_a < branches.size(); ++index_a) {
      const auto &branch_a{branches.at(index_a)};
      if (!is_mergeable_branch(branch_a)) {
        continue;
      }

      for (std::size_t index_b = index_a + 1; index_b < branches.size();
           ++index_b) {
        const auto &branch_b{branches.at(index_b)};
        if (!is_mergeable_branch(branch_b)) {
          continue;
        }

        const auto a_is_type_only{is_type_only_branch(branch_a)};
        const auto b_is_type_only{is_type_only_branch(branch_b)};
        if (!a_is_type_only && !b_is_type_only) {
          continue;
        }

        const auto &non_type_branch{a_is_type_only ? branch_b : branch_a};
        if (has_in_place_applicators(non_type_branch)) {
          continue;
        }

        // Moving a type in beside the values a branch names is what lets
        // those values be read against it, but only where some value can have
        // that type. Where none can, the merged branch holds a contradiction
        // the canonical form keeps apart, so it is taken back out as soon as
        // it is put in and the two rules never settle
        const auto &type_branch{a_is_type_only ? branch_a : branch_b};
        if (excludes_every_named_value(type_branch, non_type_branch)) {
          continue;
        }

        if (has_overlapping_keywords(branch_a, branch_b)) {
          continue;
        }

        if (has_cross_dependencies(branch_a, branch_b, walker, vocabularies)) {
          continue;
        }

        return std::pair<std::size_t, std::size_t>{index_a, index_b};
      }
    }

    return std::nullopt;
  }

  static auto is_type_only_branch(const sourcemeta::core::JSON &branch)
      -> bool {
    return branch.size() == 1 && branch.defines("type");
  }

  static auto
  excludes_every_named_value(const sourcemeta::core::JSON &type_branch,
                             const sourcemeta::core::JSON &value_branch)
      -> bool {
    const auto *type{type_branch.try_at("type")};
    if (type == nullptr) {
      return false;
    }

    const auto declared_types{parse_schema_type(*type)};
    if (declared_types.none()) {
      return false;
    }

    const auto *enum_value{value_branch.try_at("enum")};
    if ((enum_value != nullptr) && enum_value->is_array() &&
        !enum_value->empty()) {
      return std::ranges::none_of(
          enum_value->as_array(), [&declared_types](const auto &value) -> auto {
            return type_can_equal(declared_types, value);
          });
    }

    const auto *const_value{value_branch.try_at("const")};
    if (const_value != nullptr) {
      return !type_can_equal(declared_types, *const_value);
    }

    return false;
  }

  static auto has_in_place_applicators(const sourcemeta::core::JSON &branch)
      -> bool {
    return branch.defines("anyOf") || branch.defines("oneOf") ||
           branch.defines("allOf") || branch.defines("not") ||
           branch.defines("if");
  }

  static auto is_mergeable_branch(const sourcemeta::core::JSON &branch)
      -> bool {
    if (!branch.is_object()) {
      return false;
    }
    return !branch.defines("$ref") && !branch.defines("$dynamicRef") &&
           !branch.defines("$recursiveRef") && !branch.defines("$id") &&
           !branch.defines("$schema") && !branch.defines("id") &&
           !branch.defines("$anchor") && !branch.defines("$dynamicAnchor") &&
           !branch.defines("$recursiveAnchor");
  }

  static auto has_overlapping_keywords(const sourcemeta::core::JSON &branch_a,
                                       const sourcemeta::core::JSON &branch_b)
      -> bool {
    for (const auto &entry : branch_a.as_object()) {
      if (branch_b.defines(entry.first)) {
        return true;
      }
    }
    return false;
  }

  static auto has_cross_dependencies(
      const sourcemeta::core::JSON &branch_a,
      const sourcemeta::core::JSON &branch_b,
      const sourcemeta::core::SchemaWalker &walker,
      const sourcemeta::core::SchemaVocabularies &vocabularies) -> bool {
    for (const auto &entry_a : branch_a.as_object()) {
      const auto &metadata{walker(entry_a.first, vocabularies)};
      for (const auto &dependency : metadata.dependencies) {
        if (branch_b.defines(sourcemeta::core::JSON::String{dependency})) {
          return true;
        }
      }
    }

    for (const auto &entry_b : branch_b.as_object()) {
      const auto &metadata{walker(entry_b.first, vocabularies)};
      for (const auto &dependency : metadata.dependencies) {
        if (branch_a.defines(sourcemeta::core::JSON::String{dependency})) {
          return true;
        }
      }
    }

    return false;
  }

  mutable std::vector<std::pair<std::size_t, std::size_t>> merges_;
};
