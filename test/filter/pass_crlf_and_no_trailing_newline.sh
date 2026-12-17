#!/bin/sh

set -o errexit
set -o nounset

CLI="$1"
TMP="$(mktemp -d)"
clean() { rm -rf "$TMP"; }
trap clean EXIT

HOST_TMP="$TMP"
if command -v cygpath >/dev/null 2>&1; then
  HOST_TMP="$(cygpath -m "$TMP")"
fi

cat << 'EOF' > "$TMP/schema.json"
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "type": "integer",
  "minimum": 2
}
EOF

printf '1\r\n2\r\n3' > "$TMP/dataset.jsonl"
printf '2\n3\n' > "$TMP/expected.txt"

"$CLI" filter "$HOST_TMP/schema.json" "$HOST_TMP/dataset.jsonl" > "$TMP/raw_file.txt"
tr -d '\r' < "$TMP/raw_file.txt" > "$TMP/out_file.txt"
diff "$TMP/out_file.txt" "$TMP/expected.txt"

printf '1\r\n2\r\n3' | "$CLI" filter "$HOST_TMP/schema.json" - > "$TMP/raw_stdin.txt"
tr -d '\r' < "$TMP/raw_stdin.txt" > "$TMP/out_stdin.txt"
diff "$TMP/out_stdin.txt" "$TMP/expected.txt"
