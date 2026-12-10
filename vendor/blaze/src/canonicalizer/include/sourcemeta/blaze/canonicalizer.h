#ifndef SOURCEMETA_BLAZE_CANONICALIZER_H_
#define SOURCEMETA_BLAZE_CANONICALIZER_H_

/// @defgroup canonicalizer Canonicalizer
/// @brief Rewrite a JSON Schema into its analysis-canonical form.
///
/// This functionality is included as follows:
///
/// ```cpp
/// #include <sourcemeta/blaze/canonicalizer.h>
/// ```

#ifndef SOURCEMETA_BLAZE_CANONICALIZER_EXPORT
#include <sourcemeta/blaze/canonicalizer_export.h>
#endif

#include <sourcemeta/core/json.h>
#include <sourcemeta/core/jsonschema.h>

#include <string_view> // std::string_view

namespace sourcemeta::blaze {

/// @ingroup canonicalizer
/// Rewrite the given schema, in place, into its analysis-canonical form. For
/// example:
///
/// ```cpp
/// #include <sourcemeta/blaze/canonicalizer.h>
/// #include <sourcemeta/core/jsonschema.h>
///
/// auto schema = sourcemeta::core::parse_json(R"JSON({
///   "$schema": "http://json-schema.org/draft-03/schema#",
///   "type": "boolean"
/// })JSON");
///
/// sourcemeta::blaze::canonicalize(schema, sourcemeta::core::schema_walker,
///                                 sourcemeta::core::schema_resolver);
/// ```
///
/// Up to Draft 7, a reference takes the place of every keyword that sits
/// beside it. A document that puts one at the top and says anything else
/// there leaves the given schema untouched and throws
/// sourcemeta::core::SchemaError, as bundling does.
///
/// The dialects older than Draft 3 are not supported. A document read in one
/// of them, or embedding a resource that is, likewise leaves the given schema
/// untouched and throws sourcemeta::core::SchemaError. Such a document is
/// turned down whether it names that dialect itself or is handed it as the
/// default dialect.
SOURCEMETA_BLAZE_CANONICALIZER_EXPORT
auto canonicalize(sourcemeta::core::JSON &schema,
                  const sourcemeta::core::SchemaWalker &walker,
                  const sourcemeta::core::SchemaResolver &resolver,
                  const std::string_view default_dialect = "",
                  const std::string_view default_id = "") -> void;

} // namespace sourcemeta::blaze

#endif
