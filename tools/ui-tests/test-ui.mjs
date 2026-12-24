import { spawn } from 'node:child_process';
import { mkdirSync } from 'node:fs';
import { setTimeout as sleep } from 'node:timers/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright-core';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, '..', '..');
const SHOTS = process.env.USTEPPER_SCREENSHOTS || path.resolve('D:\\Onedrive\\Stuff\\Projekter\\uStepper\\S-line\\Accessories\\Shields\\WiFi\\wifi32c3\\screenshots');
const CHROME = process.env.CHROME_PATH || 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe';
const BASE = 'http://127.0.0.1:8765';
const TOKEN = 'mock-token-123';
const PASSWORD = 'mockpass';

function startMock() {
  const py = spawn('python', ['mock_server.py'], { cwd: HERE, stdio: ['ignore', 'pipe', 'pipe'] });
  py.stderr.on('data', (d) => process.stderr.write('[mock] ' + d));
  return py;
}

async function waitForServer() {
  for (let i = 0; i < 40; i++) {
    try {
      const r = await fetch(BASE + '/api/info');
      if (r.ok) return;
    } catch (_) {}
    await sleep(150);
  }
  throw new Error('mock server did not start');
}

async function events() {
  const r = await fetch(BASE + '/api/_test/events', { headers: { 'X-Auth': TOKEN } });
  return (await r.json()).events;
}

async function resetEvents() {
  await fetch(BASE + '/api/_test/reset', { method: 'POST', headers: { 'X-Auth': TOKEN, 'Content-Type': 'application/json' }, body: '{}' });
}

function assert(cond, msg) {
  if (!cond) throw new Error('ASSERT: ' + msg);
  console.log('PASS', msg);
}

async function dragSlider(page, selector, fromFrac, toFrac, holdMs = 500) {
  const el = page.locator(selector);
  await el.waitFor({ state: 'visible' });
  await el.scrollIntoViewIfNeeded();
  const box = await el.boundingBox();
  if (!box) throw new Error(`No bounding box for ${selector}`);
  const y = box.y + box.height / 2;
  const x0 = box.x + 14 + (box.width - 28) * fromFrac;
  const x1 = box.x + 14 + (box.width - 28) * toFrac;
  await page.mouse.move(x0, y);
  await page.mouse.down();
  await sleep(120);
  await page.mouse.move(x1, y, { steps: 8 });
  await sleep(holdMs);
  await page.mouse.up();
  await sleep(180);
}

async function holdButton(page, selector, holdMs = 450) {
  const el = page.locator(selector);
  const box = await el.boundingBox();
  if (!box) throw new Error(`No box for ${selector}`);
  await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
  await page.mouse.down();
  await sleep(holdMs);
  await page.mouse.up();
  await sleep(180);
}

const mock = startMock();
let browser;
try {
  await waitForServer();
  mkdirSync(SHOTS, { recursive: true });
  browser = await chromium.launch({ executablePath: CHROME, headless: true, args: ['--no-sandbox', '--disable-gpu'] });
  const context = await browser.newContext({ viewport: { width: 1440, height: 1050 }, deviceScaleFactor: 1 });
  const page = await context.newPage();
  const pageErrors = [];
  page.on('pageerror', (e) => pageErrors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') pageErrors.push('console: ' + m.text()); });
  page.on('dialog', (d) => d.accept());

  // Login
  await page.goto(BASE + '/', { waitUntil: 'domcontentloaded' });
  await page.locator('#loginPassword').waitFor({ state: 'visible' });
  await page.locator('#loginPassword').fill(PASSWORD);
  await page.locator('#loginForm button[type=submit]').click();
  await page.locator('#main').waitFor({ state: 'visible' });
  await page.waitForFunction(() => document.querySelector('#linkPill')?.textContent.includes('S32 connected'), null, { timeout: 8000 });
  assert((await page.locator('#deviceName').textContent()).includes('Hallway actuator'), 'device name appears after login');
  // Full-page product screenshots look cleaner without captured toasts and
  // with the sticky header rendered in its natural document position.
  await page.addStyleTag({ content: '.toast-stack{display:none!important}.topbar{position:static!important}' });

  // Control page in spring mode
  await page.locator('.mode-btn[data-mode="spring"]').click();
  await sleep(250);
  await page.locator('#targetInput').fill('24');
  await page.locator('#goBtn').click();
  await sleep(1600);
  assert(await page.locator('.mode-btn[data-mode="spring"]').evaluate((e) => e.classList.contains('active')), 'spring mode is selected');
  assert((await page.locator('#positionValue').textContent()).trim().length > 0, 'position readout is populated');
  await page.screenshot({ path: path.join(SHOTS, 'ui-control.png'), fullPage: true });

  // Live position stream
  await resetEvents();
  await dragSlider(page, '#targetSlider', 0.54, 0.72, 600);
  let ev = await events();
  const posStreams = ev.filter((e) => e.path === '/api/stream' && e.body.control === 1);
  assert(posStreams.length >= 4, `position slider streamed live updates (${posStreams.length})`);
  assert(posStreams[posStreams.length - 1].body.value > posStreams[0].body.value, 'position slider values increase while dragging');
  await page.locator('#stopBtn').click();
  await sleep(300);

  // Speed hold-to-run
  await page.locator('.mode-btn[data-mode="speed"]').click();
  await page.locator('#speedControls').waitFor({ state: 'visible' });
  await resetEvents();
  await dragSlider(page, '#speedSlider', 0.5, 0.67, 500);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/stream' && e.body.control === 2 && Math.abs(e.body.value) > 10), 'speed slider streams a non-zero RPM target');
  assert(ev.some((e) => e.path === '/api/stream' && e.body.control === 0), 'releasing speed slider sends stop');
  await resetEvents();
  await holdButton(page, '#turnCcw', 400);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/stream' && e.body.control === 2 && e.body.value < 0), 'hold-to-turn button commands reverse speed');
  assert(ev.some((e) => e.path === '/api/stream' && e.body.control === 0), 'releasing hold-to-turn button stops');
  await page.screenshot({ path: path.join(SHOTS, 'ui-control-speed.png'), fullPage: true });

  // Force mode
  await page.locator('.mode-btn[data-mode="force"]').click();
  await page.locator('#forceControls').waitFor({ state: 'visible' });
  await resetEvents();
  await dragSlider(page, '#forceSlider', 0.55, 0.68, 350);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/stream' && e.body.control === 3), 'force slider streams control 3');
  assert(ev.some((e) => e.path === '/api/stream' && e.body.control === 0), 'releasing force slider sends stop');

  // Back to spring for screenshots and relative moves
  await page.locator('.mode-btn[data-mode="spring"]').click();
  await sleep(250);
  await resetEvents();
  await page.locator('[data-rel="10"]').click();
  await sleep(250);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/control/move' && e.body.relative === true && e.body.value === 10), 'relative move button posts +10 degrees');
  await page.locator('#zeroBtn').click();
  await sleep(250);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/control/zero'), 'set-zero button posts zero command');
  await page.locator('.mode-btn[data-mode="spring"]').click();
  await sleep(200);
  await page.locator('#targetInput').fill('12');
  await page.locator('#goBtn').click();
  await sleep(1100);
  await page.screenshot({ path: path.join(SHOTS, 'ui-control.png'), fullPage: true });

  // Record & replay
  await page.locator('.tab[data-tab="teach"]').click();
  await page.locator('#tab-teach').waitFor({ state: 'visible' });
  await page.locator('#recordName').fill('Bench sweep');
  await page.locator('#recordBtn').click();
  await sleep(350);
  assert((await page.locator('#recBadge').textContent()).includes('Recording'), 'record button starts recording');
  await resetEvents();
  await page.locator('#saveRecordBtn').click();
  await sleep(500);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/recording/stop' && e.body.name === 'Bench sweep'), 'stop-and-save posts the recording name');
  await page.waitForFunction(() => document.querySelectorAll('#jobsList .job-row').length >= 2, null, { timeout: 5000 });
  assert((await page.locator('#jobsList').textContent()).includes('Bench sweep'), 'saved recording appears in the library');
  assert((await page.locator('#timelineSvg polyline').count()) === 1, 'selected motion is drawn in the timeline preview');
  await resetEvents();
  const uploadDoc = { format: 'ustepper.motion', version: 1, name: 'Uploaded arc', sampleRateHz: 20, units: 'deg',
    samples: Array.from({ length: 21 }, (_, i) => [i * 50, i * 1.5]) };
  await page.locator('#uploadJob').setInputFiles({ name: 'arc.json', mimeType: 'application/json', buffer: Buffer.from(JSON.stringify(uploadDoc)) });
  await sleep(600);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/jobs/import'), 'upload posts the recording file to the import endpoint');
  assert((await page.locator('#jobsList').textContent()).includes('Imported motion'), 'uploaded motion appears in the library');
  await page.locator('#playJobSelect').selectOption({ index: 1 });
  await sleep(300);
  await resetEvents();
  await page.locator('#playBtn').click();
  await sleep(500);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/playback/start'), 'play button starts replay');
  await page.screenshot({ path: path.join(SHOTS, 'ui-replay.png'), fullPage: true });
  await page.locator('#pauseBtn').click();
  await sleep(300);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/playback/pause'), 'pause button pauses replay');
  assert((await page.locator('#pauseBtn').textContent()).includes('Resume'), 'pause button changes to Resume');
  await page.locator('#pauseBtn').click();
  await sleep(300);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/playback/resume'), 'resume button resumes replay');
  await page.locator('#pausePlaybackBtn').click();
  await sleep(350);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/playback/stop'), 'stop-replay button stops playback');

  // Triggers
  await page.locator('.tab[data-tab="triggers"]').click();
  await page.locator('#tab-triggers').waitFor({ state: 'visible' });
  assert((await page.locator('.input-card').count()) === 4, 'four S32 input cards are shown');
  await page.locator('#in1Enabled').check();
  await page.locator('#in1Action').selectOption('1');
  await resetEvents();
  await page.locator('#in1Save').click();
  await sleep(300);
  ev = await events();
  const cfgEv = ev.find((e) => e.path === '/api/input' && e.body.index === 1);
  assert(cfgEv && cfgEv.body.cfg === (1 | 2 | (1 << 2) | (30 << 7)), 'trigger save sends the encoded input configuration');
  await page.screenshot({ path: path.join(SHOTS, 'ui-triggers.png'), fullPage: true });

  // Tuning
  await page.locator('.tab[data-tab="tuning"]').click();
  await sleep(250);
  await page.locator('#tuneMaxSpeed').fill('320');
  await resetEvents();
  await page.locator('#limitForm button[type=submit]').click();
  await sleep(300);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/config' && e.body.maxVelocity === 320), 'tuning form submits maximum speed');
  await page.screenshot({ path: path.join(SHOTS, 'ui-tuning.png'), fullPage: true });

  // Settings
  await page.locator('.tab[data-tab="settings"]').click();
  await sleep(200);
  await page.locator('#scanBtn').click();
  await page.waitForFunction(() => document.querySelectorAll('.scan-item').length >= 2, null, { timeout: 5000 });
  await page.locator('.scan-item').first().click();
  assert((await page.locator('#netWifiSsid').inputValue()) === 'Workshop WiFi', 'network scan result fills the SSID field');
  await page.locator('#netName').fill('Hallway actuator');
  await resetEvents();
  await page.locator('#rsEnabled').uncheck();
  await page.locator('#rsBaud').selectOption('19200');
  await page.locator('#rsUnit').fill('7');
  await page.locator('#rs485Form button[type=submit]').click();
  await sleep(300);
  ev = await events();
  assert(ev.some((e) => e.path === '/api/rs485' && e.body.baud === 19200 && e.body.unit === 7 && e.body.enabled === false), 'RS485 form sends bridge settings');
  await page.screenshot({ path: path.join(SHOTS, 'ui-settings.png'), fullPage: true });

  // Mobile layout
  await page.locator('.tab[data-tab="control"]').click();
  await sleep(250);
  await page.setViewportSize({ width: 390, height: 844 });
  await page.locator('.mode-btn[data-mode="spring"]').click();
  await sleep(250);
  await page.locator('#targetInput').fill('18');
  await page.locator('#goBtn').click();
  await sleep(1200);
  await page.screenshot({ path: path.join(SHOTS, 'ui-control-mobile.png'), fullPage: true });
  const overflow = await page.evaluate(() => document.documentElement.scrollWidth - window.innerWidth);
  assert(overflow <= 2, `mobile layout does not scroll horizontally (overflow ${overflow}px)`);

  assert(pageErrors.length === 0, 'no uncaught browser errors' + (pageErrors.length ? ': ' + pageErrors.slice(0, 3).join(' | ') : ''));
  console.log('\nUI TEST PASSED');
} finally {
  if (browser) await browser.close();
  mock.kill();
}
