// Konvex - harmonic exciter by Skeptik Audio
// Copyright (C) 2026 Skeptik Audio
// SPDX-License-Identifier: AGPL-3.0-only
// Free and open source: see LICENSE for the full terms (no warranty).

// Knob mouse rules check -- Konvex (Skeptik Audio template).   Run:  node Tests/knob_mouse_check.js
//
// Loads the real Source/ui/public/index.html in headless Edge and drives it with
// real (CDP-dispatched) mouse and keyboard input. Enforces the Skeptik knob rules:
//   - double-click a knob opens a type-in box: Enter applies, Escape cancels,
//     clicking away applies, garbage is ignored, out-of-range values are clamped;
//   - double-click does NOT reset;
//   - right-click a knob resets it to its default, without the browser's own
//     context menu ("Save image as..." on canvas knobs);
//   - a right-button drag does not move a knob;
//   - right-click anywhere else is swallowed too (no browser menu in a plugin).
//
// Needs Microsoft Edge (Windows) and Node 22+; skips itself (exit 0) where Edge is missing.
//
// ---- per-plugin configuration -------------------------------------------------
const CONFIG = {
  page: '../Source/ui/public/index.html',
  // One entry per knob. sel: CSS selector. def: its default, as read by valueOf.
  // typeIn: [text typed into the box, value expected afterwards (as read by valueOf)].
  // Use the units the knob's READOUT shows (%, Hz, dB, 2x...), not the raw param range.
  knobs: [
    { sel: '#kEffect', def: 0, typeIn: ['75', 75] },
    { sel: '#kCurve',  def: 0, typeIn: ['-20', -20] },
    { sel: '#kInGain', def: 0, typeIn: ['6', 6] },
    { sel: '#kGain',   def: 0, typeIn: ['-3', -3] },
  ],
  // Out-of-range text for the FIRST knob and the value it must clamp to.
  clamp: ['9999', 100],
  // Page expression returning a knob's current value; `el` is the knob element.
  valueOf: `params[el.id[1].toLowerCase() + el.id.slice(2)]`,   // kInGain -> params.inGain
  // Selector of the type-in box the page creates on double-click.
  inputSel: '.val-input',
  // Non-knob places to right-click (displays, labels, background).
  otherRightClickSels: ['#plugin', '.kl'],
  // A plain spot to click to dismiss the type-in box (must not be a knob).
  neutralSel: '.kl',
};
// ------------------------------------------------------------------------------

const { spawn } = require('child_process');
const fs = require('fs');
const path = require('path');
const os = require('os');

if (!CONFIG.knobs.length) { console.log('FAIL: fill CONFIG.knobs'); process.exit(1); }
const EDGE = [
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Microsoft/Edge/Application/msedge.exe',
].find(p => fs.existsSync(p));
if (!EDGE) { console.log('SKIP: Microsoft Edge not found'); process.exit(0); }

const page = 'file:///' + path.resolve(__dirname, CONFIG.page).replace(/\\/g, '/');
const port = 9300 + Math.floor(Math.random() * 500);
const userDir = fs.mkdtempSync(path.join(os.tmpdir(), 'skeptik-knob-'));
const edge = spawn(EDGE, ['--headless=new', '--disable-gpu', `--remote-debugging-port=${port}`,
  `--user-data-dir=${userDir}`, 'about:blank'], { stdio: 'ignore' });

// Kill Edge's WHOLE process tree -- edge.kill() alone leaves orphaned renderers behind.
function killEdge() {
  const cp = require('child_process');
  try { cp.execSync(`taskkill /pid ${edge.pid} /T /F`, { stdio: 'ignore' }); }
  catch (e) { try { edge.kill(); } catch (e2) {} }
  try {
    const ps = "Get-CimInstance Win32_Process -Filter \"Name='msedge.exe'\" | Where-Object { $_.CommandLine -like '*" + path.basename(userDir) + "*' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }";
    cp.execFileSync('powershell', ['-NoProfile', '-Command', ps], { stdio: 'ignore' });
  } catch (e) {}
}
const sleep = ms => new Promise(r => setTimeout(r, ms));
let failures = 0;
function check(name, ok, info) { if (!ok) { failures++; console.log('FAIL', name, info ?? ''); } else console.log('ok  ', name); }
const near = (a, b) => Math.abs(a - b) < 1e-6 * Math.max(1, Math.abs(b));

(async () => {
  let targets;
  for (let i = 0; i < 50; i++) {
    try { targets = await (await fetch(`http://127.0.0.1:${port}/json`)).json(); if (targets.length) break; } catch (e) {}
    await sleep(200);
  }
  const ws = new WebSocket(targets.find(t => t.type === 'page').webSocketDebuggerUrl);
  await new Promise(r => ws.addEventListener('open', r));
  let id = 0; const pending = new Map();
  ws.addEventListener('message', m => { const d = JSON.parse(m.data); if (d.id && pending.has(d.id)) { pending.get(d.id)(d); pending.delete(d.id); } });
  const send = (method, params = {}) => new Promise(r => { const i = ++id; pending.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
  const evalJs = async expr => (await send('Runtime.evaluate', { expression: expr, returnByValue: true })).result.result.value;

  await send('Page.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 1200, height: 900, deviceScaleFactor: 1, mobile: false });
  // Record whether each context-menu event was cancelled by the page.
  await send('Page.addScriptToEvaluateOnNewDocument', { source:
    `window.__menus=[];addEventListener('contextmenu',e=>{setTimeout(()=>window.__menus.push(e.defaultPrevented),0)});` });
  await send('Page.navigate', { url: page });
  await sleep(1800);

  const centre = async sel => evalJs(`(() => { const r = document.querySelector(${JSON.stringify(sel)}).getBoundingClientRect(); return { x: r.left + r.width / 2, y: r.top + r.height / 2 }; })()`);
  const value = sel => evalJs(`(() => { const el = document.querySelector(${JSON.stringify(sel)}); return ${CONFIG.valueOf}; })()`);
  const hasInput = () => evalJs(`!!document.querySelector(${JSON.stringify(CONFIG.inputSel)})`);

  async function click(pt, button = 'left', clickCount = 1) {
    const buttons = button === 'left' ? 1 : 2;
    await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: pt.x, y: pt.y });
    await send('Input.dispatchMouseEvent', { type: 'mousePressed', x: pt.x, y: pt.y, button, buttons, clickCount });
    await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x: pt.x, y: pt.y, button, buttons: 0, clickCount });
  }
  async function dblclick(pt) { await click(pt, 'left', 1); await click(pt, 'left', 2); await sleep(50); }
  async function key(k) {
    const code = { Enter: 13, Escape: 27 }[k];
    await send('Input.dispatchKeyEvent', { type: 'rawKeyDown', key: k, code: k, windowsVirtualKeyCode: code });
    await send('Input.dispatchKeyEvent', { type: 'keyUp', key: k, code: k, windowsVirtualKeyCode: code });
    await sleep(50);
  }
  async function typeIn(sel, text, finish = 'Enter') {
    await dblclick(await centre(sel));
    const open = await hasInput();
    check(`${sel}: double-click opens type-in box`, open);
    if (!open) return;
    await send('Runtime.evaluate', { expression: `document.querySelector(${JSON.stringify(CONFIG.inputSel)}).select()` });
    await send('Input.insertText', { text });
    if (finish === 'away') { await click(await centre(CONFIG.neutralSel)); await sleep(50); }
    else await key(finish);
    check(`${sel}: box closes (${finish})`, !(await hasInput()));
  }

  // ---- double-click: type a value ----
  for (const k of CONFIG.knobs) {
    await typeIn(k.sel, k.typeIn[0]);
    const v = await value(k.sel);
    check(`${k.sel}: typed "${k.typeIn[0]}" -> ${k.typeIn[1]}`, near(v, k.typeIn[1]), v);
    check(`${k.sel}: double-click does not reset`, !near(k.def, k.typeIn[1]) ? !near(v, k.def) : true, v);
  }
  const first = CONFIG.knobs[0];
  const before = await value(first.sel);
  await typeIn(first.sel, 'zzz');
  check('garbage text is ignored', near(await value(first.sel), before), await value(first.sel));
  await typeIn(first.sel, first.typeIn[0] === '1' ? '2' : '1', 'Escape');
  check('Escape cancels', near(await value(first.sel), before), await value(first.sel));
  await typeIn(first.sel, CONFIG.clamp[0], 'away');
  check(`clicking away applies, out-of-range clamps to ${CONFIG.clamp[1]}`, near(await value(first.sel), CONFIG.clamp[1]), await value(first.sel));

  // ---- right-click: reset to default ----
  for (const k of CONFIG.knobs) {
    await click(await centre(k.sel), 'right');
    await sleep(50);
    const v = await value(k.sel);
    check(`${k.sel}: right-click resets to default ${k.def}`, near(v, k.def), v);
  }
  // A right-button drag must not move the knob.
  const c = await centre(first.sel);
  await send('Input.dispatchMouseEvent', { type: 'mousePressed', x: c.x, y: c.y, button: 'right', buttons: 2, clickCount: 1 });
  await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x: c.x, y: c.y - 60, button: 'right', buttons: 2 });
  await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x: c.x, y: c.y - 60, button: 'right', buttons: 0, clickCount: 1 });
  await sleep(50);
  check('right-button drag does not move the knob', near(await value(first.sel), first.def), await value(first.sel));

  // ---- no browser context menu anywhere ----
  for (const sel of CONFIG.otherRightClickSels) await click(await centre(sel), 'right');
  await sleep(50);
  const menus = await evalJs('window.__menus.slice()');
  check('every right-click had its browser context menu cancelled', menus.length > 0 && menus.every(Boolean), JSON.stringify(menus));

  killEdge();
  console.log(failures ? `${failures} FAILED` : 'all knob mouse checks passed');
  process.exit(failures ? 1 : 0);
})().catch(e => { console.error(e); killEdge(); process.exit(1); });
