class ImplicitObjectKeywords final : public SchemaTransformRule {
public:
  using reframe_after_transform = std::true_type;

  ImplicitObjectKeywords() : SchemaTransformRule{"implicit_object_keywords"} {
  }

  [[nodiscard]] auto condition(
      const sourcemeta::core::JSON &schema, const sourcemeta::core::JSON &root,
      const sourcemeta::core::SchemaVocabularies &vocabularies,
      const sourcemeta::core::SchemaFrame &frame,
      const sourcemeta::core::SchemaFrame::Location &location,
      const sourcemeta::core::SchemaWalker &walker,
      const sourcemeta::core::SchemaResolver &resolver) const -> bool override {
    ONLY_CONTINUE_IF(schema.is_object());

    const auto *type{schema.try_at("type")};
    ONLY_CONTINUE_IF(type && type->is_string());

    const auto &type_value{type->to_string()};
    this->reset();

    if (type_value == "object") {
      this->check_object(schema, root, vocabularies, frame, location, walker,
                         resolver);
    } else if (type_value == "array") {
      this->check_array(schema, root, vocabularies, frame, location, walker,
                        resolver);
    }

    ONLY_CONTINUE_IF(this->has_work_);
    return true;
  }

  auto transform(sourcemeta::core::JSON &schema) const -> void override {
    // Object keywords
    if (this->add_pattern_properties_) {
      schema.assign("patternProperties", sourcemeta::core::JSON::make_object());
    }

    if (this->add_property_names_) {
      schema.assign("propertyNames", sourcemeta::core::JSON{true});
    }

    if (this->add_min_properties_) {
      const auto *required{schema.try_at("required")};
      schema.assign(
          "minProperties",
          sourcemeta::core::JSON{(required != nullptr) &&
                                         is_property_name_array(*required)
                                     ? required->size()
                                     : 0});
    }

    if (this->add_properties_) {
      schema.assign("properties", sourcemeta::core::JSON::make_object());
    }

    if (this->add_additional_properties_) {
      schema.assign("additionalProperties",
                    this->additional_properties_as_object_
                        ? sourcemeta::core::JSON::make_object()
                        : sourcemeta::core::JSON{true});
    }

    // Array keywords
    if (this->add_unique_items_) {
      schema.assign("uniqueItems", sourcemeta::core::JSON{false});
    }

    if (this->add_items_) {
      schema.assign("items", this->items_as_object_
                                 ? sourcemeta::core::JSON::make_object()
                                 : sourcemeta::core::JSON{true});
    }

    if (this->add_min_items_) {
      schema.assign("minItems", sourcemeta::core::JSON{0});
    }
  }

private:
  auto reset() const -> void {
    this->has_work_ = false;
    this->add_pattern_properties_ = false;
    this->add_property_names_ = false;
    this->add_min_properties_ = false;
    this->add_properties_ = false;
    this->add_additional_properties_ = false;
    this->additional_properties_as_object_ = false;
    this->add_unique_items_ = false;
    this->add_items_ = false;
    this->items_as_object_ = false;
    this->add_min_items_ = false;
  }

  auto check_object(const sourcemeta::core::JSON &schema,
                    const sourcemeta::core::JSON &root,
                    const sourcemeta::core::SchemaVocabularies &vocabularies,
                    const sourcemeta::core::SchemaFrame &frame,
                    const sourcemeta::core::SchemaFrame::Location &location,
                    const sourcemeta::core::SchemaWalker &walker,
                    const sourcemeta::core::SchemaResolver &resolver) const
      -> void {
    this->add_pattern_properties_ =
        !schema.defines("patternProperties") &&
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR});

    this->add_property_names_ =
        !schema.defines("propertyNames") &&
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR});

    this->add_min_properties_ =
        !schema.defines("minProperties") &&
        vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_2020_12_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_VALIDATION,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4});

    this->add_properties_ =
        !schema.defines("properties") &&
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
              SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
              SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
              SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER}));

    const bool is_legacy{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7})};

    static const sourcemeta::core::JSON::String UNEVALUATED_PROPERTIES{
        "unevaluatedProperties"};
    this->add_additional_properties_ =
        !schema.defines("additionalProperties") &&
        (is_legacy ||
         (vocabularies.contains(
              SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR) &&
          !unevaluated_in_scope(schema, vocabularies, root, frame, location,
                                walker, resolver, UNEVALUATED_PROPERTIES)));
    this->additional_properties_as_object_ = vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER});

    this->has_work_ = this->add_pattern_properties_ ||
                      this->add_property_names_ || this->add_min_properties_ ||
                      this->add_properties_ || this->add_additional_properties_;
  }

  auto check_array(const sourcemeta::core::JSON &schema,
                   const sourcemeta::core::JSON &root,
                   const sourcemeta::core::SchemaVocabularies &vocabularies,
                   const sourcemeta::core::SchemaFrame &frame,
                   const sourcemeta::core::SchemaFrame::Location &location,
                   const sourcemeta::core::SchemaWalker &walker,
                   const sourcemeta::core::SchemaResolver &resolver) const
      -> void {
    if (!vocabularies.contains_any(
            {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_6,
             SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_7,
             SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
             SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR})) {
      return;
    }

    const bool is_modern{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR,
         SchemaVocabularies::Known::JSON_SCHEMA_2020_12_APPLICATOR})};
    // `items` takes a schema, and no dialect before Draft 6 has boolean
    // schemas to offer it. `additionalProperties` is different: every dialect
    // that has it accepts a boolean there
    const bool without_boolean_schemas{vocabularies.contains_any(
        {SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_3_HYPER,
         SchemaVocabularies::Known::JSON_SCHEMA_DRAFT_4})};

    this->add_unique_items_ = !schema.defines("uniqueItems");

    static const sourcemeta::core::JSON::String UNEVALUATED_ITEMS{
        "unevaluatedItems"};
    this->add_items_ =
        !schema.defines("items") &&
        (!is_modern ||
         (vocabularies.contains(
              SchemaVocabularies::Known::JSON_SCHEMA_2019_09_APPLICATOR) &&
          !unevaluated_in_scope(schema, vocabularies, root, frame, location,
                                walker, resolver, UNEVALUATED_ITEMS)));
    this->items_as_object_ = without_boolean_schemas;

    this->add_min_items_ = !schema.defines("minItems");

    this->has_work_ =
        this->add_unique_items_ || this->add_items_ || this->add_min_items_;
  }

  mutable bool has_work_{false};
  // Object
  mutable bool add_pattern_properties_{false};
  mutable bool add_property_names_{false};
  mutable bool add_min_properties_{false};
  mutable bool add_properties_{false};
  mutable bool add_additional_properties_{false};
  mutable bool additional_properties_as_object_{false};
  // Array
  mutable bool add_unique_items_{false};
  mutable bool add_items_{false};
  mutable bool items_as_object_{false};
  mutable bool add_min_items_{false};
};
