// The layout on a tablet: Chromium with Playwright's iPad (gen 7) emulation (screen size, touch, iPad user agent).
// This is an EMULATION in Chromium, not Safari and not a real iPad (D01/D02 stay a manual test on the device).
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import { launch, openApp, playwright, viewMode, importZip, tempFile } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

const PORTRAIT = playwright.devices['iPad (gen 7)'];
const LANDSCAPE = playwright.devices['iPad (gen 7) landscape'];
const shown = (app, id) => app.frame.evaluate((x) => { const r = document.getElementById(x).getBoundingClientRect(); return r.width > 0 && r.height > 0; }, id);
const overflow = (app) => app.frame.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);

test('iPad upright (emulated): code and page one at a time, every button reachable, typing works', async () => {
  const app = await openApp(browser, { context: PORTRAIT });
  assert.equal(await overflow(app), 0, 'no sideways scrolling');
  assert.equal(await app.frame.getAttribute('#paneMode button[data-mode="code"]', 'aria-pressed'), 'true', 'starts with the code');
  assert.equal(await shown(app, 'srcBox'), true);
  assert.equal(await shown(app, 'pvSlot'), false);
  // every header button is on the screen and large enough to tap
  const small = await app.frame.$$eval('#top button:not([hidden]), #paneMode button', (bs) => bs.filter((b) => b.offsetParent).map((b) => { const r = b.getBoundingClientRect(); return { id: b.id || b.textContent.trim(), w: r.width, h: r.height, right: r.right }; }).filter((r) => r.h < 40 || r.w < 40 || r.right > innerWidth));
  assert.deepEqual(small, []);
  // tap: page, then back to the code
  await app.frame.tap('#paneMode button[data-mode="page"]');
  assert.equal(await shown(app, 'pvSlot'), true);
  assert.equal(await shown(app, 'srcBox'), false);
  await app.frame.tap('#paneMode button[data-mode="code"]');
  // the project list is folded and opens with a tap
  await app.frame.tap('#bFold');
  await app.frame.tap('#files li[data-path="seiten/mond.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/mond.html');
  // tap into the code and type (the on-screen keyboard sends the same input events)
  await app.frame.tap('#src');
  await app.frame.evaluate(() => { const ta = document.getElementById('src'); const at = ta.value.indexOf('</h1>'); ta.setSelectionRange(at, at); });
  await app.page.keyboard.type(' – unser Begleiter');
  assert.match(await app.text(), /<h1>Der Mond – unser Begleiter<\/h1>/);
  // "Ansehen" shows the page and links work with a tap
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().tap('a[data-se-href="../index.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('iPad across (emulated): code and page side by side; download and re-import of the ZIP', async () => {
  const app = await openApp(browser, { context: LANDSCAPE });
  assert.equal(await overflow(app), 0);
  assert.equal(await shown(app, 'srcBox'), true);
  assert.equal(await shown(app, 'pvSlot'), true);
  await app.replaceInCode('Willkommen an Bord!', 'Hallo vom iPad!');
  const dl = await app.download(() => app.frame.tap('#bExport'));
  await importZip(app, tempFile(dl.name, dl.bytes));
  assert.match(await app.text(), /Hallo vom iPad!/);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});
