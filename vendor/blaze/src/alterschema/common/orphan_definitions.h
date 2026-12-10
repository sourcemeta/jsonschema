class OrphanDefinitions final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  OrphanDefinitions()
      : SchemaTransformRule{
            "orphan_definitions",
            "Schema definitions in `$defs` or `definitions` that "
            "are never internally referenced can be removed"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &walker,
            const sourcemeta::core::SchemaResolver &resolver) const
      -> SchemaTransformRule::Result override {
    ONLY_CONTINUE_IF(schema.is_object());
    const bool has_modern_core{
        vocabularies.contains(
            SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE) ||
        vocabularies.contains(
            SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE)};
    const bool has_draft_definitions{
        vocabularies.contains(SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7) ||
        vocabularies.contains(SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6) ||
        vocabularies.contains(SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4)};
    const bool has_defs{has_modern_core && schema.defines("$defs")};
    const bool has_definitions{(has_modern_core || has_draft_definitions) &&
                               schema.defines("definitions")};
    ONLY_CONTINUE_IF(has_defs || has_definitions);

    // A frame may locate more than one schema within its document, and a
    // definition is only an orphan if none of them reaches it
    std::vector<
        std::reference_wrapper<const sourcemeta::core::SchemaFrame::Location>>
        roots;
    frame.for_each_subschema(
        [&roots](const sourcemeta::core::SchemaFrame::Location &entry) -> void {
          if (!entry.parent.has_value()) {
            roots.emplace_back(entry);
          }
        });
    ONLY_CONTINUE_IF(!roots.empty());

    std::vector<Pointer> orphans;
    collect_orphans(frame, roots, walker, resolver, location.pointer, schema,
                    "$defs", has_defs, orphans);
    collect_orphans(frame, roots, walker, resolver, location.pointer, schema,
                    "definitions", has_definitions, orphans);

    ONLY_CONTINUE_IF(!orphans.empty());
    return applies_to_pointers(std::move(orphans));
  }

  auto transform(JSON &schema, const Result &result) const -> void override {
    for (const auto &pointer : result.locations) {
      assert(pointer.size() == 2);
      assert(pointer.at(0).is_property());
      assert(pointer.at(1).is_property());
      const auto &container{pointer.at(0).to_property()};
      schema.at(container).erase(pointer.at(1).to_property());
    }

    const auto *defs{schema.try_at("$defs")};
    if ((defs != nullptr) && defs->empty()) {
      schema.erase("$defs");
    }

    const auto *definitions{schema.try_at("definitions")};
    if ((definitions != nullptr) && definitions->empty()) {
      schema.erase("definitions");
    }
  }

private:
  static auto
  subtree_has_dynamic_anchor(const sourcemeta::core::SchemaFrame &frame,
                             const WeakPointer &entry_pointer) -> bool {
    return frame.any_anchor(
        sourcemeta::core::SchemaReferenceType::Dynamic,
        [&entry_pointer](
            const std::string_view,
            const sourcemeta::core::SchemaFrame::Location &location) -> bool {
          return location.pointer.starts_with(entry_pointer);
        });
  }

  static auto has_reachable_reference_through(
      const sourcemeta::core::SchemaFrame &frame,
      const sourcemeta::core::SchemaFrame::Location &base,
      const sourcemeta::core::SchemaWalker &walker,
      const sourcemeta::core::SchemaResolver &resolver,
      const WeakPointer &pointer) -> bool {
    return frame.any_reference_into(
        pointer,
        [&](const sourcemeta::core::SchemaReferenceType,
            const sourcemeta::core::WeakPointer &source_pointer,
            const sourcemeta::core::SchemaFrame::Reference &) -> bool {
          if (source_pointer.empty()) {
            return true;
          }

          const auto source_location{frame.traverse(
              source_pointer.initial(),
              sourcemeta::core::SchemaFrame::LocationType::Subschema)};
          return source_location.has_value() &&
                 frame.is_reachable(base, source_location->get(), walker,
                                    resolver);
        });
  }

  static auto
  collect_orphans(const sourcemeta::core::SchemaFrame &frame,
                  const std::vector<std::reference_wrapper<
                      const sourcemeta::core::SchemaFrame::Location>> &roots,
                  const sourcemeta::core::SchemaWalker &walker,
                  const sourcemeta::core::SchemaResolver &resolver,
                  const WeakPointer &prefix, const JSON &schema,
                  const JSON::String &container, const bool has_container,
                  std::vector<Pointer> &orphans) -> void {
    if (!has_container || !schema.at(container).is_object()) {
      return;
    }

    for (const auto &entry : schema.at(container).as_object()) {
      const WeakPointer entry_pointer{std::cref(container),
                                      std::cref(entry.first)};
      const auto absolute_entry_pointer{prefix.concat(entry_pointer)};
      const auto entry_location{frame.traverse(
          absolute_entry_pointer,
          sourcemeta::core::SchemaFrame::LocationType::Subschema)};
      if (entry_location.has_value() &&
          std::ranges::none_of(
              roots,
              [&](const std::reference_wrapper<
                  const sourcemeta::core::SchemaFrame::Location> &root)
                  -> bool {
                return frame.is_reachable(root.get(), entry_location->get(),
                                          walker, resolver) ||
                       has_reachable_reference_through(frame, root.get(),
                                                       walker, resolver,
                                                       absolute_entry_pointer);
              }) &&
          !(!frame.standalone() &&
            subtree_has_dynamic_anchor(frame, absolute_entry_pointer))) {
        orphans.push_back(Pointer{container, entry.first});
      }
    }
  }
};
