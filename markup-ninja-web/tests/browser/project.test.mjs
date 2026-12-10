// P01–P10: working on a project in the browser, against the unpacked final SCORM ZIP in the MOCK LMS player.
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { launch, openApp, tempFile, ROOT, files, editDoc, viewMode, picture, importZip } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

const SAMPLE = path.join(ROOT, 'dist', 'markup-ninja-beispielprojekt-1.0.0.zip');
const PNG_A = fs.readFileSync(path.join(ROOT, 'dist', 'package', 'assets', 'ninja-logo.svg')); // not a picture: used for refusals
test('P01: the practice project opens with four pages, pictures and CSS, and nothing is fetched from outside', async () => {
  const app = await openApp(browser);
  assert.deepEqual((await files(app)).sort(), ['bilder/erde.png', 'bilder/mond.png', 'bilder/rakete.png', 'bilder/sonne.png', 'css/stil.css', 'index.html', 'seiten/mond.html', 'seiten/raketen.html', 'seiten/sonne.html']);
  const f = await editDoc(app);
  await f.waitForFunction(() => { const i = document.querySelector('img'); return i && i.complete && i.naturalWidth === 320; });
  assert.match(await f.$eval('img', (i) => i.src), /^blob:/);
  assert.equal(await f.$eval('img', (i) => i.getAttribute('data-se-file')), 'bilder/erde.png');
  // the project's CSS is applied: the heading colour of css/stil.css
  await f.waitForFunction(() => getComputedStyle(document.querySelector('h1')).color !== 'rgb(0, 0, 0)');
  assert.match(await app.frame.textContent('#lmsState'), /Lernplattform verbunden/);
  assert.match(await app.frame.textContent('#saveNote, body'), /Deine Änderungen bleiben nur in diesem geöffneten Projekt\. Lade dein Projekt vor dem Schließen als ZIP herunter\. Zum Weiterarbeiten öffnest du diese ZIP-Datei wieder\./);
  assert.deepEqual(app.refused, []);
  assert.deepEqual(app.errors, []);
  assert.ok(app.requests.every((u) => u.startsWith('https://lms.test/') || u.startsWith('blob:') || u.startsWith('data:') || u === 'about:blank'), app.requests.join('\n'));
  await app.context.close();
});

test('P02: a change on the start page survives opening another page and coming back; nothing else is rewritten', async () => {
  const app = await openApp(browser);
  const before = await app.text();
  await app.replaceInCode('Willkommen an Bord!', 'Willkommen an Bord, Crew!');
  // undo and redo work in the code
  await app.frame.click('#bUndo');
  assert.equal(await app.text(), before);
  await app.frame.click('#bRedo');
  assert.match(await app.text(), /Crew!/);
  await app.openFile('seiten/sonne.html');
  assert.match(await app.text(), /<h1>Die Sonne<\/h1>/);
  await app.openFile('index.html');
  assert.equal(await app.text(), before.replace('Willkommen an Bord!', 'Willkommen an Bord, Crew!'));
  assert.equal(await app.frame.textContent('#docState'), 'nicht heruntergeladen');
  // line numbers and syntax colours of the code pane
  assert.ok((await app.frame.textContent('#gutterIn')).trim().split('\n').length >= before.split('\n').length - 1);
  assert.ok(await app.frame.$$eval('#hlIn span', (n) => n.length) > 10);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P03: a new page with a link back: the links work inside the project', async () => {
  const app = await openApp(browser);
  await app.frame.click('#bNew');
  await app.waitDialog('Neue Seite');
  await app.frame.fill('#npName', 'planeten');
  await app.frame.selectOption('#npFolder', 'seiten');
  await app.answer('#dlg button[value="ok"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/planeten.html');
  const t = await app.text();
  assert.match(t, /<link rel="stylesheet" href="\.\.\/css\/stil\.css">/);
  await app.replaceInCode('<p>Hier steht dein Text.</p>', '<p><a href="../index.html">Zur Startseite</a></p>');
  await app.openFile('index.html');
  await app.replaceInCode('<li><a href="seiten/raketen.html">Raketen</a></li>', '<li><a href="seiten/raketen.html">Raketen</a></li>\n    <li><a href="seiten/planeten.html">Planeten</a></li>');
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="seiten/planeten.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/planeten.html');
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="../index.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  assert.match(await app.text(), /Planeten/, 'the change on the start page is kept');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P04: the same picture from the start page and from a page in a folder', async () => {
  const app = await openApp(browser);
  const f1 = await editDoc(app);
  await f1.waitForFunction(() => document.querySelector('img')?.naturalWidth === 320);
  const a = await f1.$eval('img', (i) => ({ src: i.src, w: i.naturalWidth, h: i.naturalHeight }));
  await app.openFile('seiten/sonne.html');
  await app.replaceInCode('<h1>Die Sonne</h1>', '<h1>Die Sonne</h1>\n  <p><img src="../bilder/erde.png" alt="Erde"></p>');
  await app.waitPreview();
  const f2 = await editDoc(app);
  await f2.waitForFunction(() => document.querySelector('img[data-se-file="../bilder/erde.png"]')?.naturalWidth === 320);
  const b = await f2.$eval('img[data-se-file="../bilder/erde.png"]', (i) => ({ src: i.src, w: i.naturalWidth, h: i.naturalHeight }));
  assert.deepEqual(b, a, 'one blob address for one project file');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P05: spaces, umlauts and %20 in paths: each address decoded once, the right target', async () => {
  const app = await openApp(browser);
  await importZip(app, SAMPLE);
  assert.match(await app.status(), /^Projekt geöffnet: markup-ninja-beispielprojekt-1\.0\.0\.zip/);
  assert.ok((await files(app)).includes('seiten/kräuter und tee.html'));
  const f = await editDoc(app);
  await f.waitForFunction(() => document.querySelector('img')?.naturalWidth === 200);
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="seiten/kräuter%20und%20tee.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/kräuter und tee.html');
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="../index.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="seiten/über uns.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/über uns.html');
  await app.waitPreview();
  await app.viewFrame().waitForFunction(() => document.querySelector('img')?.naturalWidth === 200);
  // a %-sequence is decoded once: "%2520" means a file named "%20", which is not there
  await viewMode(app, false);
  await app.replaceInCode('../bilder/sonnen blume.png', '../bilder/sonnen%2520blume.png');
  await app.waitPreview();
  await app.frame.waitForFunction(() => !document.getElementById('notes').hidden);
  assert.match(await app.frame.textContent('#notes'), /bilder\/sonnen%20blume\.png/);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P06: a link to a place on another page and a link to a picture', async () => {
  const app = await openApp(browser);
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="seiten/mond.html#phasen"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'seiten/mond.html');
  await app.frame.waitForFunction(() => /Stelle „#phasen“ angezeigt/.test(document.getElementById('status').textContent));
  // scrolled to the heading as far as the page allows
  const pos = await app.viewFrame().evaluate(() => ({ top: Math.round(document.getElementById('phasen').getBoundingClientRect().top), y: scrollY, most: document.scrollingElement.scrollHeight - innerHeight }));
  assert.ok(pos.y > 0 && (Math.abs(pos.top) < 30 || Math.abs(pos.y - pos.most) < 2), 'the heading #phasen is shown: ' + JSON.stringify(pos));
  await app.viewFrame().click('a[data-se-href="../index.html"]');
  await app.frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="bilder/erde.png"]');
  await app.waitDialog('bilder/erde.png');
  await app.frame.waitForFunction(() => document.querySelector('#dlg img.pictureView')?.naturalWidth === 320);
  await app.answer('#dlg button[value="ok"]');
  assert.equal(await app.frame.evaluate(() => document.getElementById('docName').textContent), 'index.html', 'the page pane still shows the page');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P07: a missing target and a target in the wrong case are named, nothing is corrected', async () => {
  const app = await openApp(browser);
  await app.replaceInCode('src="bilder/erde.png"', 'src="bilder/Erde.png"');
  await app.replaceInCode('<a href="seiten/raketen.html">', '<a href="seiten/sterne.html">');
  await app.waitPreview();
  await app.frame.waitForFunction(() => !document.getElementById('notes').hidden);
  await app.frame.click('#bNotes');
  const notes = await app.frame.textContent('#noteList');
  assert.match(notes, /bilder\/Erde\.png gibt es so nicht\. Im Projekt heißt die Datei „bilder\/erde\.png“/);
  assert.match(notes, /seiten\/sterne\.html führt zu „seiten\/sterne\.html“\. Diese Datei gibt es in deinem Projekt nicht/);
  const t = await app.text();
  assert.match(t, /src="bilder\/Erde\.png"/, 'no correction in the code');
  assert.match(t, /href="seiten\/sterne\.html"/);
  // following the link names the missing file
  await viewMode(app);
  await app.waitPreview();
  await app.viewFrame().click('a[data-se-href="seiten/sterne.html"]');
  await app.frame.waitForFunction(() => /seiten\/sterne\.html“\. Diese Datei gibt es in deinem Projekt nicht/.test(document.getElementById('status').textContent));
  assert.equal(await app.frame.textContent('#docName'), 'index.html');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P08: two pictures of the same name: no silent replacement, the inserted path is the real one', async () => {
  const app = await openApp(browser);
  const { unzipSync } = await import('../../media/vendor/fflate/browser.js');
  const pics = unzipSync(new Uint8Array(fs.readFileSync(path.join(ROOT, 'dist', 'samples', 'weltraum.zip'))));
  await app.replaceInCode('<h2>Themen</h2>', '<h2>Themen</h2>\n  <p>X</p>');
  // place the caret behind "X"
  await app.frame.evaluate(() => { const ta = document.getElementById('src'); const at = ta.value.indexOf('<p>X</p>') + 8; ta.focus(); ta.setSelectionRange(at, at); });
  await picture(app, 'katze.png', pics['bilder/mond.png']);
  await app.frame.evaluate(() => { const ta = document.getElementById('src'); const at = ta.value.indexOf('<p>X</p>') + 8; ta.focus(); ta.setSelectionRange(at, at); });
  await picture(app, 'katze.png', pics['bilder/sonne.png']);
  await app.frame.waitForFunction(() => /katze-2\.png/.test(document.getElementById('status').textContent) || /katze-2\.png/.test(document.getElementById('src').value));
  const t = await app.text();
  assert.match(t, /<img src="bilder\/katze\.png" alt="">/);
  assert.match(t, /<img src="bilder\/katze-2\.png" alt="">/);
  const list = await files(app);
  assert.ok(list.includes('bilder/katze.png') && list.includes('bilder/katze-2.png'));
  // a file that is no picture is refused with its reason
  await app.chooseFile(() => app.frame.click('#bPicture'), tempFile('bild.png', PNG_A));
  await app.waitDialog('Bild nicht eingefügt');
  assert.match(await app.frame.textContent('#dlgBody'), /kein Bild/);
  await app.answer('#dlg button[value="ok"]');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P09: changing text next to a picture on the page side keeps the original picture address, no blob address', async () => {
  const app = await openApp(browser);
  const f = await editDoc(app);
  await f.waitForFunction(() => document.querySelector('img')?.naturalWidth === 320);
  await f.evaluate(() => {
    const p = document.querySelector('img').parentElement;
    document.defaultView.focus();
    document.body.focus();
    document.getSelection().collapse(p, p.childNodes.length);
  });
  await app.page.keyboard.type('Unser Heimatplanet');
  await app.frame.waitForFunction(() => /Unser Heimatplanet/.test(document.getElementById('src').value));
  const t = await app.text();
  assert.match(t, /<p><img src="bilder\/erde\.png" alt="Die Erde, aus dem All gesehen" width="320" height="240">Unser Heimatplanet<\/p>/);
  assert.doesNotMatch(t, /blob:|data-se-|projekt\.invalid/);
  // and in the exported ZIP
  const dl = await app.download(() => app.frame.click('#bExport'));
  const { unzipSync } = await import('../../media/vendor/fflate/browser.js');
  const html = new TextDecoder().decode(unzipSync(dl.bytes)['index.html']);
  assert.match(html, /src="bilder\/erde\.png"/);
  assert.doesNotMatch(html, /blob:|data-se-|projekt\.invalid/);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P10: broken HTML: the code stays editable, the page is shown read-only, nothing is lost', async () => {
  const app = await openApp(browser);
  const broken = '<!DOCTYPE html>\n<html>\n<head><title>Kaputt</title></head>\n<body>\n<p>Hallo <b>Welt</p>\n<ul><li>eins<li>zwei\n<div class="x\n</body>\n</html>\n';
  await app.setText(broken);
  await app.waitPreview();
  assert.equal(await app.text(), broken);
  assert.equal(await app.frame.evaluate(() => document.getElementById('src').readOnly), false);
  // fix it in the code; the page side works again
  await app.replaceInCode('<div class="x\n', '<div class="x"></div>\n');
  await app.replaceInCode('Hallo <b>Welt</p>', 'Hallo <b>Welt</b></p>');
  await app.waitPreview();
  assert.match(await app.text(), /<b>Welt<\/b><\/p>/);
  await app.openFile('seiten/sonne.html');
  await app.openFile('index.html');
  assert.match(await app.text(), /Kaputt/);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('P11: a page title typed but not confirmed counts as a change when the page is left', async () => {
  const app = await openApp(browser);
  const leaving = () => app.frame.evaluate(() => { const e = new Event('beforeunload', { cancelable: true }); window.dispatchEvent(e); return e.defaultPrevented; });
  await app.download(() => app.frame.click('#bExport'));
  await app.frame.waitForFunction(() => /heruntergeladen|unverändert/.test(document.getElementById('docState').textContent + document.getElementById('status').textContent));
  assert.equal(await leaving(), false, 'nothing to keep right after the download');
  await editDoc(app);
  await app.frame.click('#pageTitle');
  await app.frame.fill('#pageTitle', 'Ein neuer Titel');
  assert.equal(await leaving(), true, 'the typed title is not lost without a question');
  await app.page.context().close();
});
