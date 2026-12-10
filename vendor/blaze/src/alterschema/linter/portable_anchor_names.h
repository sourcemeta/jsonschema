class PortableAnchorNames final : public SchemaTransformRule {
public:
  using mutates = std::false_type;
  using reframe_after_transform = std::false_type;

  PortableAnchorNames()
      : SchemaTransformRule{
            "portable_anchor_names",
            "Keep anchors within the safe allowed character set across JSON "
            "Schema dialects (`^[A-Za-z][A-Za-z0-9_.-]*$`)"} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &,
            const sourcemeta::core::SchemaFrame::Location &,
            const sourcemeta::core::SchemaWalker &,
            const sourcemeta::core::SchemaResolver &) const
      -> SchemaTransformRule::Result override {
    ONLY_CONTINUE_IF(vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE,
         SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4}));
    ONLY_CONTINUE_IF(schema.is_object());

    std::vector<Pointer> offenders;

    if (vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_CORE})) {
      this->check_anchor_keyword(schema, ANCHOR, offenders);
    }

    if (vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_CORE})) {
      this->check_anchor_keyword(schema, DYNAMIC_ANCHOR, offenders);
    }

    if (vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4})) {
      const auto &id_keyword{
          vocabularies.contains_any(
              {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4})
              ? ID_DRAFT_4
              : ID_MODERN};
      this->check_id_fragment(schema, id_keyword, offenders);
    }

    ONLY_CONTINUE_IF(!offenders.empty());
    return applies_to_pointers(std::move(offenders));
  }

private:
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const sourcemeta::core::JSON::String ANCHOR{"$anchor"};
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const sourcemeta::core::JSON::String DYNAMIC_ANCHOR{
      "$dynamicAnchor"};
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const sourcemeta::core::JSON::String ID_MODERN{"$id"};
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const sourcemeta::core::JSON::String ID_DRAFT_4{"id"};
  static constexpr std::string_view SAFE_ANCHOR_PATTERN{
      "^[A-Za-z][A-Za-z0-9_.-]*$"};
  // NOLINTNEXTLINE(cert-err58-cpp,bugprone-throwing-static-initialization)
  static inline const Regex SAFE_ANCHOR_REGEX{
      to_regex(SAFE_ANCHOR_PATTERN).value()};

  static auto anchor_name_is_safe(const sourcemeta::core::JSON::String &value)
      -> bool {
    const auto match{matches(SAFE_ANCHOR_REGEX, value)};
    if (match == RegexMatchResult::Exhausted) [[unlikely]] {
      throw SchemaRegexExhaustedError(SAFE_ANCHOR_PATTERN);
    }

    return match == RegexMatchResult::Match;
  }

  static auto
  check_anchor_keyword(const sourcemeta::core::JSON &schema,
                       const sourcemeta::core::JSON::String &keyword,
                       std::vector<Pointer> &offenders) -> void {
    if (!schema.defines(keyword) || !schema.at(keyword).is_string()) {
      return;
    }

    const auto &value{schema.at(keyword).to_string()};
    if (value.empty()) {
      return;
    }

    if (!anchor_name_is_safe(value)) {
      offenders.push_back(Pointer{keyword});
    }
  }

  static auto check_id_fragment(const sourcemeta::core::JSON &schema,
                                const sourcemeta::core::JSON::String &keyword,
                                std::vector<Pointer> &offenders) -> void {
    if (!schema.defines(keyword) || !schema.at(keyword).is_string()) {
      return;
    }

    const auto &value{schema.at(keyword).to_string()};
    if (!value.contains('#')) {
      return;
    }

    const sourcemeta::core::URI uri{value};
    const auto fragment{uri.fragment()};
    if (!fragment.has_value() || fragment.value().empty()) {
      return;
    }

    if (!anchor_name_is_safe(
            sourcemeta::core::JSON::String{fragment.value()})) {
      offenders.push_back(Pointer{keyword});
    }
  }
};
