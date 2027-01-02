// Local native build and test for platform-independent client code.
//
// g++ on this machine is a native x86_64-w64-mingw32 compiler: it can compile
// and unit-test C++20 modules locally, but it cannot produce wasm32. The wasm
// build still requires Emscripten (CI or a local emsdk).
//
// Usage:
//   node tools/client/native-test.mjs [--gxx <path>] [--out <dir>]

import { spawnSync } from 'node:child_process';
import { mkdir } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const isWindows = process.platform === 'win32';

const { values } = parseArgs({
  options: {
    gxx: { type: 'string' },
    out: { type: 'string' },
  },
});

const gxx =
  values.gxx ??
  process.env.CXX ??
  (isWindows ? 'F:\\florrclone\\tps-review\\verify\\ucrt64\\bin\\g++.exe' : 'g++');
const outDir = path.resolve(root, values.out ?? 'build/client/native');
await mkdir(outDir, { recursive: true });

const exeSuffix = isWindows ? '.exe' : '';
const abiExe = path.join(outDir, 'abi_native_test' + exeSuffix);
const codecExe = path.join(outDir, 'codec_native_test' + exeSuffix);
const reliableExe = path.join(outDir, 'reliable_native_test' + exeSuffix);
const commandExe = path.join(outDir, 'server_commands_native_test' + exeSuffix);
const snapshotExe = path.join(outDir, 'snapshot_decoder_native_test' + exeSuffix);
const componentsExe = path.join(outDir, 'components_native_test' + exeSuffix);
const snapshotV2Exe = path.join(outDir, 'snapshot_v2_native_test' + exeSuffix);
const roundtripV2Exe = path.join(outDir, 'snapshot_v2_roundtrip_native_test' + exeSuffix);
const contentExe = path.join(outDir, 'content_native_test' + exeSuffix);
const contentApiExe = path.join(outDir, 'content_api_native_test' + exeSuffix);
const worldSessionExe = path.join(outDir, 'world_session_native_test' + exeSuffix);
const sessionApiExe = path.join(outDir, 'session_api_native_test' + exeSuffix);
const clientRequestsExe = path.join(outDir, 'client_requests_native_test' + exeSuffix);
const worldViewExe = path.join(outDir, 'world_view_native_test' + exeSuffix);

function run(command, commandArgs) {
  const env = {
    ...process.env,
    PATH: `${path.dirname(gxx)}${path.delimiter}${process.env.PATH ?? ''}`,
  };
  const result = spawnSync(command, commandArgs, {
    cwd: root,
    env,
    encoding: 'utf8',
  });
  if (result.error) {
    console.error(`failed to start ${command}: ${result.error.message}`);
    process.exit(1);
  }
  if (result.stdout) process.stdout.write(result.stdout);
  if (result.stderr) process.stderr.write(result.stderr);
  if (result.status !== 0) {
    console.error(`command failed (${result.status}): ${command} ${commandArgs.join(' ')}`);
    process.exit(result.status ?? 1);
  }
}

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'host', 'abi.cpp'),
  path.join(root, 'client', 'host', 'abi_native_test.cpp'),
  '-o',
  abiExe,
]);
run(abiExe, []);
console.log(`native ABI test passed: ${path.relative(root, abiExe).replaceAll('\\', '/')}`);

// Client wire modules are exception-free to match the wasm build.
run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'wire', 'codec_native_test.cpp'),
  '-o',
  codecExe,
]);
run(codecExe, [path.join(root, 'docs', 'protocol', 'fixtures', 'codec-original.tsv')]);
console.log(`native codec test passed: ${path.relative(root, codecExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'wire', 'reliable_native_test.cpp'),
  '-o',
  reliableExe,
]);
run(reliableExe, []);
console.log(`native reliable test passed: ${path.relative(root, reliableExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'net', 'server_commands_native_test.cpp'),
  '-o',
  commandExe,
]);
run(commandExe, []);
console.log(`native server command test passed: ${path.relative(root, commandExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'world', 'snapshot_decoder_native_test.cpp'),
  '-o',
  snapshotExe,
]);
run(snapshotExe, []);
console.log(`native snapshot decoder test passed: ${path.relative(root, snapshotExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'world', 'components_native_test.cpp'),
  '-o',
  componentsExe,
]);
run(componentsExe, []);
console.log(`native components test passed: ${path.relative(root, componentsExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'world', 'snapshot_v2_native_test.cpp'),
  '-o',
  snapshotV2Exe,
]);
run(snapshotV2Exe, []);
console.log(`native snapshot v2 test passed: ${path.relative(root, snapshotV2Exe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'world', 'snapshot_v2_roundtrip_native_test.cpp'),
  '-o',
  roundtripV2Exe,
]);
run(roundtripV2Exe, []);
console.log(`native snapshot v2 roundtrip test passed: ${path.relative(root, roundtripV2Exe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'content', 'content_native_test.cpp'),
  '-o',
  contentExe,
]);
run(contentExe, []);
console.log(`native content data layer test passed: ${path.relative(root, contentExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'host', 'content_api.cpp'),
  path.join(root, 'client', 'host', 'content_api_native_test.cpp'),
  '-o',
  contentApiExe,
]);
run(contentApiExe, []);
console.log(`native content api test passed: ${path.relative(root, contentApiExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'net', 'world_session_native_test.cpp'),
  '-o',
  worldSessionExe,
]);
run(worldSessionExe, []);
console.log(`native world session test passed: ${path.relative(root, worldSessionExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'host', 'session_api.cpp'),
  path.join(root, 'client', 'host', 'session_api_native_test.cpp'),
  '-o',
  sessionApiExe,
]);
run(sessionApiExe, []);
console.log(`native session api test passed: ${path.relative(root, sessionApiExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'net', 'client_requests_native_test.cpp'),
  '-o',
  clientRequestsExe,
]);
run(clientRequestsExe, []);
console.log(`native client requests test passed: ${path.relative(root, clientRequestsExe).replaceAll('\\', '/')}`);

run(gxx, [
  '-std=c++20',
  '-O2',
  '-Wall',
  '-Wextra',
  '-fno-exceptions',
  '-fno-rtti',
  path.join(root, 'client', 'world', 'world_view_native_test.cpp'),
  '-o',
  worldViewExe,
]);
run(worldViewExe, []);
console.log(`native world view test passed: ${path.relative(root, worldViewExe).replaceAll('\\', '/')}`);
