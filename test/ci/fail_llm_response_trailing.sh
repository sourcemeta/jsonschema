#!/bin/sh

set -o errexit
set -o nounset

TMP="$(mktemp -d)"
PORT=5895

cat << 'EOF_SERVER' > "$TMP/server.js"
const http = require('http');
const documents = {
  '/prose': '{"capital":"Berlin"} Hope that helps!',
  '/second': '{"capital":"Berlin"}{"capital":"Paris"}',
  '/crlf': '{"capital":"Berlin"}\r\n\t Extra',
  '/unicode': '{"capital":"😀"} text',
  '/vertical-tab': '{"capital":"Berlin"}\u000b',
  '/whitespace': '{"capital":"Berlin"} \t\r\n'
};
const server = http.createServer((request, response) => {
  response.setHeader('content-type', 'application/json');
  response.end(JSON.stringify({
    choices: [ {
      finish_reason: "stop",
      message: { content: documents[request.url], role: "assistant" }
    } ]
  }));
});
server.listen(parseInt(process.argv[2], 10));
EOF_SERVER

node "$TMP/server.js" "$PORT" &
SERVER_PID="$!"

clean() {
  kill "$SERVER_PID" 2>/dev/null || true
  rm -rf "$TMP"
}
trap clean EXIT

sleep 2

cat << 'EOF_SCHEMA' > "$TMP/schema.json"
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "type": "object"
}
EOF_SCHEMA

# Prose, a second value and non-JSON whitespace remain strict failures.
for CASE in prose second crlf unicode vertical-tab; do
  case "$CASE" in
    prose)
      printf '%s\n' '{"capital":"Berlin"} Hope that helps!' > "$TMP/expected.txt"
      RAW='{"capital":"Berlin"} Hope that helps!'
      ;;
    second)
      printf '%s\n' '{"capital":"Berlin"}{"capital":"Paris"}' > "$TMP/expected.txt"
      RAW='{"capital":"Berlin"}{"capital":"Paris"}'
      ;;
    crlf)
      printf '{"capital":"Berlin"}\r\n\t Extra\n' > "$TMP/expected.txt"
      RAW='{"capital":"Berlin"}\r\n\t Extra'
      ;;
    unicode)
      printf '%s\n' '{"capital":"😀"} text' > "$TMP/expected.txt"
      RAW='{"capital":"😀"} text'
      ;;
    vertical-tab)
      printf '{"capital":"Berlin"}\013\n' > "$TMP/expected.txt"
      RAW='{"capital":"Berlin"}\u000B'
      ;;
  esac

  "$1" llm "$TMP/schema.json" --ask hello \
    --url "http://localhost:${PORT}/${CASE}" --model my-model \
    > "$TMP/output.txt" 2> "$TMP/error.txt" && EXIT_CODE="$?" || EXIT_CODE="$?"
  test "$EXIT_CODE" = "2"
  diff "$TMP/output.txt" "$TMP/expected.txt"

  cat << EOF_ERROR > "$TMP/expected_error.txt"

fail: http://localhost:${PORT}/${CASE}
error: Unexpected trailing content after the JSON value
EOF_ERROR

  diff "$TMP/error.txt" "$TMP/expected_error.txt"

  "$1" llm "$TMP/schema.json" --ask hello \
    --url "http://localhost:${PORT}/${CASE}" --model my-model --json \
    > "$TMP/output_json.txt" 2> "$TMP/error_json.txt" && EXIT_CODE="$?" || EXIT_CODE="$?"
  test "$EXIT_CODE" = "2"
  test ! -s "$TMP/error_json.txt"

  # Escape quotes for the raw JSON string; existing backslash escapes stay intact.
  ESCAPED_RAW="$(printf '%s' "$RAW" | sed 's/"/\\"/g')"
  cat << EOF_JSON > "$TMP/expected_json.txt"
{
  "valid": false,
  "error": "Unexpected trailing content after the JSON value",
  "raw": "$ESCAPED_RAW"
}
EOF_JSON

  diff "$TMP/output_json.txt" "$TMP/expected_json.txt"
done

# Space, tab, carriage return and line feed are permitted trailing whitespace.
"$1" llm "$TMP/schema.json" --ask hello \
  --url "http://localhost:${PORT}/whitespace" --model my-model \
  > "$TMP/output.txt" 2> "$TMP/error.txt"
printf '{"capital":"Berlin"} \t\r\n' > "$TMP/expected.txt"
diff "$TMP/output.txt" "$TMP/expected.txt"
test ! -s "$TMP/error.txt"

"$1" llm "$TMP/schema.json" --ask hello \
  --url "http://localhost:${PORT}/whitespace" --model my-model --json \
  > "$TMP/output_json.txt" 2> "$TMP/error_json.txt"
test ! -s "$TMP/error_json.txt"

cat << 'EOF_JSON' > "$TMP/expected_json.txt"
{
  "valid": true,
  "raw": "{\"capital\":\"Berlin\"} \t\r\n",
  "document": {
    "capital": "Berlin"
  },
  "output": {
    "valid": true
  },
  "finishReason": "stop"
}
EOF_JSON

diff "$TMP/output_json.txt" "$TMP/expected_json.txt"
