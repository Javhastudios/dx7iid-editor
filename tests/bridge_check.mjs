// Carga el editor web completo (sin tocar) con el puente del plugin en jsdom, simulando el lado
// C++ del plugin, y comprueba que todo lo que hace el editor pasa por el puente:
//   puertos y ajustes guardados, faders -> SysEx, automatización del DAW -> interfaz,
//   abrir/guardar archivos, MIDI de entrada, estado guardado en el proyecto.
//   node tests/bridge_check.mjs <ruta a protocol_dump>
import { readFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { JSDOM, VirtualConsole } from 'jsdom';

const dumpBin = process.argv[2];
if (!dumpBin) { console.error('uso: node tests/bridge_check.mjs <protocol_dump>'); process.exit(2); }

const html = readFileSync(new URL('../web/dx7iid-editor.html', import.meta.url), 'utf8');
const bridge = readFileSync(new URL('../web/bridge.js', import.meta.url), 'utf8');
const table = JSON.parse(execFileSync(dumpBin, ['table']).toString());

let failures = 0;
const fail = msg => { failures++; console.log('FALLO: ' + msg); };
const check = (cond, msg) => { if (!cond) fail(msg); else console.log('  ok  ' + msg); };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const hex = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join(' ');

// direcciones únicas y valores iniciales, como los manda el plugin
function addrsAndDefaults(overrides = {}) {
  const map = new Map();
  for (const d of table) {
    const key = `${d.g}/${d.h}/${d.p}`;
    const val = overrides[d.id] !== undefined ? overrides[d.id] : d.def;
    if (!map.has(key)) map.set(key, [d.g, d.h, d.p, d.bit >= 0 ? 0 : val]);
    if (d.bit >= 0 && val) map.get(key)[3] |= 1 << d.bit;
  }
  return { addrs: [...map.values()].map(a => a.slice(0, 3)), params: [...map.values()] };
}
const addrOf = id => { const d = table.find(x => x.id === id); return [d.g, d.h, d.p]; };
const pc = (dev, [g, h, p], v) => [0xF0, 0x43, 0x10 | dev, ((g & 0x1F) << 2) | (h & 3), p, v, 0xF7];

function startEditor(init) {
  const events = [];
  const listeners = new Map();
  const errors = [];
  const vc = new VirtualConsole();
  vc.on('jsdomError', e => errors.push(String(e && (e.stack || e.message) || e)));
  vc.on('error', (...a) => errors.push(a.join(' ')));

  const dispatch = (id, obj) => {
    const payload = JSON.parse(JSON.stringify(obj));
    for (const fn of (listeners.get(id) || [])) fn(payload);
  };

  const dom = new JSDOM(html, {
    runScripts: 'dangerously',
    pretendToBeVisual: true,
    virtualConsole: vc,
    beforeParse(win) {
      // lo que jsdom no trae y sí tiene el navegador del plugin
      const readAs = (blob, how) => new Promise((res, rej) => {
        const fr = new win.FileReader();
        fr.onload = () => res(fr.result); fr.onerror = rej;
        fr[how](blob);
      });
      win.Blob.prototype.arrayBuffer = function () { return readAs(this, 'readAsArrayBuffer'); };
      win.Blob.prototype.text = function () { return readAs(this, 'readAsText'); };
      let n = 0;
      win.URL.createObjectURL = () => 'blob:test/' + (++n);
      win.URL.revokeObjectURL = () => {};
      const ctx = new Proxy({}, { get: (t, k) => (k in t ? t[k] : () => ({ width: 0 })), set: (t, k, v) => { t[k] = v; return true; } });
      win.HTMLCanvasElement.prototype.getContext = () => ctx;

      // lado C++ simulado
      win.__JUCE__ = {
        backend: {
          addEventListener(id, fn) { if (!listeners.has(id)) listeners.set(id, []); listeners.get(id).push(fn); return [id, 0]; },
          removeEventListener() {},
          emitEvent(id, obj) {
            events.push({ id, payload: JSON.parse(JSON.stringify(obj)) });
            if (id === 'dx7.ready') setTimeout(() => dispatch('dx7.init', init), 0);
          }
        }
      };
      win.eval(bridge);
    }
  });
  return { dom, win: dom.window, doc: dom.window.document, events, dispatch, errors };
}

const of = (events, id) => events.filter(e => e.id === id);
const last = (events, id) => of(events, id).slice(-1)[0];
const ev = (win, name) => new win.Event(name, { bubbles: true });

// ============================================================================ 1ª apertura
console.log('Primera apertura (proyecto nuevo)');
const base = addrsAndDefaults();
const init1 = {
  outputs: [{ id: 'out-a', name: 'IAC A' }, { id: 'out-dx7', name: 'DX7 OUT' }],
  inputs: [{ id: 'in-a', name: 'IAC A' }, { id: 'in-dx7', name: 'DX7 IN' }],
  config: { outId: 'out-dx7', inId: 'in-dx7', kbdId: '', outChannel: 4, inChannel: 0, kbdChannel: 0, deviceNumber: 3 },
  state: '', params: base.params, addrs: base.addrs, options: { forwardNotes: true, recallOnLoad: false }
};
const A = startEditor(init1);
await sleep(300);
const $ = id => A.doc.getElementById(id);

check($('outPort').value === 'out-dx7', 'el puerto de salida guardado queda elegido');
check($('inPort').value === 'in-dx7', 'el puerto de entrada guardado queda elegido');
check($('deviceNumber').value === '3' && $('outChannel').value === '4', 'device number y canal guardados');
check($('kbdPort').value === '', 'teclado directo: ninguno');
const cfg = last(A.events, 'dx7.config');
check(cfg && cfg.payload.outId === 'out-dx7' && cfg.payload.deviceNumber === 3 && cfg.payload.outChannel === 4, 'el plugin recibe la configuración');
const opens = of(A.events, 'dx7.openInput');
check(opens.some(e => e.payload.id === 'in-dx7' && e.payload.open) && !opens.some(e => e.payload.id === 'in-a' && e.payload.open), 'solo se abre la entrada del sinte');
const snap1 = of(A.events, 'dx7.snapshot');
check(snap1.length === 1, 'proyecto nuevo: el plugin recibe una vez los valores del editor');
if (snap1.length) {
  const want = JSON.stringify(base.params.slice().sort());
  check(JSON.stringify(snap1[0].payload.values.slice().sort()) === want, 'los valores iniciales del editor y del plugin coinciden');
}
check(!!$('optForwardNotes') && $('optForwardNotes').checked && !$('optRecall').checked, 'opciones DAW visibles con su estado');
check(A.win.eval('STATE').midi.deviceNumber === 3, 'el editor usa el device number guardado');

// ---- fader -> SysEx
A.events.length = 0;
$('op1TL').value = '50';
$('op1TL').dispatchEvent(ev(A.win, 'input'));
const out1 = last(A.events, 'dx7.midiOut');
check(out1 && out1.payload.id === 'out-dx7' && hex(out1.payload.bytes) === hex(pc(3, addrOf('op1_TL'), 50)), 'mover OP1 OUT LEVEL manda su Parameter Change al puerto del sinte');

// ---- automatización del DAW -> interfaz
A.events.length = 0;
A.dispatch('dx7.params', { list: [
  [...addrOf('op3_TL'), 77], [...addrOf('perf_SPPT'), 72], [...addrOf('aced_PBR'), 9],
  [0, 1, 27, 63 & ~(1 << 3)], [...addrOf('ALS'), 5], [...addrOf('op2_PM'), 1]] });
await sleep(50);
check($('op3TL').value === '77' && A.win.eval('STATE').voice.op3.TL === 77, 'el DAW mueve OP3 OUT LEVEL en la interfaz');
check($('sppt').value === '72', 'el DAW mueve SPLIT POINT');
check($('aced_PBR').value === '9', 'el DAW mueve PITCH BEND RANGE');
check($('opMute3').textContent.trim() === 'OFF' && $('opMute1').textContent.trim() === 'ON', 'el DAW apaga OP3 (y OP1 sigue encendido)');
check($('alsVal').textContent === '06', 'el DAW cambia el algoritmo');
check($('op2PM1').classList.contains('hw-btn--active'), 'el DAW cambia FREQ MODE a FIXED');
check(of(A.events, 'dx7.midiOut').length === 0, 'lo que viene del DAW no se reenvía desde el editor (lo manda el plugin)');
check(of(A.events, 'dx7.snapshot').length === 0, 'ni se devuelve al DAW');

// ---- abrir un banco .syx con el diálogo del sistema
const W = A.win;
const voices = Array.from({ length: 32 }, (_, i) => {
  const v = W.initVoice();
  v.name = ('VOZ ' + (i + 1)).padEnd(10, ' ');
  for (let op = 1; op <= 6; op++) { v['op' + op].R1 = (i + op * 7) % 100; v['op' + op].TL = (i * 3 + op) % 100; }
  v.ALS = i % 32;
  return v;
});
const bank = Array.from(W.buildVoiceBankFile(voices, 3));
A.events.length = 0;
$('btnLoadSyx').click();
const openReq = last(A.events, 'dx7.openFile');
check(openReq && openReq.payload.accept === '.syx', 'LOAD .SYX abre el diálogo de archivos del sistema');
A.dispatch('dx7.fileOpened', { reqId: openReq.payload.reqId, name: 'banco.syx', bytes: bank });
await sleep(100);
check(W.eval('STATE').library[0] && W.eval('STATE').library[0].name.trim() === 'VOZ 1' && W.eval('STATE').library[31].name.trim() === 'VOZ 32', 'el banco se carga en la librería');
check(/PASS/.test($('libStatus').textContent), 'el editor confirma el banco byte a byte (' + $('libStatus').textContent.slice(0, 60) + '...)');

// ---- elegir un sonido de la librería
A.events.length = 0;
A.doc.querySelectorAll('#libGrid .lib-slot')[4].click();
await sleep(400);
const snap2 = last(A.events, 'dx7.snapshot');
check(snap2 && snap2.payload.name.trim() === 'VOZ 5', 'al elegir un sonido el DAW recibe sus valores');
if (snap2) {
  const get = id => { const a = addrOf(id); const t = snap2.payload.values.find(x => x[0] === a[0] && x[1] === a[1] && x[2] === a[2]); return t && t[3]; };
  check(get('op2_R1') === voices[4].op2.R1 && get('op6_TL') === voices[4].op6.TL && get('ALS') === voices[4].ALS, 'con los valores correctos');
}
const sent = of(A.events, 'dx7.midiOut').map(e => e.payload.bytes);
check(sent.some(b => b[0] === 0xC4 && b[1] === 4), 'manda el Program Change en el canal OUT');
check(sent.some(b => b[0] === 0xF0 && b[3] === 0x00 && b.length === 163), 'y el volcado de la voz');
check(sent.some(b => b[0] === 0xF0 && b[3] === 0x05 && b.length === 57), 'y el volcado ACED');

// ---- guardar archivos
A.events.length = 0;
$('btnSaveBlock1').click();
await sleep(100);
const save = last(A.events, 'dx7.saveFile');
check(save && save.payload.name === 'dx7iid_block1-32.syx' && save.payload.bytes.length === 4104, 'SAVE BLOCK abre el diálogo de guardar con el .syx de 4104 bytes');
check(save && hex(save.payload.bytes.slice(0, 6)) === hex(bank.slice(0, 6)), 'con la cabecera correcta');
A.events.length = 0;
$('btnExportVoiceJson').click();
await sleep(100);
const js = last(A.events, 'dx7.saveFile');
let parsedJson = null;
try { parsedJson = JSON.parse(Buffer.from(js.payload.bytes).toString('utf8')); } catch (e) {}
check(js && js.payload.name.endsWith('.json') && parsedJson && parsedJson.format === 'DX7IID_VOICE_PRESET_V1', 'EXPORT JSON también');

// ---- MIDI que llega del sinte
const fromSynth = W.initVoice();
fromSynth.name = 'FROM SYNTH';
fromSynth.op1.TL = 42;
W.eval('STATE').midi.deviceNumber = 3;
const dump = Array.from(W.buildVoiceEditBufferDump(fromSynth));
A.events.length = 0;
A.dispatch('dx7.midiIn', { list: [{ id: 'in-dx7', bytes: dump }] });
await sleep(100);
check(W.eval('STATE').voice.name === 'FROM SYNTH' && $('op1TL').value === '42', 'un volcado que llega del sinte se carga en el editor');
const snap3 = last(A.events, 'dx7.snapshot');
check(snap3 && snap3.payload.name === 'FROM SYNTH', 'y el DAW recibe sus valores');
check(of(A.events, 'dx7.midiOut').some(e => hex(e.payload.bytes) === 'f0 43 23 05 f7'), 'y el editor pide su parte ACED al sinte');

// ---- estado guardado en el proyecto
await sleep(1200);
const st = last(A.events, 'dx7.state');
check(!!st, 'el estado del editor se guarda en el proyecto');
check(A.errors.length === 0, 'sin errores de JavaScript' + (A.errors.length ? ': ' + A.errors[0] : ''));

// ============================================================================ reabrir el proyecto
console.log('Reabrir el proyecto (estado guardado + automatización)');
const p2 = addrsAndDefaults();
// el DAW tiene OP1 OUT LEVEL en 11 (automatización), distinto de lo guardado
p2.params.forEach(t => { const a = addrOf('op1_TL'); if (t[0] === a[0] && t[1] === a[1] && t[2] === a[2]) t[3] = 11; });
const B = startEditor({ ...init1, state: st ? st.payload.json : '', params: p2.params });
await sleep(300);
const $b = id => B.doc.getElementById(id);
check(B.win.eval('STATE').library[4] && B.win.eval('STATE').library[4].name.trim() === 'VOZ 5', 'la librería vuelve');
check(B.doc.querySelectorAll('#libGrid .lib-slot')[0].textContent.includes('VOZ 1'), 'y se ve en la rejilla');
check(B.win.eval('STATE').voice.name === 'FROM SYNTH', 'la voz vuelve');
check($b('op1TL').value === '11', 'el valor del DAW manda sobre lo guardado');
check(of(B.events, 'dx7.snapshot').length === 0, 'al reabrir no se pisan los parámetros del DAW');
check(of(B.events, 'dx7.midiOut').length === 0, 'al reabrir no se manda nada al sinte desde el editor');
check(B.errors.length === 0, 'sin errores de JavaScript' + (B.errors.length ? ': ' + B.errors[0] : ''));

A.win.close(); B.win.close();
if (failures) { console.log(`\n${failures} fallos`); process.exit(1); }
console.log('\nEl puente funciona con el editor web.');
process.exit(0);
