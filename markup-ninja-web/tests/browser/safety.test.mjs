// U01–U04: the pupil's pages are shielded from the app and from the network. Local checks with harmless markers
// (tests/fixtures), against the unpacked final SCORM ZIP in the MOCK LMS player. No real system is contacted: the
// test browser refuses every request the harness does not answer itself, and records it.
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { zipSync } from '../../media/vendor/fflate/browser.js';
import { launch, openApp, tempFile, ROOT, CONTENT, editDoc, viewMode, importZip } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

const fixture = (name) => {
  const dir = path.join(ROOT, 'tests', 'fixtures', name), files = {};
  for (const f of fs.readdirSync(dir)) files[f] = new Uint8Array(fs.readFileSync(path.join(dir, f)));
  return tempFile(name + '.zip', zipSync(files));
};
const markers = (app) => Promise.all([
  app.page.evaluate(() => window.__testMarker ?? null),
  app.frame.evaluate(() => window.__testMarker ?? null),
]);
const settle = (app, ms = 800) => app.frame.evaluate((t) => new Promise((r) => setTimeout(r, t)), ms);

test('U01: scripts and event handlers of a page never run, in the page side or in the view', async () => {
  const app = await openApp(browser);
  await importZip(app, fixture('u01-inert'));
  assert.match(await app.status(), /^Projekt geöffnet/);
  const code = await app.text();
  assert.match(code, /<script>window\.__testMarker/, 'the code is shown as written');
  await settle(app);
  // the page side: no script elements, no handler attributes in the shown page
  const f = app.editFrame();
  if (await app.frame.evaluate(() => !document.getElementById('visualFrame').hidden)) {
    assert.equal(await f.evaluate(() => document.querySelectorAll('script, object, embed, [onload], [onclick], [onerror], [onmouseover]').length), 0);
    await f.click('h1').catch(() => {});
    await f.hover('a[data-se-href="zwei.html"]').catch(() => {});
  }
  await viewMode(app);
  await app.waitPreview();
  const v = app.viewFrame();
  assert.equal(await v.evaluate(() => document.querySelectorAll('script, object, embed, [onload], [onclick], [onerror], [onmouseover]').length), 0);
  assert.equal(await v.evaluate(() => typeof window.__testMarker), 'undefined');
  await v.click('h1');
  await v.hover('a[data-se-href="zwei.html"]');
  await v.click('a[data-se-href^="javascript:"]');
  await settle(app, 300);
  assert.match(await app.status(), /keine Adresse, die der Editor öffnen kann/);
  assert.deepEqual(await markers(app), [null, null]);
  // a normal link of the page still works
  await v.click('a[data-se-href="zwei.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'zwei.html');
  assert.equal(await app.text(), new TextDecoder().decode(fs.readFileSync(path.join(ROOT, 'tests/fixtures/u01-inert/zwei.html'))));
  assert.deepEqual(await markers(app), [null, null]);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('U02: an external picture, a meta refresh and a form cause no request and no navigation', async () => {
  const app = await openApp(browser);
  const appUrl = app.frame.url(), topUrl = app.page.url();
  await importZip(app, fixture('u02-external'));
  await settle(app, 1500);
  await app.frame.waitForFunction(() => !document.getElementById('notes').hidden);
  await app.frame.click('#bNotes');
  assert.match(await app.frame.textContent('#noteList'), /https:\/\/extern\.test\/bild\.png kommt aus dem Internet/);
  await viewMode(app);
  await app.waitPreview();
  const v = app.viewFrame();
  assert.equal(await v.evaluate(() => document.querySelectorAll('meta[http-equiv]:not([http-equiv="Content-Security-Policy"]), iframe, form, video, audio, link[href^="http"]').length), 0);
  await v.click('#senden').catch(() => {});        // the form is not shown; if a button is there, it sends nothing
  await v.click('a[data-se-href="https://extern.test/link"]');
  await app.waitDialog('Link ins Internet');
  await app.answer('#dlg button[value="ok"]');
  await settle(app, 1500);
  assert.equal(app.frame.url(), appUrl);
  assert.equal(app.page.url(), topUrl);
  // Chromium announces style loads of the page (@import, url()) and then blocks them by the frame's content policy:
  // each such request failed in the browser, none reached the network (the harness would have seen it in `refused`)
  const tried = app.requests.filter((u) => u.includes('extern.test'));
  for (const u of tried) assert.ok(app.failed.some((f) => f.url === u && /^csp$|blocked/i.test(f.error)), 'blocked in the browser: ' + u + ' ' + JSON.stringify(app.failed));
  assert.ok(tried.every((u) => /\.(css|png)$/.test(u)), 'only style loads are even tried: ' + tried.join(', '));
  assert.deepEqual(app.refused, [], 'nothing reached the network');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('U03: addresses resolve from the pupil\'s page, not from the learning platform\'s deep address', async () => {
  const app = await openApp(browser);
  assert.ok(app.frame.url().startsWith(CONTENT), 'the package runs under ' + CONTENT);
  await app.openFile('seiten/mond.html');
  await app.replaceInCode('<h1>Der Mond</h1>', '<h1>Der Mond</h1>\n  <p><img src="/bilder/erde.png" alt="a"><img src="../../../bilder/erde.png" alt="b"><a href="../../index.html">raus</a></p>');
  await app.waitPreview();
  const f = await editDoc(app);
  await f.waitForFunction(() => document.querySelector('img[data-se-file="../bilder/mond.png"]')?.naturalWidth === 240);
  await app.frame.click('#bNotes');
  const notes = await app.frame.textContent('#noteList');
  assert.match(notes, /\/bilder\/erde\.png beginnt mit „\/“/);
  assert.match(notes, /\.\.\/\.\.\/\.\.\/bilder\/erde\.png führt mit „\.\.\/“ aus deinem Projekt hinaus/);
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="../index.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  await settle(app, 500);
  // no project file was asked from the learning platform: the files come from the open project only
  const fromLms = app.requests.filter((u) => /\/(bilder|seiten|css)\//.test(u) || /\/content\/12\/index\.html\?|\/bilder\/erde/.test(u) || u.startsWith('https://lms.test/bilder'));
  assert.deepEqual(fromLms, []);
  assert.deepEqual(app.refused, []);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('U04: an external link asks first, opens only outside the editor, and the address can be copied', async () => {
  const app = await openApp(browser);
  const appUrl = app.frame.url();
  // on the page side a plain click does not follow links; Ctrl+click follows them
  const f = await editDoc(app);
  await f.click('a[data-se-href="https://www.esa.int/"]');
  await settle(app, 300);
  assert.equal(await app.dialogTitle(), '');
  await f.click('a[data-se-href="https://www.esa.int/"]', { modifiers: ['Control'] });
  await app.waitDialog('Link ins Internet');
  assert.equal(await app.frame.inputValue('#externalUrl'), 'https://www.esa.int/');
  assert.equal(await app.frame.evaluate(() => document.activeElement.id === 'externalUrl' && document.activeElement.selectionEnd - document.activeElement.selectionStart), 'https://www.esa.int/'.length, 'the address is selected to copy');
  const a = await app.frame.$eval('#dlg a.fileButton', (x) => ({ href: x.href, target: x.target, rel: x.rel }));
  assert.deepEqual(a, { href: 'https://www.esa.int/', target: '_blank', rel: 'noopener noreferrer' });
  // a deliberate click opens a separate tab (refused here by the test browser: no real request leaves)
  const [popup] = await Promise.all([app.context.waitForEvent('page'), app.frame.click('#dlg a.fileButton')]);
  await popup.close();
  await app.answer('#dlg button[value="ok"]');
  assert.equal(app.frame.url(), appUrl, 'the editor stays');
  assert.match(await app.text(), /<a href="https:\/\/www\.esa\.int\/">/);
  // in the view: the same question
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="https://www.esa.int/"]');
  await app.waitDialog('Link ins Internet');
  await app.answer('#dlg button[value="ok"]');
  assert.equal(app.frame.url(), appUrl);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});
