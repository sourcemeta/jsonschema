class DependenciesToAnyOf final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  DependenciesToAnyOf() : SchemaTransformRule{"dependencies_to_any_of"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const -> bool override {
    ONLY_CONTINUE_IF(vocabularies.contains_any(
                         {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
                          SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
                          SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7}) &&
                     schema.is_object());

    const auto *dependencies{schema.try_at("dependencies")};
    ONLY_CONTINUE_IF(dependencies && dependencies->is_object());

    ONLY_CONTINUE_IF(std::ranges::any_of(
        dependencies->as_object(), [](const auto &entry) -> auto {
          return (entry.second.is_object() || entry.second.is_boolean()) ||
                 entry.second.is_array();
        }));
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    this->moved_dependencies_.clear();
    auto result_branches{sourcemeta::core::JSON::make_array()};

    std::vector<sourcemeta::core::JSON::String> processed;
    for (const auto &entry : schema.at("dependencies").as_object()) {
      if ((entry.second.is_object() || entry.second.is_boolean())) {
        auto not_required{sourcemeta::core::JSON::make_object()};
        not_required.assign("type", sourcemeta::core::JSON{"object"});
        not_required.assign("required", sourcemeta::core::JSON::make_array());
        not_required.at("required")
            .push_back(sourcemeta::core::JSON{entry.first});
        auto not_branch{sourcemeta::core::JSON::make_object()};
        not_branch.assign("not", std::move(not_required));

        auto required_obj{sourcemeta::core::JSON::make_object()};
        required_obj.assign("type", sourcemeta::core::JSON{"object"});
        required_obj.assign("required", sourcemeta::core::JSON::make_array());
        required_obj.at("required")
            .push_back(sourcemeta::core::JSON{entry.first});

        auto all_of{sourcemeta::core::JSON::make_array()};
        all_of.push_back(std::move(required_obj));
        all_of.push_back(entry.second);

        auto allof_branch{sourcemeta::core::JSON::make_object()};
        allof_branch.assign("allOf", std::move(all_of));

        auto pair{sourcemeta::core::JSON::make_array()};
        pair.push_back(std::move(not_branch));
        pair.push_back(std::move(allof_branch));

        auto wrapper{sourcemeta::core::JSON::make_object()};
        wrapper.assign("anyOf", std::move(pair));
        this->moved_dependencies_.emplace_back(entry.first,
                                               result_branches.size());
        result_branches.push_back(std::move(wrapper));
      } else if (entry.second.is_array()) {
        auto required_all{sourcemeta::core::JSON::make_array()};
        required_all.push_back(sourcemeta::core::JSON{entry.first});
        for (const auto &dependent : entry.second.as_array()) {
          required_all.push_back(dependent);
        }

        auto not_required{sourcemeta::core::JSON::make_object()};
        not_required.assign("type", sourcemeta::core::JSON{"object"});
        not_required.assign("required", sourcemeta::core::JSON::make_array());
        not_required.at("required")
            .push_back(sourcemeta::core::JSON{entry.first});
        auto not_branch{sourcemeta::core::JSON::make_object()};
        not_branch.assign("not", std::move(not_required));

        auto required_branch{sourcemeta::core::JSON::make_object()};
        required_branch.assign("type", sourcemeta::core::JSON{"object"});
        required_branch.assign("required", std::move(required_all));

        auto pair{sourcemeta::core::JSON::make_array()};
        pair.push_back(std::move(not_branch));
        pair.push_back(std::move(required_branch));

        auto wrapper{sourcemeta::core::JSON::make_object()};
        wrapper.assign("anyOf", std::move(pair));
        result_branches.push_back(std::move(wrapper));
      } else {
        continue;
      }

      processed.emplace_back(entry.first);
    }

    for (const auto &key : processed) {
      schema.at("dependencies").erase(key);
    }

    if (schema.at("dependencies").empty()) {
      schema.erase("dependencies");
    }

    if (schema.defines("allOf") && schema.at("allOf").is_array()) {
      const auto offset{schema.at("allOf").size()};
      for (auto &moved : this->moved_dependencies_) {
        moved.second += offset;
      }

      for (auto &item : result_branches.as_array()) {
        schema.at("allOf").push_back(std::move(item));
      }
    } else {
      schema.assign("allOf", std::move(result_branches));
    }
  }

  [[nodiscard]] auto rereference(const std::string_view,
                                 const sourcemeta::core::Pointer &,
                                 const sourcemeta::core::Pointer &target,
                                 const sourcemeta::core::Pointer &current) const
      -> std::optional<sourcemeta::core::Pointer> override {
    static const sourcemeta::core::JSON::String KEYWORD{"dependencies"};
    const auto prefix{current.concat(KEYWORD)};
    if (!target.starts_with(prefix)) {
      return target;
    }

    const auto relative{target.resolve_from(prefix)};
    if (relative.empty() || !relative.at(0).is_property()) {
      return target;
    }

    // What a dependency said about the instance is now the second branch of
    // the conjunction that stands for the dependency, inside the second
    // branch of the choice between having the property and not
    const auto &name{relative.at(0).to_property()};
    for (const auto &moved : this->moved_dependencies_) {
      if (moved.first == name) {
        return target.rebase(
            prefix.concat(name),
            current.concat({"allOf", moved.second, "anyOf", 1, "allOf", 1}));
      }
    }

    return target;
  }

private:
  mutable std::vector<std::pair<sourcemeta::core::JSON::String, std::size_t>>
      moved_dependencies_;
};
