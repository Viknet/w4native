// SPDX-License-Identifier: ISC
// Prints what `spec-runner --invoke-all FILE.wasm` prints, using V8 (Node):
// every exported function called in export order with fixed arguments, then
// exported globals and a hash of the memory. scripts/fuzz-diff.sh compares.
import { readFileSync } from 'node:fs';

const out = [];
const hex = name => Buffer.from(name, 'utf8').toString('hex');
const bits32 = (t, v) => {
  if (t === 'f32') { const b = new DataView(new ArrayBuffer(4)); b.setFloat32(0, v, true); return b.getUint32(0, true).toString(16).padStart(8, '0'); }
  return (v >>> 0).toString(16).padStart(8, '0');
};
const bits64 = (t, v) => {
  const b = new DataView(new ArrayBuffer(8));
  if (t === 'f64') b.setFloat64(0, v, true); else b.setBigUint64(0, BigInt.asUintN(64, v), true);
  return b.getBigUint64(0, true).toString(16).padStart(16, '0');
};
// NaN payloads don't survive JavaScript numbers: any NaN prints as "nan".
const show = (t, v) => ((t === 'f32' || t === 'f64') && Number.isNaN(v)) ? 'nan'
  : (t === 'i32' || t === 'f32') ? bits32(t, v)
  : (t === 'i64' || t === 'f64') ? bits64(t, v) : (v === null ? 'null' : 'ref');

let mod;
try { mod = new WebAssembly.Module(readFileSync(process.argv[2])); } catch { console.log('load error'); process.exit(0); }
// Signatures, from the binary (the JS API doesn't expose them).
const sigs = signatures(readFileSync(process.argv[2]));
let inst;
try { inst = new WebAssembly.Instance(mod, {}); }
catch (e) { if (e instanceof WebAssembly.RuntimeError) { out.push('start: trap'); } else { console.log('load error'); process.exit(0); } }
if (inst) {
  for (const exp of WebAssembly.Module.exports(mod)) {
    if (exp.kind !== 'function') continue;
    const sig = sigs.exportSig(exp.name);
    const args = sig.params.map(t => t === 'i32' ? 1 : t === 'i64' ? 2n : t === 'f32' ? 3.5 : t === 'f64' ? 4.25 : null);
    let r;
    try { r = inst.exports[exp.name](...args); }
    catch (e) { out.push(`${hex(exp.name)}: ${e instanceof RangeError ? 'exhaustion' : 'trap'}`); continue; }
    const rs = sig.results.length === 1 ? [r] : sig.results.length === 0 ? [] : r;
    out.push(`${hex(exp.name)}:` + sig.results.map((t, i) => ' ' + show(t, rs[i])).join(''));
  }
  for (const exp of WebAssembly.Module.exports(mod)) {
    if (exp.kind === 'global') {
      const g = inst.exports[exp.name];
      out.push(`global ${hex(exp.name)}: ${show(sigs.exportGlobalType(exp.name), g.value)}`);   // same spacing as the runner
    } else if (exp.kind === 'memory') {
      const m = new Uint8Array(inst.exports[exp.name].buffer);
      let h = 0xcbf29ce484222325n;
      for (const x of m) h = ((h ^ BigInt(x)) * 0x100000001b3n) & 0xffffffffffffffffn;
      out.push(`memory ${hex(exp.name)}: ${m.length / 65536} pages, ${h.toString(16).padStart(16, '0')}`);
    }
  }
}
if (out.length) console.log(out.join('\n'));

// --- a minimal reader for types, function/global declarations and exports ---
function signatures(bytes) {
  let p = 8;
  const u = () => { let r = 0n, s = 0n, b; do { b = bytes[p++]; r |= BigInt(b & 0x7f) << s; s += 7n; } while (b & 0x80); return Number(r); };
  const vt = b => ({ 0x7f: 'i32', 0x7e: 'i64', 0x7d: 'f32', 0x7c: 'f64', 0x70: 'funcref', 0x6f: 'externref' })[b] || '?';
  const types = [], funcs = [], globals = [], exports = {};
  const skipLimits = () => { const f = bytes[p++]; u(); if (f & 1) u(); };
  const skipExpr = () => { // constant expressions: skip to the end opcode
    for (;;) { const op = bytes[p++]; if (op === 0x0b) return;
      if (op === 0x41 || op === 0x42 || op === 0x23 || op === 0xd2) { while (bytes[p++] & 0x80); }
      else if (op === 0x43) p += 4; else if (op === 0x44) p += 8; else if (op === 0xd0) p++; } };
  while (p < bytes.length) {
    const id = bytes[p++], size = u(), end = p + size;
    if (id === 1) { for (let n = u(); n--;) { p++; const pa = []; for (let k = u(); k--;) pa.push(vt(bytes[p++])); const re = []; for (let k = u(); k--;) re.push(vt(bytes[p++])); types.push({ params: pa, results: re }); } }
    else if (id === 2) { for (let n = u(); n--;) { p += u(); p += u(); const kind = bytes[p++];
        if (kind === 0) funcs.push(u()); else if (kind === 1) { p++; skipLimits(); } else if (kind === 2) skipLimits(); else { globals.push(vt(bytes[p++])); p++; } } }
    else if (id === 3) { for (let n = u(); n--;) funcs.push(u()); }
    else if (id === 6) { for (let n = u(); n--;) { globals.push(vt(bytes[p++])); p++; skipExpr(); } }
    else if (id === 7) { for (let n = u(); n--;) { const len = u(); const name = new TextDecoder().decode(bytes.slice(p, p + len)); p += len; const kind = bytes[p++]; exports[name] = { kind, index: u() }; } }
    p = end;
  }
  return {
    exportSig: name => types[funcs[exports[name].index]],
    exportGlobalType: name => globals[exports[name].index],
  };
}
