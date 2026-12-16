/**
 * Photograph the shipped Sherrin through the game's three.js renderer.
 *
 * Serves nothing itself: vite must already be serving aussies_rules_3d, and this
 * drives headless Chrome at tools/ball_review.html. The page loads ball.glb and
 * BallReadability, so the pixels are the mesh, scale, leather tint and orientation
 * the match uses, on a studio ground rather than the full stadium.
 *
 *   node tools/capture_ball_review.mjs --base http://127.0.0.1:5173 --out /tmp/ball --label BEFORE
 */
import { spawn } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';

const args = process.argv.slice(2);
function flag(name, fallback) {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
}

const base = flag('--base', 'http://127.0.0.1:5173');
const outDir = flag('--out', '/tmp/ball-review');
const label = flag('--label', 'BALL');
const tod = flag('--tod', '');
mkdirSync(outDir, { recursive: true });

const views = ['closeup', 'flight', 'inhand'];

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

async function waitForJson(url, attempts = 40) {
  for (let i = 0; i < attempts; i++) {
    try {
      const res = await fetch(url);
      if (res.ok) return await res.json();
    } catch {
      /* chrome still booting */
    }
    await sleep(150);
  }
  throw new Error('chrome debug port did not come up');
}

class Cdp {
  constructor(ws) {
    this.ws = ws;
    this.next = 1;
    this.pending = new Map();
    ws.addEventListener('message', (ev) => {
      const msg = JSON.parse(ev.data);
      if (msg.id && this.pending.has(msg.id)) {
        const { resolve, reject } = this.pending.get(msg.id);
        this.pending.delete(msg.id);
        if (msg.error) reject(new Error(JSON.stringify(msg.error)));
        else resolve(msg.result);
      }
    });
  }
  send(method, params = {}) {
    const id = this.next++;
    const body = JSON.stringify({ id, method, params });
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      this.ws.send(body);
    });
  }
}

const chrome = spawn('google-chrome', [
  '--headless=new',
  '--no-sandbox',
  '--disable-gpu',
  '--hide-scrollbars',
  '--force-device-scale-factor=1',
  '--window-size=1280,720',
  '--remote-debugging-port=9222',
  'about:blank',
], { stdio: 'ignore' });

try {
  const version = await waitForJson('http://127.0.0.1:9222/json/version');
  const browserWs = new WebSocket(version.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {
    browserWs.addEventListener('open', resolve);
    browserWs.addEventListener('error', reject);
  });
  const browser = new Cdp(browserWs);
  const { targetId } = await browser.send('Target.createTarget', { url: 'about:blank' });
  const targets = await waitForJson('http://127.0.0.1:9222/json/list');
  const pageTarget = targets.find((t) => t.id === targetId);
  if (!pageTarget) throw new Error('created target missing from /json/list');
  const pageWs = new WebSocket(pageTarget.webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {
    pageWs.addEventListener('open', resolve);
    pageWs.addEventListener('error', reject);
  });
  const pageCdp = new Cdp(pageWs);
  const page = (method, params = {}) => pageCdp.send(method, params);
  await page('Page.enable');
  await page('Runtime.enable');
  await page('Emulation.setDeviceMetricsOverride', {
    width: 1280, height: 720, deviceScaleFactor: 1, mobile: false,
  });

  for (const view of views) {
    const q = new URLSearchParams({ view, label: `${label} · ${view}` });
    if (tod) q.set('tod', tod);
    const url = `${base}/tools/ball_review.html?${q}`;
    await page('Page.navigate', { url });
    let ready = false;
    for (let i = 0; i < 80; i++) {
      await sleep(100);
      const result = await page('Runtime.evaluate', {
        expression: 'window.reviewReady === true',
        returnByValue: true,
      });
      if (result.result && result.result.value === true) {
        ready = true;
        break;
      }
    }
    if (!ready) throw new Error(`review page did not become ready for ${view}`);
    await sleep(150);
    const shot = await page('Page.captureScreenshot', { format: 'png' });
    const file = `${outDir}/${label.toLowerCase().replace(/\s+/g, '-')}-${view}.png`;
    writeFileSync(file, Buffer.from(shot.data, 'base64'));
    console.log(file);
    await page('Runtime.evaluate', { expression: 'window.reviewReady = false' });
  }
  pageWs.close();
  browserWs.close();
} finally {
  chrome.kill('SIGKILL');
}
