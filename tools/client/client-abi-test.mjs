// ABI round-trip test for the reconstructed client wasm.
//
// Loads the built wasm as a standalone module, provides the single host import
// used by the ABI trial, and checks exported functions and the linear memory
// view. Any additional import is provided as a throwing stub and reported, so
// a newly introduced host dependency fails loudly instead of being ignored.

import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const { values } = parseArgs({
  options: { wasm: { type: 'string' } },
});
const wasmPath = path.resolve(
  root,
  values.wasm ?? 'build/client/release/florrio_client.wasm',
);
const bytes = await readFile(wasmPath);
const module = await WebAssembly.compile(bytes);
const importList = WebAssembly.Module.imports(module);
const imports = {};
const unexpected = [];
for (const entry of importList) {
  imports[entry.module] ??= {};
  if (entry.module === 'env' && entry.name === 'host_echo') {
    imports.env.host_echo = (value) => (value ^ 0x5a5a5a5a) >>> 0;
  } else {
    unexpected.push(`${entry.module}.${entry.name}`);
    imports[entry.module][entry.name] = () => {
      throw new Error(`unexpected host import called: ${entry.module}.${entry.name}`);
    };
  }
}
const instance = await WebAssembly.instantiate(module, imports);
const exports = instance.exports;
const pick = (name) => exports[name] ?? exports[`_${name}`];

const abiVersion = pick('client_abi_version');
assert.equal(typeof abiVersion, 'function', 'client_abi_version export missing');
assert.equal(abiVersion(), 1);

assert.equal(typeof exports.memory, 'object', 'memory export missing');

const roundtrip = pick('client_roundtrip');
assert.equal(typeof roundtrip, 'function', 'client_roundtrip export missing');
assert.equal(
  roundtrip(0x12345678) >>> 0,
  (((0x12345678 ^ 0x5a5a5a5a) >>> 0) ^ 0xa5a5a5a5) >>> 0,
);
assert.deepEqual(unexpected, [], 'unexpected host imports');

const alloc = pick('client_alloc');
const free = pick('client_free');
assert.equal(typeof alloc, 'function', 'client_alloc export missing');
assert.equal(typeof free, 'function', 'client_free export missing');
const pointer = alloc(16) >>> 0;
assert.ok(pointer > 0, 'allocator returned null');
const view = new Uint8Array(exports.memory.buffer, pointer, 16);
for (let i = 0; i < 16; i += 1) view[i] = (i * 17) & 0xff;
for (let i = 0; i < 16; i += 1) assert.equal(view[i], (i * 17) & 0xff);
free(pointer);

// Session C ABI: create -> build hello -> read last frame -> reject garbage -> destroy.
const sessionCreate = pick('florr_session_create');
const sessionDestroy = pick('florr_session_destroy');
const sessionReceive = pick('florr_session_receive');
const sessionBuildHello = pick('florr_session_build_hello');
const sessionBuildRequest = pick('florr_session_build_request');
const sessionLastFrame = pick('florr_session_last_frame');
const sessionProtocolVersion = pick('florr_session_protocol_version');
const sessionV2Active = pick('florr_session_v2_active');
const sessionConnected = pick('florr_session_connected');
const sessionEntityCount = pick('florr_session_entity_count');
const sessionLastError = pick('florr_session_last_error');
for (const [name, fn] of [
  ['florr_session_create', sessionCreate],
  ['florr_session_destroy', sessionDestroy],
  ['florr_session_receive', sessionReceive],
  ['florr_session_build_hello', sessionBuildHello],
  ['florr_session_build_request', sessionBuildRequest],
  ['florr_session_last_frame', sessionLastFrame],
  ['florr_session_protocol_version', sessionProtocolVersion],
  ['florr_session_v2_active', sessionV2Active],
  ['florr_session_connected', sessionConnected],
  ['florr_session_entity_count', sessionEntityCount],
  ['florr_session_last_error', sessionLastError],
]) {
  assert.equal(typeof fn, 'function', `${name} export missing`);
}
const session = sessionCreate() >>> 0;
assert.ok(session > 0, 'florr_session_create returned null');
const readCString = (ptr) => {
  const memory = new Uint8Array(exports.memory.buffer);
  let end = ptr;
  while (end < memory.length && memory[end] !== 0) end += 1;
  return new TextDecoder().decode(memory.subarray(ptr, end));
};
assert.equal(readCString(sessionLastError(session) >>> 0), '', 'initial last error empty');
assert.equal(sessionProtocolVersion(session) >>> 0, 1);
assert.equal(sessionV2Active(session), 0);
assert.equal(sessionConnected(session), 0);
assert.equal(sessionEntityCount(session) >>> 0, 0);

const allocCString = (text) => {
  const data = new TextEncoder().encode(text + '\0');
  const ptr = alloc(data.length) >>> 0;
  new Uint8Array(exports.memory.buffer, ptr, data.length).set(data);
  return ptr;
};
const buildPtr = allocCString('bld');
const accountPtr = allocCString('acct');
const helloSize = sessionBuildHello(session, buildPtr, accountPtr) >>> 0;
assert.ok(helloSize > 0, 'hello build returned empty');
const sizePtr = alloc(4) >>> 0;
const framePtr = sessionLastFrame(session, sizePtr) >>> 0;
assert.ok(framePtr > 0, 'last frame pointer is null');
assert.equal(new DataView(exports.memory.buffer).getUint32(sizePtr, true), helloSize);
assert.equal(new Uint8Array(exports.memory.buffer, framePtr, 1)[0], 48, 'hello opcode 48');

// Generic reliable request builder: command 93 (ready) with a 1-byte payload.
const payloadPtr = alloc(1) >>> 0;
new Uint8Array(exports.memory.buffer, payloadPtr, 1)[0] = 1;
const requestSize = sessionBuildRequest(session, 0, 1, 93, payloadPtr, 1) >>> 0;
assert.ok(requestSize > 0, 'build_request returned empty');
const requestPtr = sessionLastFrame(session, sizePtr) >>> 0;
assert.ok(requestPtr > 0, 'last frame pointer is null after build_request');
assert.equal(new Uint8Array(exports.memory.buffer, requestPtr, 1)[0], 1, 'request opcode 1');
free(payloadPtr);
free(buildPtr);
free(accountPtr);
free(sizePtr);

const garbagePtr = alloc(2) >>> 0;
new Uint8Array(exports.memory.buffer, garbagePtr, 2).set([0xff, 0xff]);
assert.equal(sessionReceive(session, garbagePtr, 2, 0, 0, 0, 0), 0);
assert.notEqual(readCString(sessionLastError(session) >>> 0), '', 'last error after garbage');
free(garbagePtr);
sessionDestroy(session);

// Content extension ABI: register a custom rarity and petal, query them.
const contentAddRarity = pick('florr_content_add_rarity');
const contentAddPetal = pick('florr_content_add_petal');
const contentRarityColor = pick('florr_content_rarity_color');
const contentRarityInfo = pick('florr_content_rarity_info');
const contentPetalInfo = pick('florr_content_petal_info');
const contentCustomRarityCount = pick('florr_content_custom_rarity_count');
const contentCustomPetalCount = pick('florr_content_custom_petal_count');
for (const [name, fn] of [
  ['florr_content_add_rarity', contentAddRarity],
  ['florr_content_add_petal', contentAddPetal],
  ['florr_content_rarity_color', contentRarityColor],
  ['florr_content_rarity_info', contentRarityInfo],
  ['florr_content_petal_info', contentPetalInfo],
  ['florr_content_custom_rarity_count', contentCustomRarityCount],
  ['florr_content_custom_petal_count', contentCustomPetalCount],
]) {
  assert.equal(typeof fn, 'function', `${name} export missing`);
}
assert.equal(contentRarityColor(0) >>> 0, 0x7eef6d, 'built-in rarity color');
assert.equal(contentRarityColor(10) >>> 0, 0xffffffff, 'unknown rarity color');
assert.equal(contentCustomRarityCount() >>> 0, 0);
assert.equal(contentCustomPetalCount() >>> 0, 0);
const rarityKeyPtr = allocCString('cosmic');
const rarityNamePtr = allocCString('Cosmic');
assert.equal(contentAddRarity(10, rarityKeyPtr, rarityNamePtr, 0x123456) >>> 0, 1);
assert.equal(contentRarityColor(10) >>> 0, 0x123456, 'custom rarity color');
assert.equal(contentCustomRarityCount() >>> 0, 1);
const colorOutPtr = alloc(4) >>> 0;
const keyOutPtr = alloc(4) >>> 0;
const nameOutPtr = alloc(4) >>> 0;
const dataView = new DataView(exports.memory.buffer);
assert.equal(contentRarityInfo(10, colorOutPtr, keyOutPtr, nameOutPtr) >>> 0, 1);
assert.equal(dataView.getUint32(colorOutPtr, true), 0x123456);
assert.equal(readCString(dataView.getUint32(keyOutPtr, true)), 'cosmic');
assert.equal(readCString(dataView.getUint32(nameOutPtr, true)), 'Cosmic');
assert.equal(contentRarityInfo(200, 0, 0, 0) >>> 0, 0);
free(colorOutPtr);
free(keyOutPtr);
free(nameOutPtr);
free(rarityKeyPtr);
free(rarityNamePtr);
const petalSidPtr = allocCString('new_petal');
const petalNamePtr = allocCString('New Petal');
assert.equal(contentAddPetal(119, petalSidPtr, petalNamePtr, 100, 10, 500, 20) >>> 0, 1);
assert.equal(contentCustomPetalCount() >>> 0, 1);
const sidOutPtr = alloc(4) >>> 0;
const petalNameOutPtr = alloc(4) >>> 0;
const healthOutPtr = alloc(4) >>> 0;
const damageOutPtr = alloc(4) >>> 0;
const reloadOutPtr = alloc(4) >>> 0;
const radiusOutPtr = alloc(4) >>> 0;
assert.equal(
  contentPetalInfo(119, sidOutPtr, petalNameOutPtr, healthOutPtr, damageOutPtr, reloadOutPtr,
    radiusOutPtr) >>> 0,
  1,
);
assert.equal(readCString(dataView.getUint32(sidOutPtr, true)), 'new_petal');
assert.equal(readCString(dataView.getUint32(petalNameOutPtr, true)), 'New Petal');
assert.equal(dataView.getFloat32(healthOutPtr, true), 100);
assert.equal(dataView.getFloat32(damageOutPtr, true), 10);
assert.equal(dataView.getUint32(reloadOutPtr, true), 500);
assert.equal(dataView.getFloat32(radiusOutPtr, true), 20);
free(sidOutPtr);
free(petalNameOutPtr);
free(healthOutPtr);
free(damageOutPtr);
free(reloadOutPtr);
free(radiusOutPtr);
free(petalSidPtr);
free(petalNamePtr);

console.log(
  JSON.stringify(
    {
      ok: true,
      wasm: path.relative(root, wasmPath).replaceAll('\\', '/'),
      imports: importList.map((entry) => `${entry.module}.${entry.name}`),
      unexpected,
    },
    null,
    2,
  ),
);
