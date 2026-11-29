// CrossingWASM page: compatibility check, download, click-to-start, Controls and Settings
// panels, save backup, error report. Plain script, no dependencies; it only fetches the game's
// own files from this site.
//
// The runtime reads two things from window.crossingWasm (EM_JS in the C++ overlay):
//   input.mask() / input.stick(axis)   held Wii Remote + Nunchuk buttons (kpad_mouse_acwii.cpp)
//   settingsVersion / settingValue(i)  the Settings panel (settings_overlay.cpp)
(function () {
  'use strict';

  const PRODUCTS_FILE = 'products.json';
  const DEFAULT_GLUE = 'CrossingWASM.js';
  const LOG_LINES = 200;
  const MAX_FIRST_ERRORS = 100;
  const MAX_ERROR_TEXT = 1500;
  const BINDINGS_KEY = 'crossingwasm.bindings.v1';
  const SETTINGS_KEY = 'crossingwasm.settings.v1';
  // The game's NAND data folder (City Folk's title id 00010000/52555550) in the runtime's $HOME.
  const SAVE_ROOT = '/home/web_user/.local/share/CrossingWASM/NAND/title/00010000/52555550';

  // ---------------------------------------------------------------------------------------
  // Console capture for the error report
  // ---------------------------------------------------------------------------------------
  const logLines = [];
  const t0 = Date.now();
  const firstErrors = new Map();
  let droppedErrorKinds = 0;
  const ERROR_LIKE = /\b(error|errors|exception|fatal|abort(ed)?|trap|unreachable|panic|assert(ion)?|uncaught|failed|failure|cannot|can't|could not|unable|out of memory|oom|corrupt|invalid)\b/i;

  function formatArg(a) {
    if (typeof a === 'string') return a;
    if (a instanceof Error) return a.stack || (a.name + ': ' + a.message);
    if (a === undefined) return 'undefined';
    try {
      const s = JSON.stringify(a);
      return s === undefined ? String(a) : s;
    } catch (_) {
      return String(a);
    }
  }

  function noteError(stamp, level, text) {
    const key = String(text).split('\n', 1)[0].replace(/0x[0-9a-f]+/gi, '#').replace(/\d+(\.\d+)?/g, '#').trim().slice(0, 300);
    const hit = firstErrors.get(key);
    if (hit) { hit.count++; return; }
    if (firstErrors.size >= MAX_FIRST_ERRORS) { droppedErrorKinds++; return; }
    const trimmed = text.length > MAX_ERROR_TEXT ? text.slice(0, MAX_ERROR_TEXT) + ' …(truncated)' : text;
    firstErrors.set(key, { stamp, level: level.trim(), text: trimmed, count: 1 });
  }

  function pushLog(level, args) {
    const secs = ((Date.now() - t0) / 1000).toFixed(2).padStart(8, ' ');
    const text = Array.prototype.map.call(args, formatArg).join(' ');
    for (const line of text.split('\n')) logLines.push('[' + secs + '] ' + level + ' ' + line);
    if (logLines.length > LOG_LINES) logLines.splice(0, logLines.length - LOG_LINES);
    if (level.trim() === 'ERROR' || ERROR_LIKE.test(text.split('\n', 1)[0])) noteError(secs, level, text);
  }

  for (const level of ['log', 'info', 'warn', 'error', 'debug']) {
    const original = console[level] ? console[level].bind(console) : function () {};
    console[level] = function () {
      pushLog(level.toUpperCase().padEnd(5, ' '), arguments);
      original.apply(null, arguments);
    };
  }

  // ---------------------------------------------------------------------------------------
  // DOM
  // ---------------------------------------------------------------------------------------
  const $ = (id) => document.getElementById(id);
  const canvas = $('canvas');
  const el = {
    stage: $('stage'),
    loader: $('loader'),
    checks: $('checks'),
    compatError: $('compat-error'),
    progressArea: $('progress-area'),
    progress: $('progress'),
    progressFill: $('progress-fill'),
    status: $('status'),
    start: $('btn-start'),
    startHint: $('start-hint'),
    toolbar: $('toolbar'),
    controls: $('controls'),
    controlsOpen: $('btn-controls'),
    bindingRows: $('binding-rows'),
    resetControls: $('btn-reset-controls'),
    settings: $('settings'),
    settingsOpen: $('btn-settings'),
    fullscreen: $('btn-fullscreen'),
    exportSave: $('btn-export-save'),
    importSave: $('btn-import-save'),
    importFile: $('import-save-file'),
    saveResult: $('save-result'),
    error: $('error'),
    errorSummary: $('error-summary'),
    errorDetails: $('error-details'),
    copy: $('btn-copy'),
    copyResult: $('copy-result'),
    reload: $('btn-reload'),
    dismiss: $('btn-dismiss'),
  };

  let phase = 'checking';
  function setPhase(p) {
    phase = p;
    document.documentElement.dataset.phase = p;
  }
  setPhase('checking');

  const setStatus = (text) => { el.status.textContent = text; };
  function setProgress(fraction) {
    if (fraction == null || !isFinite(fraction)) {
      el.progress.classList.add('indeterminate');
      el.progress.removeAttribute('aria-valuenow');
      el.progressFill.style.width = '';
    } else {
      const pct = Math.max(0, Math.min(1, fraction)) * 100;
      el.progress.classList.remove('indeterminate');
      el.progress.setAttribute('aria-valuenow', String(Math.round(pct)));
      el.progressFill.style.width = pct.toFixed(1) + '%';
    }
  }
  const mib = (n) => (n / 1048576).toFixed(1) + ' MiB';

  function storageGet(key) {
    try { return window.localStorage.getItem(key); } catch (_) { return null; }
  }
  function storageSet(key, value) {
    try { window.localStorage.setItem(key, value); } catch (_) { /* private window or blocked storage */ }
  }
  function loadJson(key) {
    try { return JSON.parse(storageGet(key) || 'null'); } catch (_) { return null; }
  }

  // ---------------------------------------------------------------------------------------
  // Error overlay
  // ---------------------------------------------------------------------------------------
  const errorRecords = [];
  const shownErrorKeys = new Set();
  let gpuInfoText = 'not queried';
  let wasRunning = false;

  function buildReport() {
    const out = [];
    out.push('CrossingWASM error report');
    out.push('time:       ' + new Date().toISOString());
    out.push('page:       ' + location.href);
    out.push('phase:      ' + phase);
    out.push('userAgent:  ' + navigator.userAgent);
    out.push('secure ctx: ' + window.isSecureContext);
    out.push('gpu:        ' + gpuInfoText);
    out.push('jspi:       ' + (typeof WebAssembly !== 'undefined' && typeof WebAssembly.Suspending === 'function'));
    out.push('screen:     ' + innerWidth + 'x' + innerHeight + ' @' + (window.devicePixelRatio || 1) + 'x');
    out.push('');
    out.push('--- errors ---');
    for (const rec of errorRecords) {
      out.push('[' + rec.kind + '] ' + rec.message);
      if (rec.stack) out.push(rec.stack);
      out.push('');
    }
    let total = droppedErrorKinds;
    for (const e of firstErrors.values()) total += e.count;
    out.push('--- first occurrence of each distinct error-like console line (' + firstErrors.size + ' kinds, ' + total + ' lines) ---');
    for (const e of firstErrors.values()) {
      const lines = e.text.split('\n');
      out.push('[' + e.stamp + '] ' + e.level.padEnd(5, ' ') + ' ' + lines[0] + (e.count > 1 ? '   (x' + e.count + ')' : ''));
      for (let i = 1; i < lines.length; i++) out.push('    ' + lines[i]);
    }
    out.push('');
    out.push('--- last ' + logLines.length + ' console lines ---');
    for (const line of logLines) out.push(line);
    return out.join('\n');
  }

  function showError(kind, message, stack) {
    message = String(message == null ? 'Unknown error' : message);
    console.error('[' + kind + '] ' + message + (stack ? '\n' + stack : ''));
    errorRecords.push({ kind, message, stack: stack ? String(stack) : '' });
    if (phase !== 'error') setPhase('error');
    const key = kind + '|' + message;
    el.errorSummary.textContent = errorRecords[0].message;
    el.errorDetails.value = buildReport();
    if (el.error.hidden && !shownErrorKeys.has(key)) {
      el.error.hidden = false;
      el.copy.focus();
    }
    shownErrorKeys.add(key);
  }

  const isBenign = (message) => /ResizeObserver loop/.test(message) || message === 'unwind';

  window.addEventListener('error', function (ev) {
    const message = ev.message || (ev.error && ev.error.message) || 'Script error';
    if (isBenign(message)) return;
    const where = ev.filename ? '\n    at ' + ev.filename + ':' + ev.lineno + ':' + ev.colno : '';
    showError('window.onerror', message, ((ev.error && ev.error.stack) || '') + (ev.error && ev.error.stack ? '' : where));
  });
  window.addEventListener('unhandledrejection', function (ev) {
    const r = ev.reason;
    if (r === 'unwind' || (r && r.name === 'ExitStatus' && r.status === 0)) return;
    const message = r instanceof Error ? r.name + ': ' + r.message : formatArg(r);
    if (isBenign(message)) return;
    showError('unhandledrejection', message, r && r.stack);
  });

  el.copy.addEventListener('click', async function () {
    let ok = false;
    try {
      await navigator.clipboard.writeText(el.errorDetails.value);
      ok = true;
    } catch (_) {
      try {
        el.errorDetails.focus();
        el.errorDetails.select();
        ok = document.execCommand('copy');
      } catch (_) { /* fall through */ }
    }
    el.copyResult.textContent = ok ? 'Copied to the clipboard.' : 'Copy failed; select the text above and copy it manually.';
  });
  el.reload.addEventListener('click', () => location.reload());
  el.dismiss.addEventListener('click', function () {
    el.error.hidden = true;
    if (phase === 'error' && wasRunning) setPhase('running');
    canvas.focus();
  });

  // ---------------------------------------------------------------------------------------
  // Panels (Controls, Settings)
  // ---------------------------------------------------------------------------------------
  const panels = [el.controls, el.settings];
  const anyPanelOpen = () => panels.some((p) => !p.hidden);

  function setPanel(panel, open) {
    if (open === !panel.hidden) return;
    for (const p of panels) if (p !== panel) p.hidden = true;
    panel.hidden = !open;
    stopListening();
    if (open) {
      if (panel === el.controls) renderBindings();
      if (panel === el.settings) renderSettings();
      const close = panel.querySelector('[data-close]');
      if (close) close.focus();
    } else {
      canvas.focus();
    }
  }

  el.controlsOpen.addEventListener('click', () => setPanel(el.controls, el.controls.hidden));
  el.settingsOpen.addEventListener('click', () => setPanel(el.settings, el.settings.hidden));
  for (const panel of panels) {
    panel.querySelector('[data-close]').addEventListener('click', () => setPanel(panel, false));
    panel.addEventListener('click', (ev) => { if (ev.target === panel) setPanel(panel, false); });
  }

  // ---------------------------------------------------------------------------------------
  // Controls: every Wii Remote and Nunchuk button, two bindings each
  // ---------------------------------------------------------------------------------------
  // Order = bit order the runtime reads (kpad_mouse_acwii.cpp enum Action). A binding is a
  // KeyboardEvent.code ("KeyW"), "Mouse0".."Mouse2" or "Pad<n>" (first gamepad, standard mapping).
  const CONTROL_ACTIONS = [
    { id: 'a', label: 'A', group: 'Wii Remote', defaults: ['Mouse0', 'Space'] },
    { id: 'b', label: 'B', group: 'Wii Remote', defaults: ['Mouse2', 'ShiftLeft'] },
    { id: 'one', label: '1', group: 'Wii Remote', defaults: ['Digit1', ''] },
    { id: 'two', label: '2', group: 'Wii Remote', defaults: ['Digit2', ''] },
    { id: 'plus', label: '+ (Plus)', group: 'Wii Remote', defaults: ['Enter', ''] },
    { id: 'minus', label: '− (Minus)', group: 'Wii Remote', defaults: ['Minus', ''] },
    { id: 'home', label: 'HOME', group: 'Wii Remote', defaults: ['KeyH', ''] },
    { id: 'up', label: 'D-pad up', group: 'Wii Remote', defaults: ['ArrowUp', ''] },
    { id: 'down', label: 'D-pad down', group: 'Wii Remote', defaults: ['ArrowDown', ''] },
    { id: 'left', label: 'D-pad left', group: 'Wii Remote', defaults: ['ArrowLeft', ''] },
    { id: 'right', label: 'D-pad right', group: 'Wii Remote', defaults: ['ArrowRight', ''] },
    { id: 'c', label: 'C', group: 'Nunchuk', defaults: ['KeyQ', 'KeyC'] },
    { id: 'z', label: 'Z', group: 'Nunchuk', defaults: ['KeyE', 'KeyZ'] },
    { id: 'stickUp', label: 'Stick up', group: 'Nunchuk', defaults: ['KeyW', ''] },
    { id: 'stickDown', label: 'Stick down', group: 'Nunchuk', defaults: ['KeyS', ''] },
    { id: 'stickLeft', label: 'Stick left', group: 'Nunchuk', defaults: ['KeyA', ''] },
    { id: 'stickRight', label: 'Stick right', group: 'Nunchuk', defaults: ['KeyD', ''] },
    { id: 'shake', label: 'Shake (Remote + Nunchuk)', group: 'Motion', defaults: ['KeyF', 'Mouse1'] },
  ];
  const ACTION_INDEX = new Map(CONTROL_ACTIONS.map((a, i) => [a.id, i]));
  const PAD_NAMES = ['South', 'East', 'West', 'North', 'LB', 'RB', 'LT', 'RT', 'Back', 'Start', 'L3', 'R3',
    'D-pad up', 'D-pad down', 'D-pad left', 'D-pad right', 'Guide'];
  const MOUSE_NAMES = ['Left click', 'Middle click', 'Right click'];

  function defaultBindings() {
    const b = {};
    for (const a of CONTROL_ACTIONS) b[a.id] = a.defaults.slice();
    return b;
  }
  let bindings = (function () {
    const saved = loadJson(BINDINGS_KEY);
    const b = defaultBindings();
    if (saved && typeof saved === 'object') {
      for (const a of CONTROL_ACTIONS) {
        const v = saved[a.id];
        if (Array.isArray(v)) b[a.id] = [String(v[0] || ''), String(v[1] || '')];
      }
    }
    return b;
  })();
  function saveBindings() { storageSet(BINDINGS_KEY, JSON.stringify(bindings)); }

  function bindingLabel(code) {
    if (!code) return 'None';
    let m = /^Mouse(\d)$/.exec(code);
    if (m) return MOUSE_NAMES[Number(m[1])] || code;
    m = /^Pad(\d+)$/.exec(code);
    if (m) return 'Gamepad ' + (PAD_NAMES[Number(m[1])] || 'button ' + m[1]);
    m = /^Key([A-Z])$/.exec(code);
    if (m) return m[1];
    m = /^Digit(\d)$/.exec(code);
    if (m) return m[1];
    return code.replace(/^Arrow/, '').replace(/Left$/, ' (left)').replace(/Right$/, ' (right)')
      .replace(/^Numpad/, 'Numpad ').replace(/^Minus$/, '-').replace(/^Equal$/, '=');
  }

  let listening = null; // { id, slot, button }
  function stopListening() {
    if (!listening) return;
    const wasMute = listening.id === '__mute';
    listening.button.classList.remove('listening');
    listening = null;
    if (wasMute) renderSettings(); else renderBindings();
  }
  function assign(code) {
    if (!listening) return;
    const { id, slot } = listening;
    if (id === '__mute') {
      settings.muteKey = code;
      saveSettings();
      listening.button.classList.remove('listening');
      listening = null;
      renderSettings();
      return;
    }
    if (code) {
      // A key does one thing: take it off whatever else had it.
      for (const a of CONTROL_ACTIONS) bindings[a.id] = bindings[a.id].map((c) => (c === code ? '' : c));
    }
    bindings[id][slot] = code;
    saveBindings();
    listening.button.classList.remove('listening');
    listening = null;
    renderBindings();
  }

  function renderBindings() {
    el.bindingRows.textContent = '';
    let group = '';
    for (const a of CONTROL_ACTIONS) {
      if (a.group !== group) {
        group = a.group;
        const gr = document.createElement('tr');
        gr.className = 'group';
        const td = document.createElement('td');
        td.colSpan = 3;
        td.textContent = group;
        gr.append(td);
        el.bindingRows.append(gr);
      }
      const tr = document.createElement('tr');
      const name = document.createElement('td');
      name.textContent = a.label;
      tr.append(name);
      for (let slot = 0; slot < 2; slot++) {
        const td = document.createElement('td');
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'bind' + (bindings[a.id][slot] ? '' : ' empty');
        b.textContent = bindingLabel(bindings[a.id][slot]);
        b.setAttribute('aria-label', a.label + (slot ? ' alternative' : '') + ' binding: ' + b.textContent);
        b.addEventListener('click', function (ev) {
          if (listening && listening.button === b) return;
          stopListening();
          listening = { id: a.id, slot, button: b, armedAt: performance.now(), viaPointer: ev.detail > 0 };
          b.classList.add('listening');
          b.textContent = 'Press…';
        });
        td.append(b);
        tr.append(td);
      }
      el.bindingRows.append(tr);
    }
  }

  // Reset to default: A = left click / Space, B = right click / Left Shift, and the rest as listed
  // in CONTROL_ACTIONS. Available in the Controls panel and in Settings > Controller settings.
  function resetBindings() {
    stopListening();
    bindings = defaultBindings();
    saveBindings();
    renderBindings();
  }
  el.resetControls.addEventListener('click', resetBindings);
  $('btn-reset-controls-settings').addEventListener('click', function () {
    resetBindings();
    $('reset-controls-result').textContent = 'Buttons reset.';
  });

  // Held inputs (codes). Keys only count while the game has the keyboard (no panel open).
  const held = new Set();
  function releaseAll() { held.clear(); }
  window.addEventListener('blur', releaseAll);
  document.addEventListener('visibilitychange', releaseAll);

  function isBound(code) {
    for (const a of CONTROL_ACTIONS) if (bindings[a.id].includes(code)) return true;
    return false;
  }

  window.addEventListener('keydown', function (ev) {
    if (!el.error.hidden) return;
    if (listening) {
      ev.preventDefault();
      ev.stopImmediatePropagation();
      if (ev.code === 'Escape') stopListening();
      else if (ev.code === 'Backspace' || ev.code === 'Delete') assign('');
      else if (ev.code) assign(ev.code);
      return;
    }
    if (anyPanelOpen()) {
      if (ev.key === 'Escape') {
        for (const p of panels) if (!p.hidden) setPanel(p, false);
        ev.preventDefault();
      }
      if (ev.key !== 'Tab') ev.stopImmediatePropagation(); // keep keys away from the game
      return;
    }
    const tag = ev.target && ev.target.tagName;
    if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
    if (settings.muteKey && ev.code === settings.muteKey && !ev.repeat) {
      settings.muted = !settings.muted;
      saveSettings();
      ev.preventDefault();
      return;
    }
    held.add(ev.code);
    if (isBound(ev.code)) ev.preventDefault(); // Space would scroll, Backspace navigate back, ...
  }, true);
  window.addEventListener('keyup', function (ev) {
    held.delete(ev.code);
    if (anyPanelOpen() || listening) ev.stopImmediatePropagation();
  }, true);

  canvas.addEventListener('mousedown', function (ev) {
    if (anyPanelOpen()) return;
    held.add('Mouse' + ev.button);
    if (ev.button === 1) ev.preventDefault(); // middle click would start autoscroll
  });
  window.addEventListener('mouseup', (ev) => held.delete('Mouse' + ev.button));
  // Mouse buttons can be bound while the Controls panel listens.
  window.addEventListener('mousedown', function (ev) {
    if (!listening || ev.target === listening.button) return;
    if (el.controls.contains(ev.target) && ev.button === 0) { stopListening(); return; }
    ev.preventDefault();
    assign('Mouse' + ev.button);
  }, true);
  window.addEventListener('contextmenu', (ev) => { if (listening) ev.preventDefault(); }, true);

  function firstPad() {
    try {
      const pads = navigator.getGamepads ? Array.from(navigator.getGamepads()) : [];
      const wanted = settings.gamepad;
      if (wanted >= 0) return pads.find((p) => p && p.connected && p.index === wanted) || null;
      return pads.find((p) => p && p.connected) || null;
    } catch (_) {
      return null;
    }
  }

  // Gamepad buttons while listening: polled, since the Gamepad API has no button events.
  function pollPadForBinding() {
    if (listening) {
      const pad = firstPad();
      if (pad && performance.now() - listening.armedAt > 250) {
        const i = pad.buttons.findIndex((b) => b && b.pressed);
        if (i >= 0) assign('Pad' + i);
      }
    }
    requestAnimationFrame(pollPadForBinding);
  }
  requestAnimationFrame(pollPadForBinding);

  function codeHeld(code, pad) {
    if (!code) return false;
    const m = /^Pad(\d+)$/.exec(code);
    if (m) {
      const b = pad && pad.buttons[Number(m[1])];
      return !!(b && b.pressed);
    }
    return settings.keyboardMouse && held.has(code);
  }

  function inputMask() {
    if (anyPanelOpen() || listening || !el.error.hidden) return 0;
    const pad = firstPad();
    let mask = 0;
    for (let i = 0; i < CONTROL_ACTIONS.length; i++) {
      const pair = bindings[CONTROL_ACTIONS[i].id];
      if (codeHeld(pair[0], pad) || codeHeld(pair[1], pad)) mask |= 1 << i;
    }
    return mask | touchMask;
  }

  function inputStick(axis) {
    const mask = inputMask();
    const on = (id) => (mask >> ACTION_INDEX.get(id)) & 1;
    let x = on('stickRight') - on('stickLeft');
    let y = on('stickUp') - on('stickDown');
    if (x && y) { x *= Math.SQRT1_2; y *= Math.SQRT1_2; }
    if (Math.hypot(touchStick.x, touchStick.y) > Math.hypot(x, y)) { x = touchStick.x; y = touchStick.y; }
    const pad = !anyPanelOpen() && el.error.hidden ? firstPad() : null;
    if (pad && pad.axes.length >= 2) {
      const px = pad.axes[0], py = -pad.axes[1];
      if (Math.hypot(px, py) > 0.15 && Math.hypot(px, py) > Math.hypot(x, y)) { x = px; y = py; }
    }
    const v = axis === 0 ? x : y;
    return Math.round(Math.max(-1, Math.min(1, v)) * 1000);
  }

  // ---------------------------------------------------------------------------------------
  // Settings
  // ---------------------------------------------------------------------------------------
  // Order = index the runtime asks for (settings_overlay.cpp enum Setting).
  const SETTING_KEYS = ['resolutionScale', 'frameInterpolation', 'showFps', 'volume', 'muted', 'smoothCopies',
    'skipUnreadyPipelines', 'mixWorker'];
  // Page-only settings (not read by the runtime): keyboardMouse, gamepad, vibration, muteKey.
  const SETTING_DEFAULTS = {
    resolutionScale: 0, frameInterpolation: 0, showFps: false, volume: 100, muted: false,
    smoothCopies: false, skipUnreadyPipelines: true, mixWorker: true,
    keyboardMouse: true, gamepad: -1, vibration: true, muteKey: 'Backslash', touchControls: 'auto',
  };
  const settings = Object.assign({}, SETTING_DEFAULTS, loadJson(SETTINGS_KEY) || {});
  let settingsVersion = 1;

  function saveSettings() {
    storageSet(SETTINGS_KEY, JSON.stringify(settings));
    settingsVersion++;
  }

  function renderGamepads() {
    const select = $('set-gamepad');
    select.textContent = '';
    const add = (value, text) => {
      const o = document.createElement('option');
      o.value = String(value);
      o.textContent = text;
      select.append(o);
    };
    add(-1, 'First connected gamepad');
    let pads = [];
    try { pads = navigator.getGamepads ? Array.from(navigator.getGamepads()) : []; } catch (_) { /* none */ }
    for (const p of pads) if (p) add(p.index, p.id);
    if (settings.gamepad >= 0 && !pads.some((p) => p && p.index === settings.gamepad)) {
      add(settings.gamepad, 'Gamepad ' + (settings.gamepad + 1) + ' (not connected)');
    }
    select.value = String(settings.gamepad);
  }

  function renderSettings() {
    for (const input of el.settings.querySelectorAll('[data-setting]')) {
      const v = settings[input.dataset.setting];
      if (input.type === 'checkbox') input.checked = !!v;
      else input.value = String(v);
    }
    $('volume-value').textContent = settings.volume + '%';
    $('btn-mute-key').textContent = bindingLabel(settings.muteKey);
    $('btn-mute-key').classList.toggle('empty', !settings.muteKey);
    $('set-touch').value = settings.touchControls;
    $('gpu-name').textContent = gpuInfoText && !/^not queried|^unavailable/.test(gpuInfoText) ? ' (' + gpuInfoText + ')' : '';
    renderGamepads();
  }
  for (const input of el.settings.querySelectorAll('[data-setting]')) {
    input.addEventListener(input.type === 'range' ? 'input' : 'change', function () {
      const key = input.dataset.setting;
      settings[key] = input.type === 'checkbox' ? input.checked : Number(input.value);
      if (key === 'volume') $('volume-value').textContent = settings.volume + '%';
      if (key === 'vibration' && !settings.vibration) stopRumble();
      saveSettings();
    });
  }
  $('set-touch').addEventListener('change', function () {
    settings.touchControls = this.value;
    saveSettings();
    updateTouchPad();
  });
  $('set-gamepad').addEventListener('change', function () {
    settings.gamepad = Number(this.value);
    saveSettings();
  });
  window.addEventListener('gamepadconnected', () => { if (!el.settings.hidden) renderGamepads(); });
  window.addEventListener('gamepaddisconnected', () => { if (!el.settings.hidden) renderGamepads(); });
  $('btn-settings-fullscreen').addEventListener('click', () => el.fullscreen.click());
  $('btn-open-controls').addEventListener('click', () => setPanel(el.controls, true));
  $('btn-mute-key').addEventListener('click', function (ev) {
    stopListening();
    listening = { id: '__mute', slot: 0, button: this, armedAt: performance.now(), viaPointer: ev.detail > 0 };
    this.classList.add('listening');
    this.textContent = 'Press…';
  });

  // Wii Remote rumble (runtime -> crossingWasm.rumble) on the chosen gamepad.
  let rumbling = false;
  function stopRumble() {
    const pad = firstPad();
    rumbling = false;
    if (pad && pad.vibrationActuator && pad.vibrationActuator.reset) pad.vibrationActuator.reset().catch(() => {});
  }
  function rumble(chan, on) {
    if (chan !== 0) return;
    if (!on || !settings.vibration) {
      if (rumbling) stopRumble();
      return;
    }
    const pad = firstPad();
    if (!pad || !pad.vibrationActuator || !pad.vibrationActuator.playEffect) return;
    rumbling = true;
    pad.vibrationActuator.playEffect('dual-rumble', { duration: 5000, strongMagnitude: 0.6, weakMagnitude: 0.4 }).catch(() => {});
  }

  // On-screen controls (phones and tablets). Each button holds its Wii Remote / Nunchuk action
  // while a finger is on it; the stick gives the Nunchuk stick. Touching the game itself aims the
  // pointer (SDL turns touches into mouse motion).
  let touchMask = 0;
  const touchStick = { x: 0, y: 0 };
  const touchPad = $('touch-pad');
  const coarsePointer = window.matchMedia ? window.matchMedia('(pointer: coarse)') : null;
  function touchPadWanted() {
    if (settings.touchControls === 'on') return true;
    if (settings.touchControls === 'off') return false;
    return !!((coarsePointer && coarsePointer.matches) || navigator.maxTouchPoints > 0 && 'ontouchstart' in window);
  }
  function updateTouchPad() {
    const show = wasRunning && touchPadWanted();
    touchPad.hidden = !show;
    if (!show) { touchMask = 0; touchStick.x = touchStick.y = 0; }
  }
  if (coarsePointer && coarsePointer.addEventListener) coarsePointer.addEventListener('change', updateTouchPad);
  for (const button of touchPad.querySelectorAll('[data-act]')) {
    const bit = 1 << ACTION_INDEX.get(button.dataset.act);
    // A tap can start and end inside one game frame; keep it held long enough to be read.
    let downAt = 0, timer = 0;
    const clear = () => { timer = 0; touchMask &= ~bit; button.classList.remove('down'); };
    const release = () => {
      if (timer || !(touchMask & bit)) return;
      timer = setTimeout(clear, Math.max(0, 120 - (performance.now() - downAt)));
    };
    button.addEventListener('pointerdown', (ev) => {
      ev.preventDefault();
      try { button.setPointerCapture(ev.pointerId); } catch (_) { /* not capturable */ }
      if (timer) { clearTimeout(timer); timer = 0; }
      downAt = performance.now();
      touchMask |= bit;
      button.classList.add('down');
    });
    button.addEventListener('pointerup', release);
    button.addEventListener('pointercancel', release);
    button.addEventListener('lostpointercapture', release);
    button.addEventListener('contextmenu', (ev) => ev.preventDefault());
  }
  const stick = $('tp-stick');
  const knob = stick.querySelector('.tp-knob');
  let stickPointer = null;
  function moveStick(ev) {
    const r = stick.getBoundingClientRect();
    const radius = r.width / 2;
    let dx = (ev.clientX - (r.left + radius)) / radius, dy = (ev.clientY - (r.top + radius)) / radius;
    const len = Math.hypot(dx, dy);
    if (len > 1) { dx /= len; dy /= len; }
    touchStick.x = dx;
    touchStick.y = -dy;
    knob.style.transform = 'translate(' + (dx * radius * 0.6) + 'px,' + (dy * radius * 0.6) + 'px)';
  }
  function releaseStick() {
    stickPointer = null;
    touchStick.x = touchStick.y = 0;
    knob.style.transform = '';
  }
  stick.addEventListener('pointerdown', (ev) => {
    ev.preventDefault();
    stickPointer = ev.pointerId;
    try { stick.setPointerCapture(ev.pointerId); } catch (_) { /* not capturable */ }
    moveStick(ev);
  });
  stick.addEventListener('pointermove', (ev) => { if (ev.pointerId === stickPointer) moveStick(ev); });
  stick.addEventListener('pointerup', releaseStick);
  stick.addEventListener('pointercancel', releaseStick);
  stick.addEventListener('lostpointercapture', releaseStick);

  window.crossingWasm = {
    input: { mask: inputMask, stick: inputStick },
    rumble: rumble,
    get settingsVersion() { return settingsVersion; },
    settingValue: (index) => settings[SETTING_KEYS[index]],
  };

  // ---------------------------------------------------------------------------------------
  // Save backup (export / import the game's own save files)
  // ---------------------------------------------------------------------------------------
  function fsApi() {
    const m = window.Module;
    return m && m.FS ? m.FS : null;
  }

  // The save is the game's real Wii save: rvforest.dat and banner.bin in its NAND data folder,
  // the same files a console's NAND or Dolphin (Wii/title/00010000/52555550/data) holds.
  const SAVE_DATA = SAVE_ROOT + '/data';
  const SAVE_FILES = ['rvforest.dat', 'banner.bin'];

  function download(name, bytes) {
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([bytes], { type: 'application/octet-stream' }));
    a.download = name;
    document.body.append(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 10000);
  }

  // Minimal zip (stored entries, no compression) for the save export, and a reader for the
  // import that also takes deflated entries (a zip re-made by another tool).
  const CRC_TABLE = (() => {
    const t = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
      let c = n;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
      t[n] = c >>> 0;
    }
    return t;
  })();
  function crc32(bytes) {
    let c = 0xFFFFFFFF;
    for (let i = 0; i < bytes.length; i++) c = CRC_TABLE[(c ^ bytes[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  }
  function makeZip(entries) {
    const enc = new TextEncoder();
    const parts = [], central = [];
    let offset = 0;
    for (const { name, data } of entries) {
      const nameBytes = enc.encode(name), crc = crc32(data);
      const local = new DataView(new ArrayBuffer(30));
      local.setUint32(0, 0x04034B50, true); local.setUint16(4, 20, true);
      local.setUint32(14, crc, true); local.setUint32(18, data.length, true); local.setUint32(22, data.length, true);
      local.setUint16(26, nameBytes.length, true);
      const dir = new DataView(new ArrayBuffer(46));
      dir.setUint32(0, 0x02014B50, true); dir.setUint16(4, 20, true); dir.setUint16(6, 20, true);
      dir.setUint32(16, crc, true); dir.setUint32(20, data.length, true); dir.setUint32(24, data.length, true);
      dir.setUint16(28, nameBytes.length, true); dir.setUint32(42, offset, true);
      parts.push(local, nameBytes, data);
      central.push(dir, nameBytes);
      offset += 30 + nameBytes.length + data.length;
    }
    const size = central.reduce((n, p) => n + p.byteLength, 0);
    const end = new DataView(new ArrayBuffer(22));
    end.setUint32(0, 0x06054B50, true); end.setUint16(8, entries.length, true); end.setUint16(10, entries.length, true);
    end.setUint32(12, size, true); end.setUint32(16, offset, true);
    return new Blob([...parts, ...central, end], { type: 'application/zip' });
  }
  async function readZip(buffer) {
    const v = new DataView(buffer), bytes = new Uint8Array(buffer), dec = new TextDecoder();
    let e = buffer.byteLength - 22;
    while (e >= 0 && v.getUint32(e, true) !== 0x06054B50) e--;
    if (e < 0) throw new Error('not a zip file');
    const out = [];
    for (let i = 0, p = v.getUint32(e + 16, true); i < v.getUint16(e + 10, true); i++) {
      const method = v.getUint16(p + 10, true), packed = v.getUint32(p + 20, true);
      const nameLen = v.getUint16(p + 28, true), extra = v.getUint16(p + 30, true), note = v.getUint16(p + 32, true);
      const local = v.getUint32(p + 42, true);
      const name = dec.decode(bytes.subarray(p + 46, p + 46 + nameLen)).split('/').pop().toLowerCase();
      const start = local + 30 + v.getUint16(local + 26, true) + v.getUint16(local + 28, true);
      let data = bytes.slice(start, start + packed);
      if (method === 8) data = new Uint8Array(await new Response(new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate-raw'))).arrayBuffer());
      else if (method !== 0) throw new Error('unsupported compression in ' + name);
      out.push({ name, data });
      p += 46 + nameLen + extra + note;
    }
    return out;
  }

  el.exportSave.addEventListener('click', function () {
    const FS = fsApi();
    if (!FS || !wasRunning) { el.saveResult.textContent = 'Start the game first.'; return; }
    const present = SAVE_FILES.filter((name) => FS.analyzePath(SAVE_DATA + '/' + name).exists);
    if (!present.includes('rvforest.dat')) { el.saveResult.textContent = 'No save yet: save in the game first.'; return; }
    download('CrossingWASM-save.zip', makeZip(present.map((name) => ({ name, data: FS.readFile(SAVE_DATA + '/' + name) }))));
    el.saveResult.textContent = 'Exported ' + present.join(' and ') + ' in CrossingWASM-save.zip.';
  });

  el.importSave.addEventListener('click', function () {
    if (!fsApi() || !wasRunning) { el.saveResult.textContent = 'Start the game first.'; return; }
    el.importFile.value = '';
    el.importFile.click();
  });
  el.importFile.addEventListener('change', async function () {
    const files = Array.from(el.importFile.files || []);
    if (!files.length) return;
    const FS = fsApi();
    try {
      const all = [];
      for (const f of files) {
        if (/\.zip$/i.test(f.name)) all.push(...await readZip(await f.arrayBuffer()));
        else all.push({ name: f.name.toLowerCase(), data: new Uint8Array(await f.arrayBuffer()) });
      }
      const picked = SAVE_FILES.map((name) => all.find((f) => f.name === name)).filter(Boolean);
      const missing = SAVE_FILES.filter((name) => !picked.some((f) => f.name === name));
      if (missing.length) {
        throw new Error('both rvforest.dat and banner.bin are needed (missing: ' + missing.join(' and ') +
          '). Choose a CrossingWASM save zip, or select both files together.');
      }
      if (!confirm('Replace the save in this browser with ' + picked.map((f) => f.name).join(' and ') + '? The game restarts afterwards.')) return;
      const parts = SAVE_DATA.split('/');
      for (let i = 2; i <= parts.length; i++) {
        const dir = parts.slice(0, i).join('/');
        if (!FS.analyzePath(dir).exists) FS.mkdir(dir);
      }
      for (const f of picked) FS.writeFile(SAVE_DATA + '/' + f.name, f.data);
      el.saveResult.textContent = 'Imported; restarting…';
      FS.syncfs(false, () => location.reload());
    } catch (e) {
      el.saveResult.textContent = 'Import failed: ' + (e && e.message || e);
    }
  });

  // ---------------------------------------------------------------------------------------
  // Fullscreen and toolbar
  // ---------------------------------------------------------------------------------------
  el.fullscreen.addEventListener('click', function () {
    if (document.fullscreenElement) document.exitFullscreen().catch(() => {});
    else if (el.stage.requestFullscreen) el.stage.requestFullscreen().catch((e) => console.warn('fullscreen refused: ' + e));
  });
  document.addEventListener('fullscreenchange', function () {
    el.fullscreen.textContent = document.fullscreenElement ? 'Exit fullscreen' : 'Fullscreen';
  });
  if (!el.stage.requestFullscreen) el.fullscreen.hidden = true;

  const TOOLBAR_IDLE_MS = 3000;
  let toolbarTimer = 0;
  function hideToolbarWhenIdle() {
    if (el.toolbar.matches(':hover, :focus-within')) {
      toolbarTimer = setTimeout(hideToolbarWhenIdle, TOOLBAR_IDLE_MS);
      return;
    }
    el.toolbar.classList.add('idle');
  }
  function showToolbar() {
    el.toolbar.classList.remove('idle');
    clearTimeout(toolbarTimer);
    toolbarTimer = setTimeout(hideToolbarWhenIdle, TOOLBAR_IDLE_MS);
  }
  for (const type of ['mousemove', 'pointerdown']) el.stage.addEventListener(type, showToolbar, { passive: true });

  // ---------------------------------------------------------------------------------------
  // Compatibility check
  // ---------------------------------------------------------------------------------------
  function addCheck(ok, label, detail) {
    const li = document.createElement('li');
    li.className = ok ? 'ok' : 'fail';
    const mark = document.createElement('span');
    mark.className = 'mark';
    mark.setAttribute('aria-hidden', 'true');
    mark.textContent = ok ? '✓' : '✗';
    const body = document.createElement('span');
    body.append(label + (ok ? '' : ' is not available'));
    if (detail) {
      const d = document.createElement('div');
      d.className = 'detail';
      d.textContent = detail;
      body.append(d);
    }
    li.append(mark, body);
    el.checks.append(li);
    return ok;
  }

  async function withTimeout(promise, ms) {
    let timer;
    const timeout = new Promise((_, reject) => { timer = setTimeout(() => reject(new Error('timed out')), ms); });
    try { return await Promise.race([promise, timeout]); } finally { clearTimeout(timer); }
  }

  async function checkCompatibility() {
    const problems = [];
    el.checks.hidden = false;
    el.checks.textContent = '';
    const wasmOk = typeof WebAssembly === 'object';
    const jspiOk = wasmOk && typeof WebAssembly.Suspending === 'function';
    if (!addCheck(jspiOk, 'WebAssembly JSPI', jspiOk ? '' : (wasmOk ? 'WebAssembly.Suspending is missing.' : 'WebAssembly is disabled.'))) {
      problems.push('WebAssembly JSPI');
    }
    let gpuOk = false;
    let gpuDetail = '';
    if (!navigator.gpu) {
      gpuDetail = window.isSecureContext ? 'navigator.gpu is missing.'
        : 'navigator.gpu is missing because this page is not a secure context. Use https:// or http://localhost.';
    } else {
      try {
        const adapter = await withTimeout(navigator.gpu.requestAdapter(), 10000);
        if (!adapter) {
          gpuDetail = 'requestAdapter() returned no adapter (no usable GPU or WebGPU is blocked).';
        } else {
          gpuOk = true;
          const info = adapter.info || null;
          gpuInfoText = info ? [info.vendor, info.architecture, info.device, info.description].filter(Boolean).join(' / ') || 'adapter present' : 'adapter present';
          gpuDetail = gpuInfoText;
        }
      } catch (e) {
        gpuDetail = 'requestAdapter() failed: ' + (e && e.message || e);
      }
    }
    if (!addCheck(gpuOk, 'WebGPU', gpuDetail)) problems.push('WebGPU');
    if (!gpuOk) gpuInfoText = 'unavailable: ' + gpuDetail;
    return problems;
  }

  function showIncompatible(problems) {
    setPhase('incompatible');
    el.progressArea.hidden = true;
    el.compatError.hidden = false;
    el.compatError.textContent = '';
    const strong = document.createElement('strong');
    strong.textContent = 'This browser cannot run the game. ';
    el.compatError.append(strong, 'Missing: ' + problems.join(' and ') + '. CrossingWASM needs WebGPU and WebAssembly JSPI ' +
      '(current Chrome or Edge on desktop; Firefox with both features enabled).');
  }

  // ---------------------------------------------------------------------------------------
  // Loading
  // ---------------------------------------------------------------------------------------
  let glueScript = DEFAULT_GLUE;
  let wasmUrl = 'CrossingWASM.wasm';
  let wasmHashed = false;
  let wasmSizes = { raw: 0, gz: 0, br: 0 };

  async function loadProduct() {
    try {
      const resp = await fetch(PRODUCTS_FILE, { cache: 'no-cache' });
      if (!resp.ok) return;
      const list = await resp.json();
      const p = Array.isArray(list) ? list[0] : null;
      if (!p || typeof p.glue !== 'string' || !/^[A-Za-z0-9_.\-]+\.js$/.test(p.glue)) return;
      glueScript = p.glue;
      wasmUrl = glueScript.replace(/\.js$/, '.wasm');
      if (typeof p.wasm === 'string' && /^[A-Za-z0-9_.\-]+\.wasm$/.test(p.wasm)) {
        wasmUrl = p.wasm;
        wasmHashed = true;
        const n = (v) => (Number.isSafeInteger(v) && v > 0 ? v : 0);
        wasmSizes = { raw: n(p.wasmSize), gz: n(p.wasmGzSize), br: n(p.wasmBrSize) };
      }
    } catch (e) {
      console.warn('ignoring ' + PRODUCTS_FILE + ': ' + (e && e.message || e));
    }
  }

  async function fetchWasm() {
    setStatus('Downloading the game…');
    setProgress(0);
    const resp = await fetch(wasmUrl, { cache: wasmHashed ? 'default' : 'no-cache' });
    if (!resp.ok) throw new Error('Could not download ' + wasmUrl + ' (HTTP ' + resp.status + ' ' + resp.statusText + ')');
    const encoding = (resp.headers.get('Content-Encoding') || '').trim().toLowerCase();
    const length = parseInt(resp.headers.get('Content-Length') || '0', 10) || 0;
    let total = wasmSizes.raw || (encoding ? 0 : length);
    if (!resp.body || !resp.body.getReader) {
      setProgress(null);
      return await resp.arrayBuffer();
    }
    const reader = resp.body.getReader();
    const chunks = [];
    let received = 0;
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      chunks.push(value);
      received += value.length;
      if (total && received > total) total = 0;
      setProgress(total ? received / total : null);
      setStatus('Downloading the game: ' + mib(received) + (total ? ' / ' + mib(total) : ''));
    }
    const bytes = new Uint8Array(received);
    let offset = 0;
    for (const c of chunks) { bytes.set(c, offset); offset += c.length; }
    setProgress(1);
    return bytes.buffer;
  }

  let wasmBinary = null;
  let maxDependencies = 0;
  let emStatus = '';
  const Module = {
    canvas: canvas,
    mkwProduct: { id: 'CrossingWASM', modRoot: null, modManifest: null },
    mkwStorageLockName: 'crossingwasm-saves',
    print: function () { console.log.apply(console, arguments); },
    printErr: function () { console.error.apply(console, arguments); },
    locateFile: function (path, prefix) {
      if (/\.wasm$/.test(path)) return wasmUrl;
      return (prefix || '') + path;
    },
    setStatus: function (text) {
      emStatus = text || '';
      if (phase !== 'starting' || !text) return;
      const m = /^(.*?)\s*\((\d+(?:\.\d+)?)\/(\d+)\)\s*$/.exec(text);
      if (m && Number(m[3]) > 0) {
        setProgress(Number(m[2]) / Number(m[3]));
        setStatus(m[1] + ' (' + m[2] + '/' + m[3] + ')');
      } else {
        setStatus(text);
      }
    },
    totalDependencies: 0,
    monitorRunDependencies: function (left) {
      this.totalDependencies = Math.max(this.totalDependencies, left);
      maxDependencies = this.totalDependencies;
      if (phase !== 'starting' || emStatus) return;
      if (left > 0) {
        setProgress(1 - left / maxDependencies);
        setStatus('Preparing (' + (maxDependencies - left) + '/' + maxDependencies + ')');
      } else {
        setProgress(null);
        setStatus('Starting…');
      }
    },
    onRuntimeInitialized: function () {
      wasRunning = true;
      setPhase('running');
      el.loader.hidden = true;
      el.toolbar.hidden = false;
      showToolbar();
      updateTouchPad();
      canvas.focus();
    },
    onAbort: function (what) {
      showError('Module.onAbort', 'Aborted: ' + (what == null ? '(no reason)' : formatArg(what)), new Error().stack);
    },
    onMkwStorageReadOnly: function (message) {
      showSaveBanner(message || "The game is open in another tab; progress here won't be saved.");
    },
    onMkwFatal: function (message) {
      showError('guest-fatal', message);
    },
    onExit: function (code) {
      if (code !== 0) showError('Module.onExit', 'The game exited with status ' + code);
    },
  };
  window.Module = Module;

  function showSaveBanner(message) {
    if ($('save-banner')) return;
    const bar = document.createElement('div');
    bar.id = 'save-banner';
    bar.setAttribute('role', 'status');
    bar.style.cssText = 'position:fixed;left:0;right:0;top:0;z-index:50;display:flex;gap:12px;align-items:center;' +
      'justify-content:center;padding:8px 16px;background:#3a2a0a;color:#ffe9b8;font-size:.9rem';
    const text = document.createElement('span');
    text.textContent = message;
    const close = document.createElement('button');
    close.type = 'button';
    close.className = 'chip';
    close.textContent = 'Dismiss';
    close.addEventListener('click', () => bar.remove());
    bar.append(text, close);
    document.body.append(bar);
  }

  function loadGlue() {
    return new Promise(function (resolve, reject) {
      const s = document.createElement('script');
      s.src = glueScript;
      s.async = true;
      s.onload = resolve;
      s.onerror = () => reject(new Error('Could not load ' + glueScript));
      document.body.appendChild(s);
    });
  }

  async function start() {
    el.start.hidden = true;
    el.startHint.hidden = true;
    el.progressArea.hidden = false;
    setPhase('starting');
    setProgress(null);
    setStatus('Starting…');
    Module.wasmBinary = wasmBinary;
    try {
      await loadGlue();
    } catch (e) {
      showError('startup', e && e.message || e, e && e.stack);
    }
  }
  el.start.addEventListener('click', start);
  el.start.addEventListener('keydown', (ev) => ev.stopPropagation());

  async function boot() {
    setStatus('Checking your browser…');
    setProgress(null);
    const problems = await checkCompatibility();
    if (problems.length) {
      showIncompatible(problems);
      return;
    }
    await loadProduct();
    setPhase('downloading');
    try {
      wasmBinary = await fetchWasm();
    } catch (e) {
      showError('download', e && e.message || e, e && e.stack);
      setStatus('Download failed.');
      return;
    }
    setPhase('ready');
    setStatus('Ready (' + mib(wasmBinary.byteLength) + ' downloaded).');
    el.start.hidden = false;
    el.startHint.hidden = false;
    el.start.focus();
  }

  renderBindings();
  boot().catch((e) => showError('boot', e && e.message || e, e && e.stack));
})();
