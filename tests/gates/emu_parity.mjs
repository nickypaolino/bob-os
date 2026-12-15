// Web-emu side of the emu/host PCM parity gate. Loads the core as shipped to the browser simulator (an .rfm1 =
// WebAssembly module behind the fm1core ABI, port/rfm1/rfm1.c), plays the fixed song of tests/gates/emu_song.h,
// and prints one line per segment: "<name> <fnv1a-64 of the int16 PCM>". emu_ref.c prints the same from the host
// build of core/*.c; run_gates.sh diffs the two.
//   node emu_parity.mjs [path/to/h1.rfm1]
import fs from 'node:fs';

const path = process.argv[2] || new URL('../../dist/h1.rfm1', import.meta.url).pathname;
const bytes = fs.readFileSync(path);
const mod = new WebAssembly.Module(bytes);
const imports = {};
for (const i of WebAssembly.Module.imports(mod)) {
  imports[i.module] ??= {};
  imports[i.module][i.name] = (..._a) => 0;                 // WASI stubs: the core uses none at run time
}
const inst = new WebAssembly.Instance(mod, imports);
const x = inst.exports;
const mem = () => new Uint8Array(x.memory.buffer);

function fnv64(i16) {                                       // over the little-endian bytes
  let h = 0xcbf29ce484222325n;
  const b = new Uint8Array(i16.buffer, i16.byteOffset, i16.byteLength);
  for (let i = 0; i < b.length; i++) { h ^= BigInt(b[i]); h = (h * 0x100000001b3n) & 0xffffffffffffffffn; }
  return h.toString(16).padStart(16, '0');
}

x.rfm1_options(0, 1, 0, 1);
x.rfm1_init(0);
const CHUNK = 512, buf = x.rfm1_alloc(CHUNK * 4);

function midi(status, d1, d2) {                              // a USB-MIDI event packet: cable/CIN, status, d1, d2
  x.rfm1_midi_in(((status >> 4) & 0xf) | (status << 8) | (d1 << 16) | (d2 << 24));
}
function render(frames) {
  const out = new Int16Array(frames * 2);
  for (let done = 0; done < frames; done += CHUNK) {
    const n = Math.min(CHUNK, frames - done);
    x.rfm1_audio(buf, n);
    out.set(new Int16Array(x.memory.buffer, buf, n * 2), done * 2);
  }
  return out;
}

// ---- the song (same list in emu_song.h) ----
const SONG = [
  // [name, inst, algo, notes[], vel, hold_frames, tail_frames]
];
const src = fs.readFileSync(new URL('./emu_song.h', import.meta.url), 'utf8');
for (const m of src.matchAll(/SONG\((\d+),\s*(\d+),\s*\(([^)]*)\),\s*(\d+),\s*(\d+),\s*(\d+)\)/g))
  SONG.push([+m[1], +m[2], m[3].split(',').map(s => +s.trim()), +m[4], +m[5], +m[6]]);

let n = 0;
for (const [inst, algo, notes, vel, hold, tail] of SONG) {
  x.rfm1_sim1_ctl_set(2, inst);                              // roles: 0 SELECT, 1 ALGORITHM, 2 PRESETS
  x.rfm1_sim1_ctl_set(1, algo);
  for (const k of notes) midi(0x90, k, vel);
  const a = render(hold);
  for (const k of notes) midi(0x80, k, 0);
  if (process.env.EMU_DUMP && n === 0) { let pk = 0; for (const v of a) pk = Math.max(pk, Math.abs(v)); { let sm = 0; for (let z = 0; z < a.length; z++) sm += a[z] * (z % 7 + 1); console.log(`dump sum=${sm}`); } console.log(`dump peak=${pk} s[1000..1003]=${a[2000]} ${a[2001]} ${a[2002]} ${a[2003]}`); }
  const b = render(tail);
  console.log(`seg${String(n++).padStart(3, '0')} inst=${inst} algo=${algo} ${fnv64(a)} ${fnv64(b)}`);
}
