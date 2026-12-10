// W01–W02: WebKit (Safari) runs no listener of the interface on a document in a frame sandboxed without scripts. This
// is SIMULATED here in Chromium: an init script makes every listener added to the document of such a frame a no-op,
// as WebKit does. It is a model of WebKit's behaviour, not WebKit; the real check is Playwright-WebKit or Safari.
// Expected: the app notices it, loads the two page frames again without the sandbox attribute, typing in the page
// side reaches the code, links in the view work, and still no script of a pupil's page runs (the frames' own content
// policy and the admitted elements of renderView).
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { zipSync } from '../../media/vendor/fflate/browser.js';
import { launch, openApp, tempFile, ROOT, editDoc, viewMode, importZip } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

// In every frame that runs scripts (the app's frame): reading contentDocument of a frame that has a sandbox
// attribute makes addEventListener of that document's realm a no-op.
const WEBKIT_LIKE = () => {
  const d = Object.getOwnPropertyDescriptor(HTMLIFrameElement.prototype, 'contentDocument');
  Object.defineProperty(HTMLIFrameElement.prototype, 'contentDocument', {
    configurable: true,
    get() {
      const doc = d.get.call(this);
      if (doc && this.hasAttribute('sandbox') && doc.defaultView) doc.defaultView.EventTarget.prototype.addEventListener = function () {};
      return doc;
    },
  });
};
const sandboxes = (app) => app.frame.evaluate(() => ['visualFrame', 'viewFrame'].map((id) => document.getElementById(id).getAttribute('sandbox')));

test('W01: listeners blocked in sandboxed frames (WebKit, simulated): typing in the page side reaches the code, view links work', async () => {
  const app = await openApp(browser, { context: {}, init: WEBKIT_LIKE });
  const f = await editDoc(app);
  assert.deepEqual(await sandboxes(app), [null, null], 'both frames loaded again without sandbox');
  await f.evaluate(() => {
    const h = document.querySelector('h1');
    document.defaultView.focus();
    document.body.focus();
    document.getSelection().collapse(h, h.childNodes.length);
  });
  await app.page.keyboard.type(' – neu');
  await app.frame.waitForFunction(() => /<h1>[^<]* – neu<\/h1>/.test(document.getElementById('src').value));
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="seiten/mond.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/mond.html');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('W02: without the sandbox (WebKit, simulated) scripts and handlers of a page still never run', async () => {
  const app = await openApp(browser, { context: {}, init: WEBKIT_LIKE });
  const dir = path.join(ROOT, 'tests', 'fixtures', 'u01-inert'), files = {};
  for (const n of fs.readdirSync(dir)) files[n] = new Uint8Array(fs.readFileSync(path.join(dir, n)));
  await importZip(app, tempFile('u01.zip', zipSync(files)));
  const f = await editDoc(app);
  assert.deepEqual(await sandboxes(app), [null, null]);
  assert.equal(await f.evaluate(() => document.querySelectorAll('script, object, embed, iframe, [onload], [onclick], [onerror], [onmouseover]').length), 0);
  await f.click('h1').catch(() => {});
  await viewMode(app);
  await app.waitPreview();
  const v = app.viewFrame();
  assert.equal(await v.evaluate(() => document.querySelectorAll('script, object, embed, iframe, [onload], [onclick], [onerror], [onmouseover]').length), 0);
  await v.click('h1');
  await v.hover('a[data-se-href="zwei.html"]');
  await app.frame.evaluate(() => new Promise((r) => setTimeout(r, 500)));
  const marks = await Promise.all([app.page, app.frame, f, v].map((x) => x.evaluate(() => window.__testMarker ?? null).catch(() => 'not readable')));
  assert.deepEqual(marks, [null, null, null, null]);
  // the frames' own content policy forbids scripts even when one is put in by hand
  const ran = await v.evaluate(() => new Promise((r) => {
    const s = document.createElement('script');
    s.textContent = 'window.__testMarker = "ran";';
    document.body.append(s);
    setTimeout(() => r(window.__testMarker ?? null), 100);
  }));
  assert.equal(ran, null);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});
