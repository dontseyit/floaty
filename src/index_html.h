#pragma once
#include <Arduino.h>

// Single self-contained page served from flash. No external assets - the ESP32
// is the only host, and it has no internet access to fetch anything from.
// It talks to the board over a WebSocket at /ws: text commands up (the same
// ones the serial console takes), state JSON down. See control.h.
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<title>FLOATY</title>
<style>
  :root {
    color-scheme: light dark;
    --accent: #2f6fed;
    --bg: #f4f5f7;
    --card: #ffffff;
    --line: #d9dce1;
    --text: #14161a;
    --muted: #666c76;
    --ok: #1a7f45;
    --off: #a8332a;
  }
  @media (prefers-color-scheme: dark) {
    :root {
      --accent: #6f9dff;
      --bg: #14161a;
      --card: #1e2127;
      --line: #333842;
      --text: #e9ecf1;
      --muted: #9aa2ae;
      --ok: #4cc98a;
      --off: #ff7a6e;
    }
  }
  * { box-sizing: border-box; }
  body {
    margin: 0;
    padding: 1rem;
    padding-bottom: max(1rem, env(safe-area-inset-bottom));
    background: var(--bg);
    color: var(--text);
    accent-color: var(--accent);
    font: 16px/1.5 system-ui, -apple-system, "Segoe UI", sans-serif;
    max-width: 40rem;
    margin-inline: auto;
  }
  header {
    display: flex;
    align-items: baseline;
    justify-content: space-between;
    gap: 1rem;
    margin-bottom: .75rem;
  }
  h1 { font-size: 1.125rem; margin: 0; letter-spacing: -0.01em; }
  #link { font-size: .8125rem; color: var(--muted); display: flex; align-items: center; gap: .4rem; }
  #dot { width: .55rem; height: .55rem; border-radius: 50%; background: var(--off); transition: background .2s; }
  #dot.up { background: var(--ok); }

  .card {
    background: var(--card);
    border: 1px solid var(--line);
    border-radius: .75rem;
    padding: 1rem;
    margin-bottom: .75rem;
  }
  h2 {
    font-size: .75rem;
    text-transform: uppercase;
    letter-spacing: .06em;
    color: var(--muted);
    margin: 0 0 .625rem;
  }
  .row { display: flex; align-items: baseline; justify-content: space-between; margin-bottom: .25rem; }
  .name { font-weight: 600; }
  .pin { font-size: .8125rem; color: var(--muted); font-weight: 400; }
  .row output { font-variant-numeric: tabular-nums; font-size: 1.5rem; font-weight: 600; letter-spacing: -0.02em; }

  input[type=range] { width: 100%; height: 2rem; margin: 0; }
  .srow {
    display: grid;
    grid-template-columns: 5.25rem 1fr 7.5rem;
    align-items: center;
    gap: .625rem;
  }
  .srow label { font-size: .8125rem; color: var(--muted); }
  .srow output {
    text-align: right;
    font-size: .875rem;
    font-weight: 600;
    font-variant-numeric: tabular-nums;
    white-space: nowrap;
  }
  .ticks {
    display: flex;
    justify-content: space-between;
    margin: -.375rem 8.125rem .25rem 5.875rem;
    font-size: .6875rem;
    color: var(--muted);
  }
  .label { font-size: .8125rem; color: var(--muted); margin: .625rem 0 .25rem; }

  .btns { display: flex; flex-wrap: wrap; gap: .5rem; margin-top: .75rem; }
  button {
    flex: 1 1 auto;
    min-width: 5.5rem;
    min-height: 2.75rem;
    padding: .5rem .75rem;
    font: inherit;
    font-size: .9375rem;
    color: var(--text);
    background: var(--card);
    border: 1px solid var(--line);
    border-radius: .5rem;
    cursor: pointer;
    touch-action: manipulation;
  }
  button:hover { border-color: var(--accent); }
  button[aria-pressed=true], button.down {
    background: var(--accent);
    border-color: var(--accent);
    color: #fff;
  }
  button:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
  button.stop { border-color: var(--off); color: var(--off); font-weight: 700; }

  /* Tabs */
  [role=tablist] { display: flex; gap: .375rem; margin-bottom: .75rem; }
  [role=tab] { min-width: 0; }
  [role=tab][aria-selected=true] { background: var(--accent); border-color: var(--accent); color: #fff; }

  /* Segmented switch */
  .seg { display: flex; border: 1px solid var(--line); border-radius: .5rem; overflow: hidden; margin: .375rem 0; }
  .seg button { border: 0; border-radius: 0; min-width: 0; min-height: 2.5rem; font-size: .875rem; }
  .seg button + button { border-left: 1px solid var(--line); }

  /* Hold-to-move buttons: a finger held down must not select text, open the
     long-press callout or scroll the page. */
  .hold {
    touch-action: none;
    -webkit-user-select: none;
    user-select: none;
    -webkit-touch-callout: none;
    -webkit-tap-highlight-color: transparent;
  }
  .pad { display: grid; grid-template-columns: repeat(3, 1fr); gap: .5rem; margin-bottom: .75rem; }
  .pad button { min-height: 5rem; font-size: 1.5rem; line-height: 1.1; }
  .pad small { display: block; font-size: .8125rem; font-weight: 600; margin-top: .25rem; }
  .bigstop { width: 100%; min-height: 3.25rem; font-size: 1.0625rem; margin-top: .75rem; }

  details { border-top: 1px solid var(--line); padding: .5rem 0; }
  details:first-of-type { border-top: 0; }
  summary {
    display: flex;
    justify-content: space-between;
    gap: .75rem;
    cursor: pointer;
    min-height: 2.25rem;
    align-items: center;
    font-weight: 600;
  }
  summary .sum { font-weight: 400; font-size: .8125rem; color: var(--muted); font-variant-numeric: tabular-nums; }
  .hint { font-size: .8125rem; color: var(--muted); margin: .625rem 0 0; }
  .warn { font-size: .8125rem; color: var(--off); margin: .5rem 0 0; }
  @media (max-width: 26rem) {
    .srow { grid-template-columns: 4.5rem 1fr 6.75rem; gap: .5rem; }
    .ticks { margin-inline: 5rem 7.25rem; }
  }
  @media (prefers-reduced-motion: reduce) {
    * { transition: none !important; }
  }
</style>
</head>
<body>

<header>
  <h1>FLOATY</h1>
  <div id="link"><span id="dot"></span><span id="linktext">connecting</span></div>
</header>

<div role="tablist" aria-label="Console">
  <button role="tab" id="tab-drive" aria-controls="drive" aria-selected="true">Drive</button>
  <button role="tab" id="tab-manual" aria-controls="manual" aria-selected="false">Manual</button>
  <button role="tab" id="tab-setup" aria-controls="setup" aria-selected="false">Setup</button>
</div>

<section id="drive" role="tabpanel" aria-labelledby="tab-drive">
  <div class="card">
    <div class="pad">
      <span></span><button class="hold" data-hold="fwd">&#9650;<small>Forward</small></button><span></span>
      <button class="hold" data-hold="left">&#8634;<small>Turn L</small></button>
      <button class="hold" data-hold="up">&#10514;<small>Up</small></button>
      <button class="hold" data-hold="right">&#8635;<small>Turn R</small></button>
      <span></span><button class="hold" data-hold="back">&#9660;<small>Back</small></button><span></span>
    </div>
    <div class="srow"><label for="speed-d">Speed</label><input type="range" id="speed-d" class="speed" step="1"><output for="speed-d"></output></div>
    <button class="stop bigstop" data-stop>STOP</button>
    <p class="hint">Hold a button to move, let go to stop. To switch without stopping,
      press the new button with a second finger.</p>
  </div>
</section>

<section id="manual" role="tabpanel" aria-labelledby="tab-manual" hidden>
  <div id="manual-wings"></div>
  <div class="card">
    <div class="srow"><label for="speed-m">Speed</label><input type="range" id="speed-m" class="speed" step="1"><output for="speed-m"></output></div>
    <div id="manual-shared"></div>
    <p class="warn" id="warn-m" hidden>The push stroke is faster than the servos can move, so the flap will be shallower.</p>
    <div class="btns">
      <button id="run" data-cmd="run">&#9654; Start flapping</button>
      <button class="stop" data-stop>Stop</button>
    </div>
    <p class="hint">While stopped, dragging Reference moves that wing there.</p>
  </div>
</section>

<section id="setup" role="tabpanel" aria-labelledby="tab-setup" hidden>
  <div class="card">
    <h2>Wings</h2>
    <div class="label">Left wing is</div>
    <div class="seg" role="group" aria-label="Left wing is" data-k="left">
      <button type="button" data-v="1">Servo 1 &middot; GPIO4</button>
      <button type="button" data-v="2">Servo 2 &middot; GPIO5</button>
    </div>
    <div id="setup-wings"></div>
    <div class="btns">
      <button data-cmd="pose 0">Back 0&deg;</button>
      <button data-cmd="pose 90">Down 90&deg;</button>
      <button data-cmd="pose 180">Fwd 180&deg;</button>
    </div>
    <p class="hint">Back and Fwd: both wings should point the same way. If one points
      the other way, flip its Direction. Down: adjust each Trim until both wings
      point straight down. If turns go the wrong way, flip "Left wing is".</p>
  </div>
  <div class="card">
    <h2>Drive motions</h2>
    <div id="presets"></div>
  </div>
  <div class="card">
    <h2>Power</h2>
    <div class="btns" style="margin-top:0">
      <button id="att" data-cmd="a">Attach</button>
      <button id="det" data-cmd="d">Detach (limp)</button>
    </div>
  </div>
</section>

<script>
// Pure helpers, no DOM: test/page_check.mjs runs this block in node.

// One hold at a time. Pressing another button switches to it; releasing the
// active one (or cancel: page hidden, link dropped, tab switched) stops.
// Losing focus only ends a keyboard hold: a finger on the pad keeps driving
// while another finger touches the speed slider.
function makeHold(send) {
  let active = null, viaKey = false;
  return {
    press(id, key = false) { active = id; viaKey = key; send('drive ' + id); },
    release(id) { if (active === id) { active = null; send('x'); } },
    blur(id) { if (viaKey) this.release(id); },
    cancel() { if (active !== null) { active = null; send('x'); } },
    get active() { return active; },
  };
}
// Speed sliders hold flaps/s * 100 so dragging right is faster; the board
// stores the cycle time in ms.
function speedToCycle(v) { return Math.min(6000, Math.max(300, Math.round(100000 / v))); }
function cycleToSpeed(ms) { return Math.round(100000 / ms); }
// A GH-S37D manages roughly 600 deg/s. Beyond that the wing turns back early.
function tooFast(amp, split, cycleMs) {
  const t = cycleMs * Math.min(split, 100 - split) / 100;
  return 2 * amp / (t / 1000) > 600;
}
</script>

<script>
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];

// ---- markup for the repeated controls
const TICKS = '<div class="ticks" aria-hidden="true"><span>back</span><span>down</span><span>fwd</span></div>';
const OPP = [['0', 'Together'], ['1', 'Opposite']];
const slider = (k, label, min, max, fmt) => {
  const id = 'k-' + k.replace('.', '-');
  return `<div class="srow"><label for="${id}">${label}</label>` +
    `<input type="range" id="${id}" min="${min}" max="${max}" step="1" data-k="${k}" data-fmt="${fmt}">` +
    `<output for="${id}"></output></div>`;
};
const seg = (k, label, opts) => `<div class="seg" role="group" aria-label="${label}" data-k="${k}">` +
  opts.map(([v, l]) => `<button type="button" data-v="${v}">${l}</button>`).join('') + '</div>';

$('#manual-wings').innerHTML = [['L', 'Left'], ['R', 'Right']].map(([w, name]) =>
  `<div class="card"><div class="row"><span class="name">${name} wing</span><output id="w${w.toLowerCase()}">&ndash;</output></div>` +
  slider('ref' + w, 'Reference', 0, 180, 'deg') + TICKS + slider('amp' + w, 'Flap &plusmn;', 0, 90, 'pm') + '</div>').join('');

$('#manual-shared').innerHTML = slider('split', 'Push', 20, 80, 'split') + seg('opp', 'Wings sweep', OPP);

$('#setup-wings').innerHTML = [['L', 'Left'], ['R', 'Right']].map(([w, name]) =>
  `<div class="label">${name} wing <span class="pin" data-servo="${w}"></span></div>` +
  seg('rev' + w, name + ' wing direction', [['0', 'Normal'], ['1', 'Reversed']]) +
  slider('trim' + w, 'Trim', -20, 20, 'trim')).join('');

const PRESETS = [
  ['fwd', 'Forward', [['fwd', 'Hold: Try']]],
  ['back', 'Back', [['back', 'Hold: Try']]],
  ['up', 'Up', [['up', 'Hold: Try']]],
  ['turn', 'Turn', [['left', 'Hold: Try L'], ['right', 'Hold: Try R']]],
];
$('#presets').innerHTML = PRESETS.map(([k, name, tries]) =>
  `<details data-preset="${k}"><summary><span>${name}</span><span class="sum"></span></summary>` +
  slider(k + '.ref', 'Reference', 0, 180, 'deg') + TICKS + slider(k + '.amp', 'Flap &plusmn;', 0, 90, 'pm') +
  slider(k + '.split', 'Push', 20, 80, 'split') + seg(k + '.opp', name + ' wings sweep', OPP) +
  '<p class="warn" hidden>The push stroke is faster than the servos can move, so the flap will be shallower.</p>' +
  '<div class="btns">' + tries.map(([id, l]) => `<button class="hold" data-hold="${id}">${l}</button>`).join('') +
  '</div>' + (k === 'turn' ? '<p class="hint">Turn R is Turn L mirrored.</p>' : '') + '</details>').join('');

// ---- link
let ws = null, st = null, lastRx = 0, backoff = 500;
const send = (cmd) => { if (ws && ws.readyState === 1) ws.send(cmd); };
const hold = makeHold(send);

function connect() {
  const s = new WebSocket('ws://' + location.host + '/ws');
  ws = s;
  lastRx = Date.now();   // also bounds how long a connect attempt may hang
  s.onopen = () => { backoff = 500; setLink(); };
  s.onmessage = (e) => {
    lastRx = Date.now();
    let m;
    try { m = JSON.parse(e.data); } catch { return; }
    applyState(m);
  };
  s.onclose = () => drop(s);
}

// Gives up on a socket and schedules a fresh one. Never resumes a hold: the
// board has stopped by itself, and moving again takes a new press.
function drop(s) {
  if (ws !== s) return;
  hold.cancel();
  showHeld();
  ws = null;
  s.onclose = s.onmessage = null;
  try { s.close(); } catch {}
  setLink();
  setTimeout(connect, backoff);
  backoff = Math.min(backoff * 2, 2000);
}

// Heartbeat up, and a socket silent for 2.5 s counts as dead (the board sends
// state at least once a second).
setInterval(() => {
  send('ping');
  if (ws && Date.now() - lastRx > 2500) drop(ws);
}, 250);

function setLink() {
  const up = !!(ws && ws.readyState === 1 && st);
  $('#dot').classList.toggle('up', up);
  $('#linktext').textContent = !up ? (st ? 'reconnecting' : 'connecting')
    : (st.mode === 'stop' && st.why === 'link') ? 'stopped: link lost' : 'connected';
}

document.addEventListener('visibilitychange', () => { if (document.hidden) { hold.cancel(); showHeld(); } });
addEventListener('pagehide', () => hold.cancel());

// ---- tabs
for (const t of $$('[role=tab]')) {
  t.addEventListener('click', () => {
    hold.cancel();
    showHeld();
    for (const u of $$('[role=tab]')) {
      const on = u === t;
      u.setAttribute('aria-selected', String(on));
      $('#' + u.getAttribute('aria-controls')).hidden = !on;
    }
  });
}

// ---- hold-to-move (Drive pad and Setup "Try" buttons)
function showHeld() {
  for (const b of $$('[data-hold]')) b.classList.toggle('down', hold.active === b.dataset.hold);
}
for (const b of $$('[data-hold]')) {
  const id = b.dataset.hold;
  const up = () => { hold.release(id); showHeld(); };
  b.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    if (b.setPointerCapture) b.setPointerCapture(e.pointerId);
    hold.press(id);
    showHeld();
  });
  for (const t of ['pointerup', 'pointercancel', 'pointerleave', 'lostpointercapture']) b.addEventListener(t, up);
  b.addEventListener('blur', () => { hold.blur(id); showHeld(); });
  b.addEventListener('contextmenu', (e) => e.preventDefault());
  b.addEventListener('keydown', (e) => {
    if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) { e.preventDefault(); hold.press(id, true); showHeld(); }
  });
  b.addEventListener('keyup', (e) => { if (e.key === ' ' || e.key === 'Enter') up(); });
}
for (const b of $$('[data-stop]')) b.addEventListener('click', () => { hold.cancel(); showHeld(); send('x'); });
for (const b of $$('[data-cmd]')) b.addEventListener('click', () => send(b.dataset.cmd));

// ---- settings controls
// data-k names a "set" key. trimL/revL etc. follow the servo that wing uses.
const servoOf = (w) => w === 'L' ? st.left : 3 - st.left;
const servoKey = (k) => /^(trim|rev)([LR])$/.exec(k);
function getVal(k) {
  if (k === 'left') return st.left;
  const m = servoKey(k);
  if (m) return st[m[1]][servoOf(m[2]) - 1];
  const [a, b] = k.split('.');
  return b ? st.p[a][b] : st.m[k];
}
function wireKey(k) { const m = servoKey(k); return m ? m[1] + servoOf(m[2]) : k; }
function fmtVal(fmt, v) {
  v = +v;
  if (fmt === 'pm') return '±' + v + '°';
  if (fmt === 'split') return 'fwd ' + v + ' / back ' + (100 - v);
  if (fmt === 'trim') return (v > 0 ? '+' : '') + v + '°';
  return v + '°';
}
const showOut = (el) => { el.nextElementSibling.textContent = fmtVal(el.dataset.fmt, el.value); };
const showSpeed = (el) => { el.nextElementSibling.textContent = (el.value / 100).toFixed(2) + '/s'; };

// A slider the user is touching, or touched in the last moment, is theirs:
// incoming state must not yank the thumb back to a stale value.
const touched = new WeakMap();
for (const el of $$('input[type=range]')) {
  el.addEventListener('pointerdown', () => { el.dataset.drag = '1'; });
  const release = () => { el.dataset.drag = ''; };
  el.addEventListener('pointerup', release);
  el.addEventListener('pointercancel', release);
  el.addEventListener('input', () => touched.set(el, performance.now()));
}
const busy = (el) => el.dataset.drag === '1' || performance.now() - (touched.get(el) || 0) < 800;
const setIdle = (el, v) => { if (!busy(el)) el.value = v; };

for (const el of $$('input[data-k]')) {
  el.addEventListener('input', () => {
    showOut(el);
    if (st) send('set ' + wireKey(el.dataset.k) + ' ' + el.value);
  });
}
for (const el of $$('input.speed')) {
  el.addEventListener('input', () => {
    for (const o of $$('input.speed')) { o.value = el.value; showSpeed(o); }
    send('set cycle ' + speedToCycle(+el.value));
  });
}
for (const g of $$('.seg[data-k]')) {
  for (const b of $$('button', g)) {
    b.addEventListener('click', () => { if (st) send('set ' + wireKey(g.dataset.k) + ' ' + b.dataset.v); });
  }
}

// ---- state from the board
function applyState(s) {
  st = s;
  setLink();
  $('#wl').textContent = s.wl + '°';
  $('#wr').textContent = s.wr + '°';
  for (const el of $$('input[data-k]')) { setIdle(el, getVal(el.dataset.k)); showOut(el); }
  for (const g of $$('.seg[data-k]')) {
    const v = String(getVal(g.dataset.k));
    for (const b of $$('button', g)) b.setAttribute('aria-pressed', String(b.dataset.v === v));
  }
  for (const el of $$('input.speed')) {
    el.min = cycleToSpeed(s.cmax);
    el.max = cycleToSpeed(s.cmin);
    setIdle(el, cycleToSpeed(s.cycle));
    showSpeed(el);
  }
  for (const b of $$('[data-hold]')) {
    b.setAttribute('aria-pressed', String(s.mode === 'drive' && s.drive === b.dataset.hold));
  }
  $('#run').setAttribute('aria-pressed', String(s.mode === 'manual'));
  $('#att').setAttribute('aria-pressed', String(s.att));
  $('#det').setAttribute('aria-pressed', String(!s.att));
  for (const el of $$('[data-servo]')) {
    const n = servoOf(el.dataset.servo);
    el.textContent = '(Servo ' + n + ' · GPIO' + (n === 1 ? 4 : 5) + ')';
  }
  $('#warn-m').hidden = !tooFast(Math.max(s.m.ampL, s.m.ampR), s.m.split, s.cycle);
  for (const d of $$('[data-preset]')) {
    const p = s.p[d.dataset.preset];
    $('.sum', d).textContent = p.ref + '° ±' + p.amp + ' · ' + p.split + '/' + (100 - p.split) +
      ' · ' + (p.opp ? 'opposite' : 'together');
    $('.warn', d).hidden = !tooFast(p.amp, p.split, s.cycle);
  }
}

connect();
</script>
</body>
</html>
)rawliteral";
