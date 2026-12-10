// Z01–Z06: the project as a ZIP file, against the unpacked final SCORM ZIP in the MOCK LMS player.
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { zipSync, unzipSync, strToU8 } from '../../media/vendor/fflate/browser.js';
import { launch, openApp, helpers, tempFile, ROOT, PLAYER, files, picture, importZip } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

const WELTRAUM = new Uint8Array(fs.readFileSync(path.join(ROOT, 'dist', 'samples', 'weltraum.zip')));
const original = unzipSync(WELTRAUM);
const decode = (b) => new TextDecoder().decode(b);
const sorted = (o) => Object.keys(o).filter((k) => !k.endsWith('/')).sort();

async function exportZip(app) {
  const dl = await app.download(() => app.frame.click('#bExport'));
  await app.frame.waitForFunction(() => /^ZIP-Datei „/.test(document.getElementById('status').textContent));
  return dl;
}
async function refused(app, file, reason) {
  await importZip(app, file);
  await app.waitDialog('Projekt nicht geöffnet');
  const body = await app.frame.textContent('#dlgBody');
  assert.match(body, reason);
  assert.match(body, /Dein bisheriges Projekt ist unverändert\./);
  await app.answer('#dlg button[value="ok"]');
}

test('Z01: export, close, start again, import: the whole project with the latest changes', async () => {
  const app = await openApp(browser);
  await app.replaceInCode('Willkommen an Bord!', 'Willkommen an Bord, Crew!');
  await app.openFile('seiten/raketen.html');
  await app.replaceInCode('</h1>', '</h1>\n  <p>Countdown läuft.</p>');
  await picture(app, 'start platz.png', original['bilder/rakete.png']);
  const lastText = await app.text();   // the open page is taken into the ZIP without switching pages
  const dl = await exportZip(app);
  assert.equal(dl.name, 'Weltraum.zip');
  await app.context.close();

  const zipped = unzipSync(dl.bytes);
  assert.deepEqual(sorted(zipped), [...sorted(original), 'bilder/start platz.png'].sort());
  assert.ok(Object.keys(zipped).every((n) => !n.startsWith('/') && !n.includes('\\')), 'no folder around, relative paths');

  const again = await openApp(browser);
  await importZip(again, tempFile('Weltraum.zip', dl.bytes));
  assert.match(await again.status(), /^Projekt geöffnet: Weltraum\.zip/);
  assert.deepEqual((await files(again)).sort(), sorted(zipped));
  assert.match(await again.text(), /Willkommen an Bord, Crew!/);
  await again.openFile('seiten/raketen.html');
  assert.equal(await again.text(), lastText);
  assert.match(lastText, /<img src="\.\.\/bilder\/start%20platz\.png" alt="">/);
  assert.equal(await again.frame.textContent('#docState'), 'unverändert');
  // an unchanged second export gives the same bytes for every file
  const second = unzipSync((await exportZip(again)).bytes);
  for (const n of sorted(zipped)) assert.deepEqual(second[n], zipped[n], n);
  assert.deepEqual([...again.errors], []);
  await again.context.close();
});

test('Z02: an unchanged page with BOM and CRLF keeps its bytes; a changed one keeps its line ends', async () => {
  const bomCrlf = Uint8Array.from([0xef, 0xbb, 0xbf, ...strToU8('<!DOCTYPE html>\r\n<html lang="de">\r\n<head>\r\n  <meta charset="utf-8">\r\n  <title>Grüße</title>\r\n</head>\r\n<body>\r\n  <p>Grüße aus der Klasse 7b</p>\r\n</body>\r\n</html>\r\n')]);
  const other = strToU8(decode(bomCrlf.subarray(3)).replace('Grüße aus', 'Zweite Seite aus'));
  const app = await openApp(browser);
  await importZip(app, tempFile('crlf.zip', zipSync({ 'index.html': bomCrlf, 'b.html': Uint8Array.from([0xef, 0xbb, 0xbf, ...other]) })));
  await app.openFile('b.html');
  await app.openFile('index.html');
  await app.openFile('b.html');
  await app.replaceInCode('Zweite Seite', 'Andere Seite');
  const z = unzipSync((await exportZip(app)).bytes);
  assert.deepEqual(z['index.html'], bomCrlf, 'opened, not changed: original bytes');
  const b = z['b.html'];
  assert.deepEqual([...b.subarray(0, 3)], [0xef, 0xbb, 0xbf], 'the BOM stays');
  const text = decode(b.subarray(3));
  assert.match(text, /Andere Seite aus der Klasse 7b/);
  assert.equal(text.split('\r\n').length - 1, 10, 'every line still ends in CRLF');
  assert.doesNotMatch(text.replace(/\r\n/g, ''), /\n/);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('Z03: CSS and pictures come back byte for byte; the CSS file stays read-only', async () => {
  const app = await openApp(browser);
  await app.frame.click('#files li[data-path="css/stil.css"]');
  await app.waitDialog('css/stil.css (nur lesen)');
  assert.equal(await app.frame.textContent('#dlg pre.cssView'), decode(original['css/stil.css']));
  assert.equal(await app.frame.$$eval('#dlg textarea, #dlg [contenteditable], #dlg input:not([type=file])', (n) => n.length), 0);
  await app.answer('#dlg button[value="ok"]');
  assert.equal(await app.frame.textContent('#docName'), 'index.html', 'the CSS file is not opened for editing');
  await app.replaceInCode('Willkommen', 'Hallo');
  const z = unzipSync((await exportZip(app)).bytes);
  for (const n of sorted(original).filter((x) => x !== 'index.html')) assert.deepEqual(z[n], original[n], n);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('Z04: a broken, unsupported or too large ZIP is refused with a reason; the project before stays as it was', async () => {
  const app = await openApp(browser);
  await app.replaceInCode('Willkommen an Bord!', 'Willkommen, Z04!');
  const before = await app.text(), list = await files(app);
  const page = '<!DOCTYPE html><title>x</title><p>x</p>';
  await refused(app, tempFile('kaputt.zip', strToU8('das ist keine ZIP-Datei')), /keine ZIP-Datei/);
  await refused(app, tempFile('skript.zip', zipSync({ 'index.html': strToU8(page), 'js/spiel.js': strToU8('alert(1)') })), /js\/spiel\.js“ gehört nicht zu einem Projekt/);
  await refused(app, tempFile('ohne-start.zip', zipSync({ 'seiten/a.html': strToU8(page) })), /index\.html/);
  await refused(app, tempFile('gross.zip', zipSync({ 'index.html': strToU8(page), 'b.html': new Uint8Array(1024 * 1024 + 1).fill(0x61) })), /b\.html“ ist größer als 1 MB/);
  await refused(app, tempFile('css.zip', zipSync({ 'index.html': strToU8(page), 'a.css': strToU8('@import "b.css";') })), /@import/);
  const cut = zipSync({ 'index.html': strToU8(page + 'x'.repeat(4000)) });
  await refused(app, tempFile('abgebrochen.zip', cut.subarray(0, cut.length - 30)), /beschädigt oder unvollständig/);
  assert.equal(await app.text(), before);
  assert.deepEqual(await files(app), list);
  assert.equal(await app.frame.textContent('#docState'), 'nicht heruntergeladen');
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('Z05: cancelling a change of project keeps the current input', async () => {
  const app = await openApp(browser);
  await app.replaceInCode('Willkommen an Bord!', 'Willkommen, Z05!');
  const before = await app.text();
  // the question before leaving: cancel
  await app.frame.click('#bProject');
  await app.waitDialog('Dein Projekt ist noch nicht heruntergeladen');
  await app.answer('#dlg button[value="cancel"]');
  assert.equal(await app.text(), before);
  // go on without download, then cancel the file dialog's question
  await app.frame.click('#bProject');
  await app.waitDialog('Dein Projekt ist noch nicht heruntergeladen');
  await app.answer('#dlg button[value="discard"]');
  await app.waitDialog('Projekt öffnen');
  await app.answer('#dlg button[value="cancel"]');
  assert.equal(await app.text(), before);
  assert.equal(await app.frame.textContent('#docState'), 'nicht heruntergeladen');
  // "Projekt herunterladen" in the question downloads and stops there: the pupil checks the download first
  await app.frame.click('#bProject');
  await app.waitDialog('Dein Projekt ist noch nicht heruntergeladen');
  const dl = await app.download(() => app.frame.click('#dlg button[value="export"]'));
  await app.frame.waitForFunction(() => !document.getElementById('dlg').open);
  assert.match(await app.status(), /Prüfe, ob die ZIP-Datei in deinen Downloads angekommen ist/);
  assert.match(decode(unzipSync(dl.bytes)['index.html']), /Willkommen, Z05!/);
  assert.equal(await app.frame.textContent('#docState'), 'heruntergeladen');
  // the next try asks whether the file was saved; only "ja" goes on
  await app.frame.click('#bProject');
  await app.waitDialog('Ist deine ZIP-Datei gespeichert?');
  await app.answer('#dlg button[value="saved"]');
  await app.waitDialog('Projekt öffnen');
  await app.answer('#dlg button[value="cancel"]');
  assert.equal(await app.text(), before);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('Z07: a download the browser refuses: the project is not replaced without asking', async () => {
  const app = await openApp(browser, { context: { acceptDownloads: false } });
  await app.replaceInCode('Willkommen an Bord!', 'Willkommen, Z07!');
  const before = await app.text();
  await app.frame.click('#bExport');
  await app.frame.waitForFunction(() => /zum Herunterladen erstellt/.test(document.getElementById('status').textContent));
  // the browser threw the file away; the app cannot know that, so it asks before the work could be lost
  await app.frame.click('#bProject');
  await app.waitDialog('Ist deine ZIP-Datei gespeichert?');
  await app.answer('#dlg button[value="cancel"]');
  assert.equal(await app.text(), before);
  await app.frame.click('#bProject');
  await app.waitDialog('Ist deine ZIP-Datei gespeichert?');
  await app.answer('#dlg button[value="export"]');
  assert.equal(await app.frame.evaluate(() => document.getElementById('dlg').open), false, 'downloading again does not replace the project');
  assert.equal(await app.text(), before);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('Z06: two sessions of the package in one browser do not share changes', async () => {
  const a = await openApp(browser);
  await a.replaceInCode('Willkommen an Bord!', 'Nur in Sitzung A');
  await a.openFile('seiten/sonne.html');
  // a second tab of the same browser profile
  const page = await a.context.newPage();
  const errors = [];
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.goto(PLAYER + '&opts=%7B%7D');
  const frame = await (await page.waitForSelector('#scorm_object')).contentFrame();
  const b = helpers(page, frame, { context: a.context, requests: [], refused: [], errors });
  await frame.waitForFunction(() => document.getElementById('docName').textContent === 'index.html');
  await b.closeTask();
  assert.doesNotMatch(await b.text(), /Nur in Sitzung A/);
  assert.equal(await b.frame.textContent('#docState'), 'unverändert');
  await b.replaceInCode('Willkommen an Bord!', 'Nur in Sitzung B');
  await a.openFile('index.html');
  assert.match(await a.text(), /Nur in Sitzung A/);
  assert.doesNotMatch(await a.text(), /Sitzung B/);
  // nothing in the browser's storage
  const stored = await frame.evaluate(async () => ({ local: localStorage.length, session: sessionStorage.length, cookie: document.cookie, idb: (await indexedDB.databases()).length }));
  assert.deepEqual(stored, { local: 0, session: 0, cookie: '', idb: 0 });
  assert.deepEqual([...a.errors, ...errors], []);
  await a.context.close();
});
