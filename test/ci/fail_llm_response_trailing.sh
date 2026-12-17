#!/bin/sh

set -o errexit
set -o nounset

# An ephemeral loopback server exercises the real CLI in both output modes.
node --input-type=module - "$1" <<'EOF'
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { mkdtemp, writeFile, rm } from 'node:fs/promises';
import http from 'node:http';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const directory = await mkdtemp(join(tmpdir(), 'jsonschema-trailing-'));
const schema = join(directory, 'schema.json');
await writeFile(schema, JSON.stringify({
  $schema: 'https://json-schema.org/draft/2020-12/schema',
  type: 'object',
  properties: { capital: { type: 'string' } },
  required: ['capital'],
  additionalProperties: false
}));

const cases = [
  { raw: '{"capital":"Berlin"} Hope that helps!', line: 1, column: 22 },
  { raw: '{"capital":"Berlin"}{"capital":"Paris"}', line: 1, column: 21 },
  { raw: '{"capital":"Berlin"}\r\n\t Extra', line: 2, column: 3 },
  // Core's JSON parser counts UTF-8 bytes in columns, including inside strings.
  { raw: '{"capital":"😀"} text', line: 1, column: 20 },
  // Vertical tab is not JSON whitespace (RFC 8259 Section 2).
  { raw: '{"capital":"Berlin"}\u000b', line: 1, column: 21 },
  { raw: '{"capital":"Berlin"} \t\r\n', valid: true }
];
const server = http.createServer((request, response) => {
  request.resume();
  response.setHeader('content-type', 'application/json');
  response.end(JSON.stringify({ choices: [{
    finish_reason: 'stop', message: { content: cases[Number(request.url.slice(1))].raw }
  }] }));
});
await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));

try {
  for (const [index, entry] of cases.entries()) {
    const url = `http://127.0.0.1:${server.address().port}/${index}`;
    for (const json of [false, true]) {
      const child = spawn(process.argv[2], ['llm', schema, '--ask', 'hello',
        '--url', url, '--model', 'mock', ...(json ? ['--json'] : [])]);
      let stdout = '';
      let stderr = '';
      child.stdout.setEncoding('utf8').on('data', chunk => { stdout += chunk; });
      child.stderr.setEncoding('utf8').on('data', chunk => { stderr += chunk; });
      const status = await new Promise((resolve, reject) => {
        child.on('error', reject);
        child.on('close', resolve);
      });
      assert.equal(status, entry.valid ? 0 : 2, entry.raw);
      if (entry.valid) {
        if (json) {
          const report = JSON.parse(stdout);
          assert.equal(report.valid, true);
          assert.equal(report.raw, entry.raw);
          assert.deepEqual(report.document, { capital: 'Berlin' });
          assert.equal(report.output.valid, true);
          assert.equal(report.finishReason, 'stop');
        } else {
          assert.equal(stdout, entry.raw);
        }
        assert.equal(stderr, '');
      } else if (json) {
        assert.deepEqual(JSON.parse(stdout), {
          valid: false,
          error: 'Unexpected trailing content after the JSON value',
          raw: entry.raw,
          line: entry.line,
          column: entry.column
        });
        assert.equal(stderr, '');
      } else {
        assert.equal(stdout, entry.raw + '\n');
        assert.equal(stderr, `\nfail: ${url}\n` +
          'error: Unexpected trailing content after the JSON value\n' +
          `    at line ${entry.line}, column ${entry.column}\n`);
      }
    }
  }
} finally {
  await new Promise(resolve => server.close(resolve));
  await rm(directory, { recursive: true, force: true });
}
EOF
