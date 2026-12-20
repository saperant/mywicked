// Browser smoke test: real Chromium against the example servers, so htmx, the CSP,
// CSRF and server push are exercised together the way a user hits them.
//
//   node tests/browser_smoke.mjs <build-dir>      (needs the `playwright` package)
import { spawn } from 'node:child_process';
import { setTimeout as sleep } from 'node:timers/promises';
import path from 'node:path';
import { createRequire } from 'node:module';

// require(), not import: it also finds a globally installed playwright (NODE_PATH).
const { chromium } = createRequire(import.meta.url)('playwright');

const build = process.argv[2] ?? 'build';
let failures = 0;
const check = (ok, what) => {
  console.log(`${ok ? 'ok  ' : 'FAIL'} ${what}`);
  if (!ok) failures++;
};

async function serve(exe, args, port) {
  const proc = spawn(path.join(build, exe), args, { stdio: 'ignore' });
  for (let i = 0; i < 50; i++) {
    try {
      await fetch(`http://127.0.0.1:${port}/_mw/client.js`);
      return proc;
    } catch { await sleep(100); }
  }
  proc.kill();
  throw new Error(`${exe} did not start on port ${port}`);
}

async function newPage(browser, errors) {
  const page = await browser.newPage();
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  page.on('pageerror', (e) => errors.push(String(e)));
  return page;
}

const browser = await chromium.launch();
const procs = [];
try {
  // demo: clicks reach the server and update the page.
  procs.push(await serve('demo', ['127.0.0.1', '18080'], 18080));
  {
    const errors = [];
    const page = await newPage(browser, errors);
    await page.goto('http://127.0.0.1:18080/');
    check(await page.evaluate(() => typeof window.htmx === 'object'), 'demo: htmx loaded');
    await page.click('button:text-is("+")');
    await page.click('button:text-is("+")');
    await page.waitForFunction(() => document.body.textContent.includes('Count: 2'), null, { timeout: 5000 })
      .then(() => check(true, 'demo: two clicks give Count: 2'), () => check(false, 'demo: two clicks give Count: 2'));
    check(errors.length === 0, `demo: no console errors${errors.length ? ': ' + errors.join(' | ') : ''}`);
  }

  // embed: the program's own loop pushes readings; controls apply.
  procs.push(await serve('embed', ['18081', '60'], 18081));
  {
    const errors = [];
    const page = await newPage(browser, errors);
    await page.goto('http://127.0.0.1:18081/');
    const ticks = async () => Number((await page.textContent('body')).match(/ticks: (\d+)/)[1]);
    const before = await ticks();
    await sleep(1500);
    check((await ticks()) > before, 'embed: readings pushed without interaction');
    await page.fill('input[type=number]', '100');
    await page.press('input[type=number]', 'Tab');
    await page.waitForFunction(() => document.body.textContent.includes('setpoint 100'), null, { timeout: 5000 })
      .then(() => check(true, 'embed: setpoint applies'), () => check(false, 'embed: setpoint applies'));
    check(errors.length === 0, `embed: no console errors${errors.length ? ': ' + errors.join(' | ') : ''}`);
  }

  // toaster: a device thread pushes the countdown to every open tab, including the one
  // that clicked (its render version runs ahead of the push generation).
  procs.push(await serve('toaster', ['127.0.0.1', '18082'], 18082));
  {
    const errors = [];
    const clicker = await newPage(browser, errors);
    const watcher = await newPage(browser, errors);
    await clicker.goto('http://127.0.0.1:18082/');
    await watcher.goto('http://127.0.0.1:18082/');
    await clicker.click('button:has-text("Start")');
    const left = async (p) => Number(((await p.textContent('body')).match(/(\d+) s left/) ?? [])[1]);
    await clicker.waitForFunction(() => /\d+ s left/.test(document.body.textContent), null, { timeout: 5000 });
    const start = await left(clicker);
    await sleep(2500);
    check(start - (await left(clicker)) >= 2, 'toaster: countdown pushed to the clicking tab');
    check(start - (await left(watcher)) >= 2, 'toaster: countdown pushed to another tab');
    await clicker.click('.mw-toast');
    check((await clicker.$('.mw-toast')) === null, 'toaster: toast dismissed on click');
    check(errors.length === 0, `toaster: no console errors${errors.length ? ': ' + errors.join(' | ') : ''}`);
  }
} finally {
  await browser.close();
  for (const p of procs) p.kill();
}
process.exit(failures ? 1 : 0);
