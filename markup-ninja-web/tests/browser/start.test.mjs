// The start check (js/boot.js): a program that did not start says so on the page, with what the browser reported;
// a program that started shows nothing of it. Also: the program starts in a browser without constructable style
// sheets or crypto.randomUUID (Safari before 16.4 / 15.4), simulated in Chromium by removing them.
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { launch, openApp, openContext, unpack, CONTENT, PLAYER } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

// opens the player with these routes and returns the package's frame once the start check had its time
async function startWith(extraRoutes) {
  const ctx = await openContext(browser, { extraRoutes });
  const page = await ctx.context.newPage();
  await page.goto(PLAYER + '&opts=%7B%7D');
  const frame = await (await page.waitForSelector('#scorm_object')).contentFrame();
  await frame.waitForSelector('#startProblem', { timeout: 15000 });
  const text = await frame.$eval('#startProblem', (b) => b.innerText);
  await ctx.context.close();
  return text;
}

test('START01: a program that starts reports it, and the start check shows nothing', async () => {
  const app = await openApp(browser);
  assert.equal(await app.frame.evaluate(() => document.documentElement.hasAttribute('data-mn-started')), true);
  await app.frame.evaluate(() => new Promise((r) => setTimeout(r, 2500)));
  assert.equal(await app.frame.$('#startProblem'), null);
  assert.deepEqual(app.errors, []);
  await app.page.context().close();
});

test('START02: a module file that does not load is named on the page', async () => {
  const text = await startWith({ [CONTENT + 'js/editor/visual.js']: { status: 404, body: '' } });
  assert.match(text, /Markup Ninja konnte nicht starten/);
  assert.match(text, /Diese Programmdateien ließen sich nicht laden: js\/editor\/visual\.js/);
  assert.match(text, /Markup Ninja 1\.\d+\.\d+/);
});

test('START03: module files not delivered as JavaScript: the start check says so', async () => {
  const dir = unpack();
  const routes = {};
  const walk = (d) => fs.readdirSync(d, { withFileTypes: true }).flatMap((e) => (e.isDirectory() ? walk(path.join(d, e.name)) : [path.join(d, e.name)]));
  for (const file of walk(dir)) {
    const rel = path.relative(dir, file).split(path.sep).join('/');
    if (rel.endsWith('.js') && rel !== 'js/boot.js') routes[CONTENT + rel] = { status: 200, contentType: 'application/octet-stream', body: fs.readFileSync(file), headers: { 'X-Content-Type-Options': 'nosniff' } };
  }
  const text = await startWith(routes);
  assert.match(text, /Keine einzige Programmdatei \(\.js\) ließ sich laden/);
});

test('START04: without constructable style sheets and crypto.randomUUID (older Safari) the program still starts', async () => {
  const ctx = await openContext(browser);
  await ctx.context.addInitScript(() => {
    window.CSSStyleSheet = function CSSStyleSheet() { throw new TypeError('Illegal constructor'); };
    Object.defineProperty(Crypto.prototype, 'randomUUID', { value: undefined, configurable: true });
  });
  const page = await ctx.context.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.goto(PLAYER + '&opts=%7B%7D');
  const frame = await (await page.waitForSelector('#scorm_object')).contentFrame();
  await frame.waitForFunction(() => document.documentElement.hasAttribute('data-mn-started'));
  assert.match(await frame.$eval('#version', (e) => e.textContent), /^\d+\.\d+\.\d+$/);
  assert.match(await frame.evaluate(() => crypto.randomUUID()), /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/);
  await frame.evaluate(() => window.dispatchEvent(new Event('beforeprint')));
  assert.deepEqual(errors, []);
  await ctx.context.close();
});
