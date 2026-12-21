Filter
======

```sh
jsonschema filter <schema.json|.yaml> <dataset.jsonl|.jsonl.gz|->
  [--entrypoint/-p <pointer|uri>] [--format-assertion/-F]
  [--http/-h] [--verbose/-v] [--debug/-g]
  [--header/-H "<name>: <value>"]
  [--resolve/-r <schemas-or-directories> ...]
  [--extension/-e <extension>] [--ignore/-i <schemas-or-directories>]
  [--default-dialect/-d <uri>] [--json/-j] [--configuration/-C <path>]
  [--color auto|always|never]
```

> [!NOTE]
> See [Resolving External References](./guides/resolution.markdown) for every way of
> making referenced schemas available, including how to handle a reference whose
> URI differs from the identifier the target schema declares.

The `filter` command evaluates each record of a [JSON Lines
(JSONL)](https://jsonlines.org) dataset against a JSON Schema and writes the
matching records to standard output. Non-matching records are discarded.

Supported Input Formats
-----------------------

The dataset argument may be:

- An uncompressed `.jsonl` file
- A GZIP-compressed `.jsonl.gz` file
- `-` to read newline-delimited JSON documents from standard input

The schema argument may be a JSON or YAML schema file (or `-` to read the schema
from standard input, provided the dataset is not also read from standard input).
OpenAPI descriptions are also supported with `--entrypoint/-p`.

Usage Examples
--------------

Filter an uncompressed JSONL file:

```sh
jsonschema filter schema.json dataset.jsonl
```

Filter a GZIP-compressed JSONL file:

```sh
jsonschema filter schema.json dataset.jsonl.gz
```

Filter records streamed over standard input:

```sh
cat dataset.jsonl | jsonschema filter schema.json -
```

Filter using a subschema or external references:

```sh
jsonschema filter schema.json dataset.jsonl --entrypoint '#/definitions/User' --resolve defs.json
```

Schema Resolution and Compilation
---------------------------------

The input schema is loaded, resolved, and compiled once before reading the
dataset, using the same configuration, dialect selection, and `--resolve/-r`
semantics as [`validate`](./validate.markdown). Because filtering only requires
a boolean validity decision, the schema is compiled in fast validation mode.

Standard Input Framing
----------------------

When the dataset argument is `-`, standard input is read incrementally as
newline-delimited JSON (JSONL): one complete JSON value per line, separated by
LF (`\n`) or CRLF (`\r\n`). Blank and whitespace-only lines are skipped, and a
trailing newline at end-of-file is optional. Standard input cannot be consumed by
more than one argument or option (for example, combining `-` as the dataset with
`--resolve -` or `-` as the schema is rejected).

Output Formatting
-----------------

Matching records are written to standard output as compact newline-delimited
JSON (`\n`-terminated), preserving input order, duplicate matching records,
JSON semantic values, and arbitrary-precision numbers.

When reading from standard input (`-`), standard output is flushed after each
matching record so downstream consumers receive results without waiting for
end-of-file. When reading from a file, standard output uses normal stream
buffering and is flushed before exit.

Error Handling and Exit Codes
-----------------------------

- **All or some records match, or no records match, or the dataset is empty:**
  exits with `0` (empty output when nothing matches).
- **Invalid CLI arguments or unsupported dataset format:** exits with `5`.
- **Schema compilation, dialect, or reference resolution error:** exits with
  `4` (or `3` for unsupported schema/OpenAPI versions).
- **Malformed JSON, truncated or corrupt GZIP data, or missing input files:**
  exits with `6` and prints diagnostics to standard error (or JSON on standard
  output if `--json/-j` is passed).

Because matching records are emitted incrementally as the dataset is processed,
an input error encountered after earlier matching records will leave those
earlier records on standard output.

Memory Characteristics
----------------------

The schema is compiled once and each JSONL record is parsed, evaluated, and
discarded before reading the next record, so memory usage during dataset
filtering does not grow with the number of records in the dataset (excluding
any schemas retained by `--resolve -` or multi-document `--resolve` inputs).
