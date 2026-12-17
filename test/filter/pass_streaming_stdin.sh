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
  "type": "object",
  "required": ["ok"],
  "properties": {
    "ok": { "const": true }
  }
}
EOF

node -e '
const { spawn } = require("node:child_process");
const [cli, schema] = process.argv.slice(1);
const child = spawn(cli, ["filter", schema, "-"], {
  stdio: ["pipe", "pipe", "pipe"],
});

let stdout = "";
let stderr = "";
let stage = 0;

const timer = setTimeout(() => {
  child.kill();
  console.error("FAIL: timed out waiting for incremental streaming output. stdout=" + JSON.stringify(stdout) + " stderr=" + JSON.stringify(stderr));
  process.exit(1);
}, 5000);

child.stderr.on("data", (chunk) => {
  stderr += chunk.toString("utf8");
});

child.stdout.on("data", (chunk) => {
  stdout += chunk.toString("utf8").replace(/\r\n/g, "\n");
  if (stage === 0 && stdout.includes("{\"id\":1,\"ok\":true}\n")) {
    stage = 1;
    // Output arrived before stdin closed; now send more records and close stdin.
    child.stdin.write("{\"id\":2,\"ok\":false}\n");
    child.stdin.write("{\"id\":3,\"ok\":true}\n");
    child.stdin.end();
  }
});

child.on("close", (code) => {
  clearTimeout(timer);
  if (code !== 0) {
    console.error("FAIL: unexpected exit code", code, stderr);
    process.exit(1);
  }
  if (stage !== 1) {
    console.error("FAIL: did not observe first record before stdin closed");
    process.exit(1);
  }
  const expected = "{\"id\":1,\"ok\":true}\n{\"id\":3,\"ok\":true}\n";
  if (stdout !== expected) {
    console.error("FAIL: output mismatch\nGot:\n" + stdout + "\nExpected:\n" + expected);
    process.exit(1);
  }
});

// Send first matching record while keeping stdin open.
child.stdin.write("{\"id\":1,\"ok\":true}\n");
' "$CLI" "$HOST_TMP/schema.json"
