class ValidExamples final : public SchemaTransformRule {
public:
  using mutates = std::true_type;
  using reframe_after_transform = std::true_type;

  ValidExamples(Compiler compiler = default_schema_compiler)
      : SchemaTransformRule{"valid_examples",
                            "Only include instances in the `examples` array "
                            "that validate against the schema"},
        compiler_{std::move(compiler)} {
  }

  [[nodiscard]] auto
  condition(const sourcemeta::core::JSON &schema,
            const sourcemeta::core::JSON &root,
            const sourcemeta::core::SchemaVocabularies &vocabularies,
            const sourcemeta::core::SchemaFrame &frame,
            const sourcemeta::core::SchemaFrame::Location &location,
            const sourcemeta::core::SchemaWalker &walker,
            const sourcemeta::core::SchemaResolver &resolver) const
      -> SchemaTransformRule::Result override {
    using Known = SchemaVocabularies::Known;
    ONLY_CONTINUE_IF(
        vocabularies.contains_any({Known::JSON_SCHEMA_2020_12_META_DATA,
                                   Known::JSON_SCHEMA_2019_09_META_DATA,
                                   Known::JSON_SCHEMA_DRAFT_7,
                                   Known::JSON_SCHEMA_DRAFT_6}) &&
        schema.is_object());

    const auto *examples{schema.try_at("examples")};
    ONLY_CONTINUE_IF(examples && examples->is_array() && !examples->empty());

    if (vocabularies.contains_any({Known::JSON_SCHEMA_DRAFT_7,
                                   Known::JSON_SCHEMA_DRAFT_6,
                                   Known::JSON_SCHEMA_DRAFT_4})) {
      ONLY_CONTINUE_IF(!schema.defines("$ref"));
    }

    // TODO(C++23): Use std::views::enumerate when available in libc++
    std::size_t cursor{0};

    if (frame.standalone()) {
      const auto base{frame.uri(location.pointer)};
      assert(base.has_value());
      Template schema_template;
      try {
        schema_template = compile(root, walker, resolver, this->compiler_,
                                  frame, base.value().get(), Mode::Exhaustive);
      } catch (const CompilerReferenceTargetNotSchemaError &) {
        throw;
      } catch (const sourcemeta::core::SchemaVocabularyError &) {
        throw;
      } catch (...) {
        return false;
      }

      for (const auto &example : examples->as_array()) {
        SimpleOutput output{schema_template, example};
        Evaluator evaluator;
        const auto result{
            evaluator.validate(schema_template, example, std::ref(output))};
        if (!result) {
          std::ostringstream message;
          message << "Invalid example instance at index " << cursor << "\n";
          for (const auto &entry : output) {
            message << "  " << entry.message << "\n";
            message << "  "
                    << "  at instance location \"";
            sourcemeta::core::stringify(entry.instance_location, message);
            message << "\"\n";
            message << "  "
                    << "  at evaluate path \"";
            sourcemeta::core::stringify(entry.evaluate_path, message);
            message << "\"\n";
          }

          return {{{"examples", cursor}}, std::move(message).str()};
        }

        cursor += 1;
      }

      return false;
    }

    sourcemeta::core::WeakPointer base;
    const auto schema_template{compile_non_standalone_subschema(
        root, frame, location, walker, resolver, this->compiler_, base)};
    ONLY_CONTINUE_IF(schema_template.has_value());

    for (const auto &example : schema.at("examples").as_array()) {
      SimpleOutput output{schema_template.value(), example, base};
      Evaluator evaluator;
      const auto result{evaluator.validate(schema_template.value(), example,
                                           std::ref(output))};
      if (!result) {
        std::ostringstream message;
        message << "Invalid example instance at index " << cursor << "\n";
        for (const auto &entry : output) {
          message << "  " << entry.message << "\n";
          message << "  "
                  << "  at instance location \"";
          sourcemeta::core::stringify(entry.instance_location, message);
          message << "\"\n";
          message << "  "
                  << "  at evaluate path \"";
          sourcemeta::core::stringify(entry.evaluate_path, message);
          message << "\"\n";
        }

        return {{{"examples", cursor}}, std::move(message).str()};
      }

      cursor += 1;
    }

    return false;
  }

  auto transform(JSON &schema, const Result &) const -> void override {
    schema.erase("examples");
  }

private:
  const Compiler compiler_;
};
