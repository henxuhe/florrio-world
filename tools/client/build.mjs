// Automatic build for the reconstructed client.
//
// Builds the C++20 -> wasm32 client with the Emscripten toolchain and writes a
// deterministic manifest of the produced artifact and its sources. The manifest
// makes small source updates traceable: every build records the exact sources
// and toolchain that produced the wasm.
//
// Usage:
//   node tools/client/build.mjs [--config release|diagnostic]
//                               [--out <dir>] [--build-dir <dir>]

import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFile, mkdir, readFile, readdir, writeFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const isWindows = process.platform === 'win32';

const { values } = parseArgs({
  options: {
    config: { type: 'string', default: 'release' },
    out: { type: 'string' },
    'build-dir': { type: 'string' },
  },
});

const buildTypes = { release: 'Release', diagnostic: 'Debug' };
if (!(values.config in buildTypes)) {
  console.error(`unknown --config ${values.config}; expected release or diagnostic`);
  process.exit(2);
}
const buildType = buildTypes[values.config];
const buildDir = path.resolve(
  root,
  values['build-dir'] ?? `build/client/cmake-${values.config}`,
);
const outDir = path.resolve(root, values.out ?? `build/client/${values.config}`);

function capture(command, args) {
  const result = spawnSync(command, args, {
    cwd: root,
    encoding: 'utf8',
    shell: isWindows,
  });
  if (result.error || result.status !== 0) return null;
  return result.stdout.trim();
}

function run(command, args) {
  const result = spawnSync(command, args, {
    cwd: root,
    stdio: 'inherit',
    shell: isWindows,
  });
  if (result.error) {
    console.error(`failed to start ${command}: ${result.error.message}`);
    process.exit(1);
  }
  if (result.status !== 0) {
    console.error(`command failed (${result.status}): ${command} ${args.join(' ')}`);
    process.exit(result.status ?? 1);
  }
}

const emccVersion = capture('emcc', ['--version']);
if (!emccVersion) {
  console.error(
    'Emscripten (emcc) was not found. Install the Emscripten SDK and activate it first:\n' +
      '  git clone https://github.com/emscripten-core/emsdk.git\n' +
      '  cd emsdk && ./emsdk install 3.1.64 && ./emsdk activate 3.1.64\n' +
      '  source ./emsdk_env.sh   (Windows: emsdk_env.bat)',
  );
  process.exit(2);
}

run('emcmake', [
  'cmake',
  '-S',
  'client',
  '-B',
  buildDir,
  `-DCMAKE_BUILD_TYPE=${buildType}`,
]);
run('cmake', ['--build', buildDir, '--config', buildType]);

const produced = path.join(buildDir, 'out', 'florrio_client.wasm');
let wasmBytes;
try {
  wasmBytes = await readFile(produced);
} catch {
  let listing = '';
  try {
    listing = (await readdir(path.join(buildDir, 'out'))).join(', ');
  } catch {
    listing = '(out directory missing)';
  }
  console.error(`built wasm not found at ${produced}; out contains: ${listing}`);
  process.exit(1);
}

await mkdir(outDir, { recursive: true });
const wasmOut = path.join(outDir, 'florrio_client.wasm');
await copyFile(produced, wasmOut);

async function sourceFiles(dir, base = dir) {
  const entries = [];
  for (const entry of await readdir(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) {
      entries.push(...(await sourceFiles(full, base)));
    } else if (entry.isFile()) {
      const bytes = await readFile(full);
      entries.push({
        path: path.relative(root, full).replaceAll('\\', '/'),
        sha256: createHash('sha256').update(bytes).digest('hex'),
        size: bytes.length,
      });
    }
  }
  return entries;
}

const clientIdentity = JSON.parse(
  await readFile(path.join(root, 'data', 'client.json'), 'utf8'),
);
const sources = (await sourceFiles(path.join(root, 'client'))).sort((a, b) =>
  a.path < b.path ? -1 : a.path > b.path ? 1 : 0,
);
const manifest = {
  schemaVersion: 1,
  config: values.config,
  buildType,
  buildHash: clientIdentity.build,
  wasm: {
    file: 'florrio_client.wasm',
    size: wasmBytes.length,
    sha256: createHash('sha256').update(wasmBytes).digest('hex'),
  },
  toolchain: {
    emscripten: emccVersion.split('\n')[0],
    cmake: (capture('cmake', ['--version']) ?? '').split('\n')[0],
    node: process.version,
  },
  sources,
};
await writeFile(
  path.join(outDir, 'build.json'),
  JSON.stringify(manifest, null, 2) + '\n',
);
console.log(
  `built ${wasmOut} (${manifest.wasm.size} bytes, sha256 ${manifest.wasm.sha256})`,
);
console.log(`manifest: ${path.join(outDir, 'build.json')}`);
