class InvalidExternalRef final : public SchemaTransformRule {
public:
  using mutates = std::false_type;
  using reframe_after_transform = std::false_type;

  InvalidExternalRef()
      : SchemaTransformRule{
            "invalid_external_ref",
            "External references must point to schemas that can be "
            "resolved"} {
  }

  [[nodiscard]] auto
  condition(const JSON &schema, const JSON &,
            const SchemaVocabularies &vocabularies, const SchemaFrame &frame,
            const SchemaFrame::Location &location, const SchemaWalker &walker,
            const SchemaResolver &resolver) const
      -> SchemaTransformRule::Result override {
    ONLY_CONTINUE_IF(!frame.standalone());
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
         SchemaVocabularies::Known::OPENAPI_3_0_BASE}));
    ONLY_CONTINUE_IF(schema.is_object() && schema.defines(KEYWORD) &&
                     schema.at(KEYWORD).is_string());

    auto keyword_pointer{location.pointer};
    keyword_pointer.push_back(std::cref(KEYWORD));
    const auto reference_entry{
        frame.reference(SchemaReferenceType::Static, keyword_pointer)};
    ONLY_CONTINUE_IF(reference_entry.has_value());

    // If the destination exists in the frame, it is an internal reference
    ONLY_CONTINUE_IF(
        !frame.traverse(reference_entry->get().destination).has_value());

    const auto &reference_base{reference_entry->get().base};

    // Empty base with unresolvable destination is a local reference problem
    ONLY_CONTINUE_IF(!reference_base.empty());

    // Known official metaschemas are always resolvable
    ONLY_CONTINUE_IF(!schema_is_known(reference_base));

    // The reference is internal when it leads back to the base this schema
    // resolves against, which is what a reference within a wrapper document
    // does, or when the base names a resource the document holds, such as an
    // embedded $id. A bad fragment on an internal base is handled by the
    // unknown_local_ref rule instead
    ONLY_CONTINUE_IF(reference_base != location.base &&
                     !frame.traverse(reference_base).has_value());

    const auto &has_fragment{reference_entry->get().fragment.has_value()};
    const JSON::String base_key{reference_base};

    // Check the resolver cache to avoid redundant lookups
    const auto cached{this->resolver_cache_.find(base_key)};
    if (cached != this->resolver_cache_.end()) {
      if (!cached->second.has_value()) {
        return applies_to_keywords(KEYWORD);
      }

      if (has_fragment) {
        return this->is_fragment_invalid(reference_entry->get(), cached->second,
                                         base_key, walker, resolver, location)
                   ? applies_to_keywords(KEYWORD)
                   : false;
      }

      return false;
    }

    auto remote{resolver(reference_base)};
    std::optional<sourcemeta::core::JSON> owned;
    if (remote.has_value()) {
      owned = std::move(remote).to_owned();
    }

    const auto &[entry, inserted]{
        this->resolver_cache_.emplace(base_key, std::move(owned))};
    if (!entry->second.has_value()) {
      return applies_to_keywords(KEYWORD);
    }

    if (has_fragment) {
      return this->is_fragment_invalid(reference_entry->get(), entry->second,
                                       base_key, walker, resolver, location)
                 ? applies_to_keywords(KEYWORD)
                 : false;
    }

    return false;
  }

private:
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const std::string KEYWORD{"$ref"};
  mutable std::unordered_map<JSON::String, std::optional<JSON>> resolver_cache_;
  mutable std::unordered_map<JSON::String, std::unique_ptr<SchemaFrame>>
      frame_cache_;

  [[nodiscard]] auto
  is_fragment_invalid(const SchemaFrame::Reference &reference_entry,
                      const std::optional<JSON> &remote,
                      const JSON::String &base_key, const SchemaWalker &walker,
                      const SchemaResolver &resolver,
                      const SchemaFrame::Location &location) const -> bool {
    // A pointer fragment names a place of the document, and the document can
    // answer for that on its own without paying to frame it
    const auto fragment_pointer{sourcemeta::core::fragment_to_pointer(
        sourcemeta::core::URI{reference_entry.destination})};
    if (fragment_pointer.has_value() &&
        sourcemeta::core::try_get(remote.value(), fragment_pointer.value()) !=
            nullptr) {
      return false;
    }

    // An anchor is not a place of the document, and the drafts that spell
    // identifiers as `id` let one look just like a pointer, so a miss above
    // still has to ask the frame. Only the anchors of the remote matter here,
    // rather than every pointer of it
    auto frame_iterator{this->frame_cache_.find(base_key)};
    if (frame_iterator == this->frame_cache_.end()) {
      auto remote_frame{std::make_unique<SchemaFrame>(
          SchemaFrame::Mode::Locations, remote.value(), walker, resolver,
          location.dialect, base_key)};
      frame_iterator =
          this->frame_cache_.emplace(base_key, std::move(remote_frame)).first;
    }

    return !frame_iterator->second->traverse(reference_entry.destination)
                .has_value();
  }
};
