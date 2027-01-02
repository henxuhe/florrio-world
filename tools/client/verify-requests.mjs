// Verify that client/net/client_requests.hpp command ids match the frozen
// protocol build (protocol/builds/52618cae.json clientCommands).
//
// Usage: node tools/client/verify-requests.mjs

import { readFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const headerPath = path.join(root, 'client', 'net', 'client_requests.hpp');
const protocolPath = path.join(root, 'protocol', 'builds', '52618cae.json');

const [header, protocolText] = await Promise.all([
  readFile(headerPath, 'utf8'),
  readFile(protocolPath, 'utf8'),
]);
const protocol = JSON.parse(protocolText);
const expected = protocol.clientCommands;

const found = new Map();
for (const match of header.matchAll(
  /constexpr\s+std::uint32_t\s+([a-z0-9_]+)\s*=\s*(\d+)\s*;/g,
)) {
  const [, name, value] = match;
  if (found.has(name)) {
    console.error(`duplicate command id constant: ${name}`);
    process.exit(1);
  }
  found.set(name, Number(value));
}

let failed = false;
for (const [name, value] of Object.entries(expected)) {
  if (!found.has(name)) {
    console.error(`missing command id constant: ${name} (${value})`);
    failed = true;
  } else if (found.get(name) !== value) {
    console.error(`mismatched id for ${name}: header=${found.get(name)} protocol=${value}`);
    failed = true;
  }
}
for (const [name, value] of found) {
  if (!(name in expected)) {
    console.error(`unknown command id constant: ${name} (${value})`);
    failed = true;
  }
}
if (failed) process.exit(1);

console.log(`client requests check ok: ${found.size} command ids match protocol/builds/52618cae.json`);
