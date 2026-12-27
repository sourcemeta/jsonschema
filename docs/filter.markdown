Filtering
=========

```sh
jsonschema filter <schema.json|.yaml|-> <dataset.jsonl|.jsonl.gz|->
  [--http/-h] [--verbose/-v] [--debug/-g]
  [--header/-H "<name>: <value>"]
  [--resolve/-r <schemas-or-directories> ...]
  [--extension/-e <extension>] [--ignore/-i <schemas-or-directories>]
  [--json/-j] [--entrypoint/-p <pointer|uri>] [--format-assertion/-F]
  [--configuration/-C <path>] [--default-dialect/-d <uri>]
  [--color auto|always|never]
```

> [!NOTE]
> See [Resolving External References](./guides/resolution.markdown) for every way of
> making referenced schemas available, including how to handle a reference whose
> URI differs from the identifier the target schema declares.

The `filter` command evaluates a [JSON Lines (JSONL)](https://jsonlines.org)
dataset against a JSON Schema and writes only the matching records to standard
output as JSONL. The command succeeds even when no records match.

Either the schema or the dataset can be read from standard input, but not
both. If an input error occurs, records already written to standard output
are not discarded.

Examples
--------

### Filter a JSONL dataset

```sh
jsonschema filter path/to/schema.json path/to/dataset.jsonl
```

### Filter a GZIP-compressed JSONL dataset

```sh
jsonschema filter path/to/schema.json path/to/dataset.jsonl.gz
```

### Filter a JSONL dataset from standard input

```sh
cat path/to/dataset.jsonl | jsonschema filter path/to/schema.json -
```

### Filter a JSONL dataset using a schema from standard input

```sh
cat path/to/schema.json | jsonschema filter - path/to/dataset.jsonl
```

### Filter a JSONL dataset using an entrypoint

```sh
jsonschema filter path/to/openapi.json path/to/dataset.jsonl \
  --entrypoint '/components/schemas/Person'
```

### Filter a JSONL dataset with a schema that imports a local schema

```sh
jsonschema filter path/to/schema.json path/to/dataset.jsonl --resolve path/to/external.json
```

### Filter a JSONL dataset treating `format` as an assertion

```sh
jsonschema filter path/to/schema.json path/to/dataset.jsonl --format-assertion
```
