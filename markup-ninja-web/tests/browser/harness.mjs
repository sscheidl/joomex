// Browser test harness of markup-ninja-web. It unpacks the BUILT SCORM ZIP (dist/markup-ninja-scorm-<v>.zip) into a
// fresh temporary folder and serves it through Playwright's request interception under a deep, learning-platform-like
// address. No real network: every request of the browser is answered here or refused and recorded.
//
// The LMS is a MOCK: a strict SCORM 1.2 API object (tests/browser/mock-lms.js) in a player page around the package.
// It checks parameters, order and data states; it is not Moodle and not Mebis.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
import { unzipSync } from '../../media/vendor/fflate/browser.js';
import { MOODLE_DENIED } from '../../tools/moodle-rules.mjs';

const require = createRequire(import.meta.url);
export const playwright = require('playwright');
export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const VERSION = JSON.parse(fs.readFileSync(path.join(ROOT, 'package.json'), 'utf8')).version;
export const ZIP = path.join(ROOT, 'dist', `markup-ninja-scorm-${VERSION}.zip`);

export const LMS = 'https://lms.test';
export const CONTENT = LMS + '/pluginfile.php/4711/mod_scorm/content/12/';
export const PLAYER = LMS + '/mod/scorm/player.php?a=3&scoid=7';
export const OTHER = 'https://andere-seite.test';

let unpacked = null;
export function unpack() {
  if (unpacked) return unpacked;
  if (!fs.existsSync(ZIP)) throw new Error('build first: node tools/build.mjs');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'mnw-pkg-'));
  for (const [name, bytes] of Object.entries(unzipSync(new Uint8Array(fs.readFileSync(ZIP))))) {
    if (name.endsWith('/')) continue;
    const to = path.join(dir, name);
    if (!to.startsWith(dir + path.sep)) throw new Error('entry outside: ' + name);
    fs.mkdirSync(path.dirname(to), { recursive: true });
    fs.writeFileSync(to, bytes);
  }
  unpacked = dir;
  return dir;
}

const MIME = { '.html': 'text/html; charset=utf-8', '.css': 'text/css', '.js': 'application/x-javascript', '.svg': 'image/svg+xml', '.xml': 'application/xml', '.txt': 'text/plain' };
const MOCK_LMS = fs.readFileSync(path.join(ROOT, 'tests', 'browser', 'mock-lms.js'), 'utf8');

export function playerPage(frameSrc = CONTENT + 'index.html', options = {}) {
  return `<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>Player</title>
<script>window.__lmsOptions = ${JSON.stringify(options)};</script><script src="/mock-lms.js"></script>
<style>html,body{margin:0;height:100%}iframe{border:0;width:100%;height:100%}</style></head>
<body><iframe id="scorm_object" name="scorm_object" src="${frameSrc}"></iframe></body></html>`;
}

// Opens a browser context in which lms.test serves the package, the player page and the mock LMS. Every request is
// recorded in `requests`; anything that reaches the network but is not served here is aborted and also listed in
// `refused`. A request the browser blocks itself (content security policy) is listed in `failed` and never reaches
// the network.
export async function openContext(browser, { viewport = { width: 1280, height: 800 }, extraRoutes = {}, context: ctxOptions = {} } = {}) {
  const dir = unpack();
  const context = await browser.newContext({ viewport, acceptDownloads: true, ...ctxOptions });
  const requests = [], refused = [], errors = [], failed = [];
  context.on('request', (r) => requests.push(r.url()));
  // requests the browser stopped itself (the content policy of a frame), with the reason; they never reach the network
  context.on('requestfailed', (r) => failed.push({ url: r.url(), error: r.failure()?.errorText || '' }));
  // only HTTP(S): the app's own blob: addresses (pictures and style sheets of a project) are local to the browser and
  // must not be intercepted (WebKit aborts intercepted blob: loads)
  await context.route(/^https?:/, (route) => {
    const url = new URL(route.request().url());
    if (extraRoutes[url.href]) return route.fulfill(extraRoutes[url.href]);
    if (url.origin === LMS && url.pathname === '/mock-lms.js') return route.fulfill({ status: 200, contentType: 'text/javascript', body: MOCK_LMS });
    if (url.origin === LMS && url.pathname === '/mod/scorm/player.php') {
      let opts = {};
      try { opts = JSON.parse(url.searchParams.get('opts') || '{}'); } catch { /* none */ }
      return route.fulfill({ status: 200, contentType: 'text/html', body: playerPage(url.searchParams.get('src') || CONTENT + 'index.html', opts) });
    }
    // as Moodle's recommended web server rules (and Mebis): addresses with /vendor/, /fixtures/, readme … are refused
    if (url.origin === LMS && MOODLE_DENIED.test(url.pathname)) { refused.push(url.href); return route.fulfill({ status: 404, body: '' }); }
    if (url.origin === LMS && url.pathname.startsWith(new URL(CONTENT).pathname)) {
      const rel = decodeURIComponent(url.pathname.slice(new URL(CONTENT).pathname.length));
      const file = path.join(dir, rel);
      if (file.startsWith(dir + path.sep) && fs.existsSync(file) && fs.statSync(file).isFile()) {
        return route.fulfill({ status: 200, contentType: MIME[path.extname(file)] || 'application/octet-stream', body: fs.readFileSync(file), headers: { 'X-Content-Type-Options': 'nosniff' } });
      }
      refused.push(url.href);
      return route.fulfill({ status: 404, body: '' });
    }
    refused.push(url.href);
    return route.abort();
  });
  return { context, requests, refused, errors, failed };
}

// Opens the package in the mock player (default) or standalone. Returns helpers bound to the package's frame.
// `context`: options of the browser context, for example a Playwright device description (touch, screen size).
// `init`: a function run in every frame before its scripts (Playwright's addInitScript), for example to model a browser.
export async function openApp(browser, { standalone = false, lms = {}, viewport, skipTask = true, url, context, init } = {}) {
  const ctx = await openContext(browser, { viewport, context });
  if (init) await ctx.context.addInitScript(init);
  const page = await ctx.context.newPage();
  page.on('pageerror', (e) => ctx.errors.push(String(e)));
  const target = url || (standalone ? CONTENT + 'index.html' : PLAYER + '&opts=' + encodeURIComponent(JSON.stringify(lms)));
  await page.goto(target);
  const frame = standalone || url ? page.mainFrame() : await (await page.waitForSelector('#scorm_object')).contentFrame();
  frame.page().on('console', () => {});
  const app = helpers(page, frame, ctx);
  await frame.waitForSelector('#src');
  await frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  if (skipTask) await app.closeTask();
  return app;
}

export function helpers(page, frame, ctx) {
  const app = {
    page, frame, ...ctx,
    text: () => frame.evaluate(() => document.getElementById('src').value),
    status: () => frame.evaluate(() => document.getElementById('status').textContent),
    calls: () => page.evaluate(() => window.__lmsCalls || []),
    lmsData: () => page.evaluate(() => window.__lmsData || {}),
    dialogTitle: () => frame.evaluate(() => (document.getElementById('dlg').open ? document.getElementById('dlgTitle').textContent : '')),
    async closeTask() {
      await frame.waitForFunction(() => document.getElementById('dlg').open);
      await app.answer('#dlg button[value="ok"]');
    },
    // waits until the dialog with this title is open
    waitDialog: (title) => frame.waitForFunction((t) => document.getElementById('dlg').open && document.getElementById('dlgTitle').textContent.includes(t), title),
    // clicks a button of the open dialog and waits until that question is gone (closed, or the next one shown)
    async answer(selector) {
      await frame.evaluate(() => { window.__dlgMark = document.getElementById('dlgBody').firstChild; });
      await frame.click(selector);
      await frame.waitForFunction(() => !document.getElementById('dlg').open || document.getElementById('dlgBody').firstChild !== window.__dlgMark);
      await frame.evaluate(() => new Promise((r) => setTimeout(r, 0)));
    },
    async openFile(p) {
      await frame.click(`#files li[data-path="${p}"]`);
      await frame.waitForFunction((x) => document.getElementById('docName').textContent === x && !document.getElementById('src').readOnly, p);
    },
    // replaces the whole code (as typed: one undoable edit through the text area's input event)
    async setText(t) {
      await frame.evaluate((v) => {
        const ta = document.getElementById('src');
        ta.focus();
        ta.select();
        document.execCommand('insertText', false, v);
      }, t);
    },
    async replaceInCode(from, to) {
      const t = await app.text();
      if (!t.includes(from)) throw new Error('not in code: ' + from);
      await frame.evaluate(([a, b]) => {
        const ta = document.getElementById('src');
        const at = ta.value.indexOf(a);
        ta.focus();
        ta.setSelectionRange(at, at + a.length);
        document.execCommand('insertText', false, b);
      }, [from, to]);
    },
    editFrame: () => frame.childFrames().find((f) => f.url().endsWith('/edit-frame.html')),
    viewFrame: () => frame.childFrames().find((f) => f.url().endsWith('/view-frame.html')),
    async waitPreview() { await frame.evaluate(() => new Promise((r) => setTimeout(r, 450))); },
    async download(click) {
      const [dl] = await Promise.all([page.waitForEvent('download'), click()]);
      const file = await dl.path();
      return { name: dl.suggestedFilename(), bytes: new Uint8Array(fs.readFileSync(file)) };
    },
    async chooseFile(click, files) {
      const [chooser] = await Promise.all([page.waitForEvent('filechooser'), click()]);
      await chooser.setFiles(files);
    },
  };
  return app;
}

export function tempFile(name, bytes) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'mnw-file-'));
  const file = path.join(dir, name);
  fs.writeFileSync(file, bytes);
  return file;
}

export async function launch(name = process.env.MNW_BROWSER || 'chromium') {
  return playwright[name].launch();
}

// ---------------------------------------------------------------- steps shared by the tests

export const files = (app) => app.frame.$$eval('#files li.file', (lis) => lis.map((li) => li.dataset.path));
// the edit frame (the page side) once it shows the current code
export async function editDoc(app) {
  await app.frame.waitForFunction(() => !document.getElementById('visualFrame').hidden);
  const f = app.editFrame();
  await f.waitForFunction(() => document.body && document.body.isContentEditable);
  return f;
}
export async function viewMode(app, on = true) {
  const pressed = await app.frame.getAttribute('#bView', 'aria-pressed');
  if ((pressed === 'true') !== on) await app.frame.click('#bView');
  if (on) await app.frame.waitForFunction(() => !document.getElementById('viewFrame').hidden);
}
export async function picture(app, name, bytes) {
  await app.chooseFile(() => app.frame.click('#bPicture'), tempFile(name, bytes));
  await app.waitDialog('Bildgröße');
  await app.answer('#dlg button[value="ok"]');
}
export async function importZip(app, file) {
  await app.frame.click('#bProject');
  const discard = await app.frame.waitForFunction(() => document.getElementById('dlg').open && document.getElementById('dlgTitle').textContent).then((h) => h.jsonValue());
  if (discard.startsWith('Dein Projekt ist noch nicht')) await app.answer('#dlg button[value="discard"]');
  else if (discard.startsWith('Ist deine ZIP-Datei gespeichert')) await app.answer('#dlg button[value="saved"]');
  await app.waitDialog('Projekt öffnen');
  await app.chooseFile(() => app.frame.click('label[for="chooseFile"]'), file);
  await app.frame.waitForFunction(() => /^Projekt geöffnet/.test(document.getElementById('status').textContent) || document.getElementById('dlg').open);
}

