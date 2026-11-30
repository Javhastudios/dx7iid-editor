// Compara la tabla de parámetros y los mensajes del plugin (Source/Dx7Protocol.h) con las
// funciones del editor web original (web/dx7iid-editor.html).
//   node tests/protocol_check.mjs <ruta a protocol_dump>
import { readFileSync, writeFileSync, mkdtempSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import vm from 'node:vm';

const dumpBin = process.argv[2];
if (!dumpBin) { console.error('uso: node tests/protocol_check.mjs <protocol_dump>'); process.exit(2); }

const html = readFileSync(new URL('../web/dx7iid-editor.html', import.meta.url), 'utf8');
const script = html.slice(html.indexOf('<script>') + 8, html.lastIndexOf('</script>'));

// Solo las definiciones (hasta el cableado de la interfaz) + las funciones de volcado
const defsEnd = script.indexOf('/* =========================================================================\n   UI WIRING');
if (defsEnd < 0) throw new Error('no encuentro el bloque UI WIRING');
const fn = name => {
  const start = script.indexOf('function ' + name + '(');
  if (start < 0) throw new Error('no encuentro ' + name);
  let depth = 0, i = script.indexOf('{', start);
  for (; i < script.length; i++) {
    if (script[i] === '{') depth++;
    else if (script[i] === '}') { depth--; if (depth === 0) break; }
  }
  return script.slice(start, i + 1);
};
const constDef = name => {
  const m = script.match(new RegExp('const ' + name + ' = [^;]*;', 's'));
  if (!m) throw new Error('no encuentro ' + name);
  return m[0];
};
const code = script.slice(0, defsEnd) + '\n' +
  [fn('buildVoiceEditBufferDump'), fn('parseVoiceEditBufferDump'), fn('initPerformance'), constDef('FADER_MAX')].join('\n') +
  '\nthis.__x = {STATE, OP_PARAM_ORDER, GLOBAL_PARAM_ORDER, PCED_ORDER, ACED_FIELDS, FADER_MAX, vcedAddrForOpParam, vcedAddrForGlobalParam, acedOpScmP, acedOpAmsP, buildParamChangeSysEx, buildVoiceEditBufferDump, buildSupplementEditBufferDump, parseVoiceEditBufferDump, parseSupplementEditBufferDump, initVoice, initAced, initPerformance};';

const ctx = vm.createContext({ document: {}, console });
vm.runInContext(code, ctx);
const W = ctx.__x;

const table = JSON.parse(execFileSync(dumpBin, ['table']).toString());
let failures = 0;
const fail = msg => { failures++; console.log('FALLO: ' + msg); };
const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);

// ----------------------------------------------------------------- rangos sacados del HTML
const attr = (id, a) => {
  const m = html.match(new RegExp('<input[^>]*id="' + id + '"[^>]*>'));
  if (!m) return undefined;
  const v = m[0].match(new RegExp(a + '="(-?\\d+)"'));
  return v ? parseInt(v[1]) : undefined;
};
const optionCount = id => {
  const m = html.match(new RegExp('<select id="' + id + '"[^>]*>([\\s\\S]*?)</select>'));
  return m ? (m[1].match(/<option/g) || []).length : undefined;
};
const htmlRange = { ALS: [0, attr('alsSelect', 'max')], FBL: [0, attr('fblInput', 'max')] };
for (const id of ['lfs', 'lfd', 'lpmd', 'lamd', 'lpms', 'trnp']) htmlRange[id.toUpperCase()] = [attr(id, 'min'), attr(id, 'max')];
const perfInputs = { SPPT: 'sppt', DDTN: 'ddtn', NSFTA: 'nsfta', NSFTB: 'nsftb', BLNC: 'blnc', TVLM: 'tvlm', MCTB: 'mctb', MCKY: 'mcky', SPRNG: 'sprng', PANRNG: 'panrng' };
const perfSelects = { PLMD: 'plmd', MCSW: 'mcsw', SFSW: 'sfsw', FSAS: 'fsas', FSW: 'fsw', PNMD: 'pnmd', PANASN: 'panasn' };

// ----------------------------------------------------------------- dirección, valor por defecto y rango de cada parámetro según el editor
const voice = W.initVoice();
const aced = W.initAced();
const perf = W.initPerformance();
const expected = {}; // id -> {g,h,p,def,max}

for (let op = 1; op <= 6; op++) {
  W.OP_PARAM_ORDER.forEach((key, idx) => {
    const a = W.vcedAddrForOpParam(op - 1, idx);
    const max = /^[RL][1-4]$/.test(key) ? 99 : (key === 'PM' ? 1 : W.FADER_MAX[key]);
    expected[`op${op}_${key}`] = { g: a.g, h: a.h, p: a.p, def: voice['op' + op][key], max };
  });
  expected[`op${op}_ON`] = { g: 0, h: 1, p: 27, def: 1, max: 1 };
  expected[`op${op}_SCM`] = { g: 6, h: 0, p: W.acedOpScmP(op - 1), def: aced.opSCM[op - 1], max: 1 };
  expected[`op${op}_AMS2`] = { g: 6, h: 0, p: W.acedOpAmsP(op - 1), def: aced.opAMS2[op - 1], max: attr('acedAms0', 'max') ?? 7 };
}
const globalMax = { PR1: 99, PR2: 99, PR3: 99, PR4: 99, PL1: 99, PL2: 99, PL3: 99, PL4: 99, OPI: 1, LFKS: 1, LFW: 5 };
for (const key of W.GLOBAL_PARAM_ORDER) {
  const a = W.vcedAddrForGlobalParam(key);
  expected[key] = { g: a.g, h: a.h, p: a.p, def: voice[key], max: htmlRange[key] ? htmlRange[key][1] : globalMax[key] };
}
// PEGR y PMOD se mandan con números fijos en el editor: se comprueba que siguen ahí
if (!/buildParamChangeSysEx\(STATE\.midi\.deviceNumber, 6, 0, 12, i\)/.test(script)) fail('PEGR ya no es g=6 h=0 p=12 en el editor');
if (!/buildParamChangeSysEx\(STATE\.midi\.deviceNumber, 6, 0, 15, STATE\.voice\.aced\.PMOD\)/.test(script)) fail('PMOD ya no es g=6 h=0 p=15 en el editor');
if (!/buildParamChangeSysEx\(STATE\.midi\.deviceNumber, 0, 1, 27, targetMask\)/.test(script)) fail('OPE ya no es g=0 h=1 p=27 en el editor');
expected.aced_PEGR = { g: 6, h: 0, p: 12, def: voice.PEGR, max: 3 };
expected.aced_PMOD = { g: 6, h: 0, p: 15, def: aced.PMOD, max: 3 };
for (const key in W.ACED_FIELDS) {
  const f = W.ACED_FIELDS[key];
  expected['aced_' + key] = { g: 6, h: 0, p: f.p, def: f.def, max: f.max };
}
for (const key of W.PCED_ORDER) {
  const id = 'perf_' + key;
  let max;
  if (perfInputs[key]) max = attr(perfInputs[key], 'max');
  else if (perfSelects[key]) max = optionCount(perfSelects[key]) - 1;
  else if (key === 'VNMA' || key === 'VNMB') max = 127;
  else if (/^PNEG[RL]\d$/.test(key)) max = 99;
  expected[id] = { g: 6, h: 1, p: W.PCED_ORDER.indexOf(key), def: perf[key], max };
}

const seen = new Set();
for (const d of table) {
  seen.add(d.id);
  const e = expected[d.id];
  if (!e) { fail(`${d.id}: no existe en el editor web`); continue; }
  if (d.g !== e.g || d.h !== e.h || d.p !== e.p) fail(`${d.id}: dirección ${d.g}/${d.h}/${d.p}, el editor usa ${e.g}/${e.h}/${e.p}`);
  if (d.def !== e.def) fail(`${d.id}: valor inicial ${d.def}, el editor usa ${e.def}`);
  if (e.max !== undefined && d.max !== e.max) fail(`${d.id}: máximo ${d.max}, el editor usa ${e.max}`);
  if (d.labels.length && d.labels.length !== d.max - d.min + 1) fail(`${d.id}: ${d.labels.length} nombres para ${d.max - d.min + 1} valores`);
}
const skipped = Object.keys(expected).filter(k => !seen.has(k));
const expectedSkips = ['perf_FDMP', 'perf_CSLD1', 'perf_CSLD2', 'perf_CSSW'];
for (const k of skipped) if (!expectedSkips.includes(k)) fail(`${k}: está en el editor pero no en el plugin`);
console.log(`Tabla: ${table.length} parámetros comparados (sin control en el editor, no expuestos: ${skipped.join(', ')})`);

// Nombres que ve el usuario, comparados con los del editor
const showCheck = (id, v, want) => {
  const d = table.find(x => x.id === id);
  const got = d.shown[v - d.min];
  if (got !== want) fail(`${id}=${v}: el DAW muestra "${got}", el editor "${want}"`);
};
const bpNames = (() => { const n = ['A','A#','B','C','C#','D','D#','E','F','F#','G','G#']; return i => n[i % 12] + Math.floor((i + 9) / 12); })();
for (const v of [0, 3, 39, 60, 99]) showCheck('op1_BP', v, bpNames(v));
showCheck('op1_PD', 0, '-7'); showCheck('op1_PD', 14, '+7');
showCheck('ALS', 0, '1'); showCheck('ALS', 31, '32');

// ----------------------------------------------------------------- mensajes: voces al azar
let seed = 12345;
const rnd = n => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed % n; };
const dir = mkdtempSync(join(tmpdir(), 'dx7-'));

for (let round = 0; round < 25; round++) {
  const v = W.initVoice();
  for (let op = 1; op <= 6; op++) for (const key of W.OP_PARAM_ORDER) v['op' + op][key] = rnd(expected[`op${op}_${key}`].max + 1);
  for (const key of W.GLOBAL_PARAM_ORDER) v[key] = rnd(expected[key].max + 1);
  v.name = Array.from({ length: 10 }, () => String.fromCharCode(32 + rnd(95))).join('');
  const a = W.initAced();
  for (let i = 0; i < 6; i++) { a.opSCM[i] = rnd(2); a.opAMS2[i] = rnd(8); }
  a.PMOD = rnd(4);
  for (const key in W.ACED_FIELDS) a[key] = rnd(W.ACED_FIELDS[key].max + 1);
  v.PEGR = rnd(4); a.PEGR = v.PEGR; // el volcado del editor lee aced.PEGR
  v.aced = a;
  const device = rnd(16);
  W.STATE.midi.deviceNumber = device;

  // valor de cada dirección según el objeto del editor
  const lines = [`name ${v.name}`, `device ${device}`];
  const valueOf = id => {
    let m;
    if ((m = id.match(/^op(\d)_(SCM|AMS2|ON)$/))) {
      const op = +m[1];
      if (m[2] === 'SCM') return a.opSCM[op - 1];
      if (m[2] === 'AMS2') return a.opAMS2[op - 1];
      return 1;
    }
    if ((m = id.match(/^op(\d)_(\w+)$/))) return v['op' + m[1]][m[2]];
    if (id.startsWith('aced_')) { const k = id.slice(5); return k === 'PEGR' ? v.PEGR : a[k]; }
    if (id.startsWith('perf_')) return rnd(expected[id].max + 1);
    return v[id];
  };
  const pcs = [];
  for (const d of table) {
    if (d.bit >= 0) continue;
    const val = valueOf(d.id);
    lines.push(`${d.g} ${d.h} ${d.p} ${val}`);
    pcs.push({ d, val });
  }
  const file = join(dir, `v${round}.txt`);
  writeFileSync(file, lines.join('\n') + '\n');
  const out = execFileSync(dumpBin, ['dumps', file]).toString().trim().split('\n');
  const hex = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join(' ');

  const cppVoice = out.find(l => l.startsWith('voice ')).slice(6);
  const cppSupp = out.find(l => l.startsWith('supp ')).slice(5);
  if (cppVoice !== hex(W.buildVoiceEditBufferDump(v))) fail(`ronda ${round}: el volcado de voz no coincide`);
  if (cppSupp !== hex(W.buildSupplementEditBufferDump(v))) fail(`ronda ${round}: el volcado ACED no coincide`);

  // el volcado del plugin, leído por el editor, da la misma voz
  const bytes = cppVoice.split(' ').map(x => parseInt(x, 16));
  const parsed = W.parseVoiceEditBufferDump(bytes.slice(6, 6 + 155));
  for (let op = 1; op <= 6; op++) if (!eq(parsed['op' + op], v['op' + op])) fail(`ronda ${round}: OP${op} no vuelve igual`);
  if (parsed.name !== v.name) fail(`ronda ${round}: el nombre no vuelve igual`);
  const sBytes = cppSupp.split(' ').map(x => parseInt(x, 16));
  const sParsed = W.parseSupplementEditBufferDump(sBytes.slice(6, 6 + 49));
  for (const key in W.ACED_FIELDS) if (sParsed[key] !== a[key]) fail(`ronda ${round}: ACED ${key} no vuelve igual`);

  // cada Parameter Change, igual que lo construye el editor
  const pcLines = out.filter(l => l.startsWith('pc '));
  pcs.forEach(({ d, val }, i) => {
    const want = hex(W.buildParamChangeSysEx(device, d.g, d.h, d.p, val));
    const got = pcLines[i].split(' ').slice(5).join(' ');
    if (got !== want) fail(`ronda ${round}: ${d.id} manda ${got}, el editor ${want}`);
  });
}
console.log('Mensajes: 25 voces al azar (volcado de voz, volcado ACED y ' + table.filter(d => d.bit < 0).length + ' Parameter Change por voz)');

if (failures) { console.log(`\n${failures} diferencias`); process.exit(1); }
console.log('\nTodo coincide con el editor web.');
