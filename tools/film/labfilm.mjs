// Film the panel's Lab tab: one screenshot every `every` ms for `secs` seconds, through Chrome's DevTools.
// node labfilm.mjs <port> <outdir> <secs> <everyMs> <width> <height>
import { writeFileSync, mkdirSync } from 'node:fs';
const [port, outdir, secs, every, w, h] = process.argv.slice(2);
mkdirSync(outdir, { recursive: true });
const sleep = ms => new Promise(r => setTimeout(r, ms));
let tabs;
for (let i = 0; i < 50; i++) { try { tabs = await (await fetch(`http://127.0.0.1:${port}/json`)).json(); break; } catch { await sleep(200); } }
const page = tabs.find(t => t.type === 'page');
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise(r => ws.addEventListener('open', r));
let id = 0; const pend = new Map();
ws.addEventListener('message', e => { const m = JSON.parse(e.data); if (m.id && pend.has(m.id)) { pend.get(m.id)(m.result); pend.delete(m.id); } });
const send = (method, params = {}) => new Promise(r => { const i = ++id; pend.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
await send('Emulation.setDeviceMetricsOverride', { width: +w, height: +h, deviceScaleFactor: 1, mobile: false });
await send('Page.navigate', { url: 'http://127.0.0.1:8080/#lab' });
await sleep(4000);
const t0 = Date.now();
let n = 0;
while (Date.now() - t0 < +secs * 1000) {
  const due = t0 + n * +every;
  if (Date.now() < due) await sleep(due - Date.now());
  const shot = await send('Page.captureScreenshot', { format: 'png' });
  writeFileSync(`${outdir}/f${String(n).padStart(4, '0')}.png`, Buffer.from(shot.data, 'base64'));
  n++;
}
writeFileSync(`${outdir}/frames.txt`, `${n} frames over ${secs} s\n`);
ws.close(); process.exit(0);
