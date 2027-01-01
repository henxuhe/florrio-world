// A version-bound network bridge adaptation. The archived files stay immutable.
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import { mkdir, writeFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export { buildHash } from './protocol.mjs';
import { buildHash } from './protocol.mjs';
import { ORIGINAL_WASM_SHA256, patchShopPricingWasm } from './wasm-shop-patch.mjs';
export const bridgeIds = Object.freeze({
  websocketConstruct: 4612512,
  websocketClose: 4613265,
  startupHostname: 4625081,
});
const originalSha256 = 'bb8c221a1c41953eb40351d2a4ee8b8eaffdba5e81a8b8c5528d0b80a40852ef';
const originalBytes = 133694;
const wasmSha256 = ORIGINAL_WASM_SHA256;
const snapshot = new URL('../../reference/52618cae/client.js', import.meta.url);
const wasmSnapshot = new URL('../../reference/52618cae/client.wasm', import.meta.url);
let cachedWasmPatch = null;
const sha256 = (value) => createHash('sha256').update(value).digest('hex');
const edits = [
  {
    id: 'http-discovery-url',
    before: 'var n=y(h),q=a+112,t=y(q);',
    after: 'var n=window.__worldLocal.http(y(h)),q=a+112,t=y(q);',
    purpose: 'Rewrite only recovered discovery URLs before the original XMLHttpRequest.open.',
  },
  {
    id: 'websocket-url-before-validation',
    before: `${bridgeIds.websocketConstruct}:a=>{a=y(a);var b=new WebSocket(a);`,
    after: `${bridgeIds.websocketConstruct}:a=>{a=window.__worldLocal.socket(y(a));var b=new WebSocket(a);`,
    purpose:
      'Map the socket URL before construction and preserve the original hostname comparison.',
  },
  {
    id: 'startup-hostname',
    before: `${bridgeIds.startupHostname}:()=>R(location.hostname)`,
    after: `${bridgeIds.startupHostname}:()=>R("localhost")`,
    purpose:
      'Use the supported startup hostname while retaining the real page origin and Passkey RP ID.',
  },
  {
    id: 'pooled-offscreen-canvases',
    before:
      'case 0:let G=d(),I=d(),S=d(),B=c(),M;B&4?M=new OffscreenCanvas(I,S):(M=document.createElement("canvas"),M.width=I,M.height=S);const W=M.getContext("2d",{storage:B&1?"discardable":"persistent",\r\nalpha:!!(B&2),willReadFrequently:!1});x[G]=W;M.oncontextlost=function(){Ya();x[G]==W&&bc(G)};M.oncontextrestored=function(){Ya();x[G]==W&&cc(G)};break;case 1:let ha=d(),T=x[ha].canvas;T.oncontextlost=null;T.oncontextrestored=null;T.width=0;T.height=0;x[ha]=null;break;',
    after:
      'case 0:let G=d(),I=d(),S=d(),B=c();const W=window.__worldLocal.acquireCanvas(I,S,B),M=W.canvas;x[G]=W;M.oncontextlost=function(){Ya();x[G]==W&&bc(G)};M.oncontextrestored=function(){Ya();x[G]==W&&cc(G)};break;case 1:let ha=d();window.__worldLocal.releaseCanvas(x[ha]);x[ha]=null;break;',
    purpose:
      'Reuse short-lived exact-size 2D <canvas> surfaces across frames instead of destroying GPU textures on every case 1.',
  },
  {
    id: 'pooled-layer-canvases',
    before:
      'case 75:let wc=d(),xc=e(),yc=e(),Rh=d(),Sh=d(),ja=x[wc],Cb=document.createElement("canvas");Cb.width=Rh;Cb.height=\r\nSh;let ea=Cb.getContext("2d");ea.direction=ja.direction;ea.fillStyle=ja.fillStyle;ea.strokeStyle=ja.strokeStyle;ea.lineWidth=ja.lineWidth;ea.lineCap=ja.lineCap;ea.lineJoin=ja.lineJoin;ea.miterLimit=ja.miterLimit;ea.font=ja.font;ea.textAlign=ja.textAlign;ea.setLineDash(ja.getLineDash());ea.lineDashOffset=ja.lineDashOffset;ea.imageSmoothingEnabled=ja.imageSmoothingEnabled;let Ba=ja.getTransform();ea.setTransform(Ba.a,Ba.b,Ba.c,Ba.d,Ba.e-xc,Ba.f-yc);ea.cp6LayerParent=ja;ea.cp6LayerX=xc;ea.cp6LayerY=\r\nyc;x[wc]=ea;break;case 76:let zc=d(),xa=x[zc],Ja=xa.cp6LayerParent;x[zc]=Ja;xa.cp6LayerParent=null;Ja.save();Ja.setTransform(1,0,0,1,0,0);Ja.drawImage(xa.canvas,xa.cp6LayerX,xa.cp6LayerY);Ja.restore();xa.canvas.width=0;xa.canvas.height=0;break;',
    after:
      'case 75:let wc=d(),xc=e(),yc=e(),Rh=d(),Sh=d();x[wc]=window.__worldLocal.beginLayer(x[wc],xc,yc,Rh,Sh);break;case 76:let zc=d();x[zc]=window.__worldLocal.endLayer(x[zc]);break;',
    purpose:
      'Pool 64px-bucketed temporary opacity layers with strict sub-rect clipping and 9-arg drawImage blits to avoid per-frame D3D11/Skia texture churn.',
  },
];

export function adaptClient({ source = readFileSync(snapshot), wasm } = {}) {
  const bytes = Buffer.isBuffer(source) ? source : Buffer.from(source);
  if (bytes.length !== originalBytes || sha256(bytes) !== originalSha256) {
    throw new Error(`Unsupported client build; expected ${buildHash} (${originalSha256})`);
  }
  let derived = bytes.toString('utf8');
  const changes = [];
  for (const edit of edits) {
    const offset = derived.indexOf(edit.before);
    if (offset < 0 || derived.indexOf(edit.before, offset + edit.before.length) !== -1) {
      throw new Error(`Expected exactly one bridge match: ${edit.id}`);
    }
    const sourceOffset = bytes.indexOf(edit.before);
    changes.push({ ...edit, expectedMatches: 1, matches: 1, sourceUtf8Offset: sourceOffset });
    derived = derived.slice(0, offset) + edit.after + derived.slice(offset + edit.before.length);
  }
  let wasmPatch;
  if (wasm === undefined) {
    if (!cachedWasmPatch) {
      cachedWasmPatch = patchShopPricingWasm(readFileSync(wasmSnapshot));
    }
    wasmPatch = cachedWasmPatch;
  } else {
    wasmPatch = patchShopPricingWasm(wasm);
  }
  return {
    source: derived,
    wasm: wasmPatch.wasm,
    audit: {
      schemaVersion: 1,
      buildHash,
      kind: 'network-compatibility-only',
      original: {
        path: 'reference/52618cae/client.js',
        bytes: bytes.length,
        sha256: originalSha256,
      },
      derived: { bytes: Buffer.byteLength(derived), sha256: sha256(derived) },
      wasm: {
        changed: true,
        originalSha256: wasmSha256,
        sha256: wasmPatch.sha256,
        bytes: wasmPatch.bytes,
        edits: wasmPatch.edits,
      },
      changes,
      requiredCompanion: 'web/local.js',
      limitations: ['This adaptation does not implement or bypass any gameplay decoder.'],
    },
  };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const output = path.resolve(process.argv[2] || 'build/runtime');
  const { source, wasm, audit } = adaptClient();
  await mkdir(output, { recursive: true });
  await writeFile(path.join(output, 'client.js'), source);
  await writeFile(path.join(output, 'client.wasm'), wasm);
  await writeFile(
    path.join(output, 'client-adaptations.json'),
    JSON.stringify(audit, null, 2) + '\n',
  );
  console.log(`Adapted ${buildHash}: ${audit.derived.sha256} (wasm: ${audit.wasm.sha256})`);
}
