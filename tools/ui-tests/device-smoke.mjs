import path from 'node:path';
import { setTimeout as sleep } from 'node:timers/promises';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright-core';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, '..', '..');
const CHROME = process.env.CHROME_PATH || 'C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe';
const BASE = process.env.DEVICE_BASE || 'http://192.168.4.1';
const PASSWORD = process.env.DEVICE_PASSWORD || 'BenchPass123!';
const SHOTS = process.env.USTEPPER_SCREENSHOTS || path.resolve('D:\\Onedrive\\Stuff\\Projekter\\uStepper\\S-line\\Accessories\\Shields\\WiFi\\wifi32c3\\screenshots');

function assert(c, m) { if (!c) throw new Error('ASSERT: ' + m); console.log('PASS', m); }

const browser = await chromium.launch({ executablePath: CHROME, headless: true, args: ['--no-sandbox', '--disable-gpu'] });
try {
  const ctx = await browser.newContext({ viewport: { width: 1360, height: 950 } });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.goto(BASE + '/', { waitUntil: 'domcontentloaded', timeout: 20000 });
  await page.locator('#loginPassword').waitFor({ state: 'visible', timeout: 15000 });
  await page.locator('#loginPassword').fill(PASSWORD);
  await page.locator('#loginForm button[type=submit]').click();
  await page.locator('#main').waitFor({ state: 'visible', timeout: 15000 });
  await page.waitForFunction(() => document.querySelector('#deviceName')?.textContent.trim().length > 0, null, { timeout: 8000 });
  await sleep(1200);
  const name = await page.locator('#deviceName').textContent();
  const banner = await page.locator('#bannerStack').textContent();
  console.log('device:', name.trim(), '| link pill:', (await page.locator('#linkPill').textContent()).trim());
  console.log('banner:', banner.slice(0, 140));
  assert(name.trim().length > 0, 'device UI logged in against the real shield');
  assert(banner.includes('No answer from the uStepper S32') || (await page.locator('#linkPill').textContent()).includes('S32 connected'), 'device UI reports the real S32 link state');
  await page.addStyleTag({ content: '.toast-stack{display:none!important}.topbar{position:static!important}' });
  await page.screenshot({ path: path.join(SHOTS, 'device-control-offline.png'), fullPage: false });
  await page.locator('.tab[data-tab="settings"]').click();
  await sleep(300);
  assert((await page.locator('#aboutMac').textContent()).includes('D8:3B:DA:F6:4D:F4'), 'settings page shows device identity from the real firmware');
  assert(errors.length === 0, 'no browser errors on the real shield');
  console.log('DEVICE UI SMOKE PASSED');
} finally {
  await browser.close();
}
