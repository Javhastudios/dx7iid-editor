// Puente entre el editor web (dx7iid-editor.html, sin modificar) y el plugin.
// Se inyecta antes de que cargue la página. Hace tres cosas:
//   1. Sustituye a Web MIDI: los puertos son los del ordenador, abiertos por el plugin.
//   2. Sustituye a los diálogos de abrir/guardar archivo del navegador por los del sistema.
//   3. Mantiene sincronizados el editor y los parámetros del DAW (automatización), y guarda
//      el estado del editor en el proyecto.
(function () {
  'use strict';
  const J = window.__JUCE__;
  if (!J || !J.backend) return;
  const backend = J.backend;
  const emit = (id, obj) => backend.emitEvent(id, obj === undefined ? {} : obj);
  const on = (id, fn) => backend.addEventListener(id, fn);

  // ---------------------------------------------------------------- datos iniciales del plugin
  let initData = null;
  const initWaiters = [];
  const whenInit = () => new Promise(res => { if (initData) res(initData); else initWaiters.push(res); });
  on('dx7.init', d => {
    initData = d;
    initWaiters.splice(0).forEach(f => f(d));
  });

  // ---------------------------------------------------------------- 1. Web MIDI simulado
  const inputsMap = new Map();
  const outputsMap = new Map();

  function makeOutput(p) {
    return {
      id: p.id, name: p.name, manufacturer: '', version: '', type: 'output',
      state: 'connected', connection: 'open',
      send(bytes) { emit('dx7.midiOut', { id: p.id, bytes: Array.from(bytes, b => b & 0xFF) }); },
      open() { return Promise.resolve(this); },
      close() { return Promise.resolve(this); },
      clear() {}
    };
  }

  function makeInput(p) {
    let handler = null;
    const port = {
      id: p.id, name: p.name, manufacturer: '', version: '', type: 'input',
      state: 'connected', connection: 'open',
      open() { return Promise.resolve(this); },
      close() { return Promise.resolve(this); },
      addEventListener() {}, removeEventListener() {}
    };
    Object.defineProperty(port, 'onmidimessage', {
      get() { return handler; },
      set(fn) {
        const was = !!handler;
        handler = typeof fn === 'function' ? fn : null;
        if (was !== !!handler) emit('dx7.openInput', { id: p.id, open: !!handler });
      }
    });
    return port;
  }

  function orderedFirst(list, firstId) {
    const out = list.slice();
    const i = out.findIndex(p => p.id === firstId);
    if (i > 0) out.unshift(out.splice(i, 1)[0]);
    return out;
  }

  on('dx7.midiIn', d => {
    for (const m of (d.list || [])) {
      const port = inputsMap.get(m.id);
      if (port && port.onmidimessage) {
        try { port.onmidimessage({ data: new Uint8Array(m.bytes), receivedTime: performance.now(), target: port }); }
        catch (e) { console.error(e); }
      }
    }
  });

  const fakeRequestMIDIAccess = function () {
    return whenInit().then(d => {
      const cfg = d.config || {};
      inputsMap.clear(); outputsMap.clear();
      // El puerto guardado en el proyecto va primero: el editor elige el primero por defecto.
      for (const p of orderedFirst(d.outputs || [], cfg.outId)) outputsMap.set(p.id, makeOutput(p));
      for (const p of orderedFirst(d.inputs || [], cfg.inId)) inputsMap.set(p.id, makeInput(p));
      return { inputs: inputsMap, outputs: outputsMap, sysexEnabled: true, onstatechange: null,
               addEventListener() {}, removeEventListener() {} };
    });
  };
  try {
    Object.defineProperty(Navigator.prototype, 'requestMIDIAccess', { configurable: true, writable: true, value: fakeRequestMIDIAccess });
  } catch (e) {}
  try { navigator.requestMIDIAccess = fakeRequestMIDIAccess; } catch (e) {}

  // ---------------------------------------------------------------- 2. archivos
  // macOS antiguos (WebKit < 14) no tienen Blob.arrayBuffer/text, que usa el editor
  const readBlob = (blob, how) => new Promise((res, rej) => {
    const fr = new FileReader();
    fr.onload = () => res(fr.result);
    fr.onerror = () => rej(fr.error);
    fr[how](blob);
  });
  if (!Blob.prototype.arrayBuffer) Blob.prototype.arrayBuffer = function () { return readBlob(this, 'readAsArrayBuffer'); };
  if (!Blob.prototype.text) Blob.prototype.text = function () { return readBlob(this, 'readAsText'); };

  let fileReq = 0;
  const pendingInputs = new Map();
  const origInputClick = HTMLInputElement.prototype.click;
  HTMLInputElement.prototype.click = function () {
    if (this.type !== 'file') return origInputClick.call(this);
    const reqId = ++fileReq;
    pendingInputs.set(reqId, this);
    emit('dx7.openFile', { reqId, accept: this.accept || '' });
  };
  on('dx7.fileOpened', d => {
    const input = pendingInputs.get(d.reqId);
    pendingInputs.delete(d.reqId);
    if (!input || !d.bytes) return;
    const file = new File([new Uint8Array(d.bytes)], d.name || 'file');
    Object.defineProperty(input, 'files', { configurable: true, get: () => [file] });
    try { input.dispatchEvent(new Event('change')); }
    finally { setTimeout(() => { delete input.files; }, 0); }
  });

  const blobs = new Map();
  let blobCounter = 0;
  const origCreate = typeof URL.createObjectURL === 'function' ? URL.createObjectURL.bind(URL) : null;
  URL.createObjectURL = function (obj) {
    const url = origCreate ? origCreate(obj) : 'blob:dx7/' + (++blobCounter);
    if (obj instanceof Blob) blobs.set(url, obj);
    return url;
  };
  const origAnchorClick = HTMLAnchorElement.prototype.click;
  HTMLAnchorElement.prototype.click = function () {
    const href = this.href;
    if (this.download && blobs.has(href)) {
      const blob = blobs.get(href);
      blobs.delete(href);
      const name = this.download;
      blob.arrayBuffer().then(ab => emit('dx7.saveFile', { name, bytes: Array.from(new Uint8Array(ab)) }));
      return;
    }
    return origAnchorClick.call(this);
  };

  // Enlaces externos (logo): al navegador del sistema.
  document.addEventListener('click', e => {
    const a = e.target && e.target.closest ? e.target.closest('a[href]') : null;
    if (!a || a.download) return;
    if (/^https?:/i.test(a.getAttribute('href') || '')) {
      e.preventDefault();
      emit('dx7.openUrl', { url: a.href });
    }
  }, true);

  // ---------------------------------------------------------------- 3. sincronía con el DAW
  // Todo esto usa las variables y funciones globales del editor (STATE, loadVoiceToUI...),
  // así que se prepara cuando la página ya ha arrancado.
  let quiet = 0;         // > 0: cambios que vienen del DAW o de restaurar (no se reenvían)
  let snapshotTimer = null;

  function acedKeyByP(p) {
    for (const k in ACED_FIELDS) if (ACED_FIELDS[k].p === p) return k;
    return null;
  }

  // Valor actual del editor para una dirección g/h/p del sinte (undefined si no es un parámetro)
  function getByAddr(g, h, p) {
    const v = STATE.voice;
    if (g === 0) {
      const L = h * 128 + p;
      if (L < 126) return v['op' + (6 - Math.floor(L / 21))][OP_PARAM_ORDER[L % 21]];
      if (L < 145) return v[GLOBAL_PARAM_ORDER[L - 126]];
      if (L === 155) return STATE.opEnableMask;
      return undefined;
    }
    if (g === 6 && h === 0) {
      const a = v.aced || (v.aced = initAced());
      if (p < 6) return a.opSCM[5 - p];
      if (p < 12) return a.opAMS2[11 - p];
      if (p === 12) return v.PEGR !== undefined ? v.PEGR : (a.PEGR || 0);
      if (p === 15) return a.PMOD || 0;
      const k = acedKeyByP(p);
      if (!k) return undefined;
      return a[k] !== undefined ? a[k] : ACED_FIELDS[k].def;
    }
    if (g === 6 && h === 1 && p < PCED_ORDER.length) {
      return STATE.performance[PCED_ORDER[p]] || 0;
    }
    return undefined;
  }

  // Escribe en STATE y devuelve qué parte de la interfaz hay que refrescar
  function setByAddr(g, h, p, val) {
    const v = STATE.voice;
    if (g === 0) {
      const L = h * 128 + p;
      if (L < 126) { v['op' + (6 - Math.floor(L / 21))][OP_PARAM_ORDER[L % 21]] = val; return 'voice'; }
      if (L < 145) { v[GLOBAL_PARAM_ORDER[L - 126]] = val; return 'voice'; }
      if (L === 155) { STATE.opEnableMask = val; return 'ope'; }
      return null;
    }
    if (g === 6 && h === 0) {
      const a = v.aced || (v.aced = initAced());
      if (p < 6) a.opSCM[5 - p] = val;
      else if (p < 12) a.opAMS2[11 - p] = val;
      else if (p === 12) { v.PEGR = val; a.PEGR = val; }
      else if (p === 15) a.PMOD = val;
      else { const k = acedKeyByP(p); if (!k) return null; a[k] = val; }
      return 'voice';
    }
    if (g === 6 && h === 1 && p < PCED_ORDER.length) {
      STATE.performance[PCED_ORDER[p]] = val;
      return 'perf';
    }
    return null;
  }

  function showOpMask(mask) {
    STATE.opEnableMask = mask;
    for (let n = 1; n <= 6; n++) {
      const btn = document.getElementById('opMute' + n);
      if (!btn) continue;
      const isOn = (mask >> (6 - n)) & 1;
      btn.classList.toggle('hw-btn--active', !!isOn);
      btn.classList.toggle('op-off', !isOn);
      const span = btn.querySelector('span');
      if (span) span.textContent = isOn ? 'ON' : 'OFF';
    }
  }

  function refresh(parts) {
    quiet++;
    try {
      if (parts.has('voice')) {
        const mask = STATE.opEnableMask;
        loadVoiceToUI();          // dibuja todo (y pone los operadores en ON)...
        showOpMask(mask);         // ...así que se recupera el estado real
      }
      if (parts.has('ope')) showOpMask(STATE.opEnableMask);
      if (parts.has('perf')) {
        const perfBtn = document.getElementById('btnModePerf');
        const wasPerf = perfBtn.classList.contains('hw-btn--active');
        loadPerfToUI();
        perfBtn.classList.toggle('hw-btn--active', wasPerf);
        updateLCD();
      }
    } finally { quiet--; }
  }

  function applyParams(list) {
    const parts = new Set();
    for (const t of (list || [])) {
      const part = setByAddr(t[0], t[1], t[2], t[3]);
      if (part) parts.add(part);
    }
    if (parts.size) refresh(parts);
  }

  function sendSnapshot() {
    snapshotTimer = null;
    if (!initData) return;
    const values = [];
    for (const a of initData.addrs) {
      const val = getByAddr(a[0], a[1], a[2]);
      if (val !== undefined && val !== null) values.push([a[0], a[1], a[2], val | 0]);
    }
    emit('dx7.snapshot', { values, name: (STATE.voice && STATE.voice.name) || '' });
    saveStateSoon();
  }
  function scheduleSnapshot() {
    if (quiet > 0 || snapshotTimer) return;
    snapshotTimer = setTimeout(sendSnapshot, 0);
  }

  // ---- estado del editor dentro del proyecto del DAW
  let lastStateJson = '';
  function serializeState() {
    return JSON.stringify({
      v: 1,
      voice: STATE.voice, performance: STATE.performance, microtuning: STATE.microtuning,
      library: STATE.library, perfLibrary: STATE.perfLibrary,
      currentPatch: STATE.currentPatch, currentPerfSlot: STATE.currentPerfSlot,
      perfFocus: STATE.perfFocus, opEnableMask: STATE.opEnableMask,
      synthBlock, currentBlock, sourceMode
    }, (k, val) => (k === '_rawBytes' ? undefined : val));
  }
  function saveState() {
    try {
      const json = serializeState();
      if (json !== lastStateJson) { lastStateJson = json; emit('dx7.state', { json }); }
    } catch (e) { console.error(e); }
  }
  let saveTimer = null;
  function saveStateSoon() {
    if (saveTimer) return;
    saveTimer = setTimeout(() => { saveTimer = null; saveState(); }, 300);
  }

  function restoreState(json) {
    let s;
    try { s = JSON.parse(json); } catch (e) { return; }
    if (!s || s.v !== 1) return;
    quiet++;
    try {
      if (s.voice) STATE.voice = Object.assign(initVoice(), s.voice);
      if (s.performance) STATE.performance = Object.assign(initPerformance(), s.performance);
      if (Array.isArray(s.microtuning) && s.microtuning.length === 128) STATE.microtuning = s.microtuning;
      if (Array.isArray(s.library)) STATE.library = Array.from({ length: 64 }, (_, i) => s.library[i] || null);
      if (Array.isArray(s.perfLibrary)) STATE.perfLibrary = Array.from({ length: 32 }, (_, i) => s.perfLibrary[i] || null);
      if (typeof s.currentPatch === 'number') STATE.currentPatch = s.currentPatch;
      if (typeof s.currentPerfSlot === 'number') STATE.currentPerfSlot = s.currentPerfSlot;
      if (typeof s.synthBlock === 'boolean') synthBlock = s.synthBlock;
      if (typeof s.currentBlock === 'number') currentBlock = s.currentBlock;
      if (s.sourceMode === 'INT' || s.sourceMode === 'CRT') {
        sourceMode = s.sourceMode;
        document.getElementById('btnInternal').classList.toggle('hw-btn--active', sourceMode === 'INT');
        document.getElementById('btnCartridge').classList.toggle('hw-btn--active', sourceMode === 'CRT');
      }
      if (s.perfFocus === 'A' || s.perfFocus === 'B') {
        STATE.perfFocus = s.perfFocus;
        const focusB = s.perfFocus === 'B';
        const a = document.getElementById('vnma'), b = document.getElementById('vnmb');
        a.disabled = focusB; a.style.opacity = focusB ? '.3' : '1';
        b.disabled = !focusB; b.style.opacity = focusB ? '1' : '.3';
        document.getElementById('btnToggleAB').classList.toggle('hw-btn--active', focusB);
      }
      renderLibGrid();
      renderPerfLibGrid();
      loadVoiceToUI();
      loadPerfToUI();
      loadMicroTuneToUI();
      if (typeof s.opEnableMask === 'number') showOpMask(s.opEnableMask);
      updateLCD();
    } catch (e) {
      console.error(e);
    } finally { quiet--; }
  }

  // ---- ajustes de puertos y canales
  const CFG_IDS = ['outPort', 'inPort', 'kbdPort', 'outChannel', 'inChannel', 'kbdChannel', 'deviceNumber'];
  function readConfig() {
    const val = id => { const el = document.getElementById(id); return el ? el.value : ''; };
    return {
      outId: val('outPort'), inId: val('inPort'), kbdId: val('kbdPort'),
      outChannel: parseInt(val('outChannel')) || 0, inChannel: parseInt(val('inChannel')) || 0,
      kbdChannel: parseInt(val('kbdChannel')) || 0, deviceNumber: parseInt(val('deviceNumber')) || 0
    };
  }
  function sendConfig() { emit('dx7.config', readConfig()); }

  function applySavedConfig(cfg) {
    // En el plugin las notas llegan del DAW: el teclado directo es opcional (NINGUNO por defecto).
    const kbd = document.getElementById('kbdPort');
    if (kbd && !kbd.querySelector('option[value=""]')) {
      const none = document.createElement('option');
      none.value = ''; none.textContent = '(NONE)';
      kbd.insertBefore(none, kbd.firstChild);
    }
    const set = (id, value) => {
      const el = document.getElementById(id);
      if (!el || value === undefined || value === null) return;
      const s = String(value);
      if (Array.from(el.options).some(o => o.value === s)) {
        el.value = s;
        el.dispatchEvent(new Event('change'));
      }
    };
    set('kbdPort', cfg.kbdId !== undefined ? cfg.kbdId : '');
    set('outChannel', cfg.outChannel);
    set('inChannel', cfg.inChannel);
    set('kbdChannel', cfg.kbdChannel);
    set('deviceNumber', cfg.deviceNumber);
  }

  // ---- panel con las opciones del DAW (dentro de la cabecera del editor)
  function addDawPanel(opts) {
    const panel = document.querySelector('.midi-panel');
    if (!panel || document.getElementById('dawOptions')) return;
    const block = document.createElement('div');
    block.className = 'midi-block';
    block.id = 'dawOptions';
    block.innerHTML =
      '<label>DAW</label>' +
      '<div class="midi-row" style="gap:10px;">' +
      '<label style="display:flex;align-items:center;gap:4px;font-size:10px;" title="Las notas de la pista del DAW se mandan al sinte por el puerto OUT y su canal">' +
      '<input type="checkbox" id="optForwardNotes"> NOTES → SYNTH</label>' +
      '<label style="display:flex;align-items:center;gap:4px;font-size:10px;" title="Al abrir el proyecto se manda la voz guardada al sinte">' +
      '<input type="checkbox" id="optRecall"> SEND VOICE ON LOAD</label>' +
      '</div>';
    panel.appendChild(block);
    const fwd = document.getElementById('optForwardNotes');
    const rec = document.getElementById('optRecall');
    fwd.checked = opts.forwardNotes !== false;
    rec.checked = opts.recallOnLoad !== false;
    const send = () => emit('dx7.options', { forwardNotes: fwd.checked, recallOnLoad: rec.checked });
    fwd.addEventListener('change', send);
    rec.addEventListener('change', send);
  }

  function wrap(name) {
    const orig = window[name];
    if (typeof orig !== 'function') return;
    window[name] = function () {
      const r = orig.apply(this, arguments);
      scheduleSnapshot();
      return r;
    };
  }

  function setup(d) {
    // Mismo estado que la última vez (librerías, voz, performance...)
    if (d.state) restoreState(d.state);
    // Los parámetros del DAW mandan (pueden haber cambiado por automatización)
    applyParams(d.params);

    // Cualquier sitio donde el editor carga una voz/performance entera avisa al DAW
    wrap('loadVoiceToUI');
    wrap('loadAcedToUI');
    wrap('loadPerfToUI');

    on('dx7.params', m => applyParams(m.list));
    on('dx7.status', m => { if (m && m.msg && typeof setStatus === 'function') setStatus(m.msg); });

    for (const id of CFG_IDS) {
      const el = document.getElementById(id);
      if (el) el.addEventListener('change', sendConfig);
    }
    addDawPanel(d.options || {});

    // El editor abre los puertos al recibir el acceso MIDI (asíncrono): se aplican después.
    setTimeout(() => {
      applySavedConfig(d.config || {});
      sendConfig();
      if (!d.state) sendSnapshot(); // primera vez: el DAW se queda con lo que muestra el editor
      saveState();
    }, 0);

    setInterval(saveState, 1000);
    window.addEventListener('pagehide', saveState);
  }

  document.addEventListener('DOMContentLoaded', () => {
    whenInit().then(d => {
      try { setup(d); } catch (e) { console.error(e); }
    });
  });

  emit('dx7.ready', {});
})();
