#!/bin/sh

set -o errexit
set -o nounset

CLI="$1"
TMP="$(mktemp -d)"
clean() {
  if [ -n "${PRODUCER_PID:-}" ]; then kill "$PRODUCER_PID" 2>/dev/null || :; fi
  if [ -n "${FILTER_PID:-}" ]; then kill "$FILTER_PID" 2>/dev/null || :; fi
  rm -rf "$TMP"
}
trap clean EXIT

cat << 'SCHEMA' > "$TMP/schema.json"
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "type": "object",
  "required": [ "ok" ],
  "properties": {
    "ok": { "const": true }
  }
}
SCHEMA

mkfifo "$TMP/input" "$TMP/output"

"$CLI" filter "$TMP/schema.json" - < "$TMP/input" > "$TMP/output" &
FILTER_PID=$!

# Keep stdin open until the reader has received the first record.
(
  printf '{"id":1,"ok":true}\n'
  attempts=0
  while [ ! -f "$TMP/received" ] && [ "$attempts" -lt 100 ]
  do
    sleep 0.1
    attempts=$((attempts + 1))
  done
  test -f "$TMP/received"
  printf '{"id":2,"ok":false}\n{"id":3,"ok":true}\n'
) > "$TMP/input" &
PRODUCER_PID=$!

{
  IFS= read -r first
  printf '%s\n' "$first" > "$TMP/first.txt"
  printf '{"id":1,"ok":true}\n' > "$TMP/expected_first.txt"
  diff "$TMP/expected_first.txt" "$TMP/first.txt"
  touch "$TMP/received"
  cat > "$TMP/rest.txt"
} < "$TMP/output"

wait "$PRODUCER_PID"
PRODUCER_PID=""
wait "$FILTER_PID"
FILTER_PID=""
printf '{"id":3,"ok":true}\n' > "$TMP/expected_rest.txt"
diff "$TMP/expected_rest.txt" "$TMP/rest.txt"
