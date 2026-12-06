// The follow-up findings of the independent review of 1.0.0 (issue #63, recorded in docs/STATUS.md under 1.0.0),
// corrected after 1.0.1 (owner's decision of 2026-12-06: correct all of them):
// * P2, the page view's link command: a new link at a caret directly in a list (<ul>), or around a selection that
//   holds a button, is not valid HTML. The same holds for a new picture directly in a list (found while correcting).
// * P2, the end of the body as fallback: with an open comment at the end of the code, or with the only <body> …
//   </body> pair inside a <template>, the markup landed where the page does not show it, and the editor said it was
//   inserted.
// * The view difference left optional in the owner's decision of #63: without an unambiguous body the code refused
//   an insertion, the page view still made it.
// Each test failed against 1.0.1 (37c8a4f) first. MOCK of the C++ core (harness.mjs).
import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { stageUi, ROOT } from '../../tools/stage-ui.mjs';
import { b64, chromium, openUi, PROJECT } from './harness.mjs';

const stage = stageUi(path.join(ROOT, 'tests', '.stage', 'unit63'));
const { placeFor } = await import(pathToFileURL(path.join(stage, 'js', 'insertplace.js')).href);

const IMG = '<img id="probe" src="a.png" alt="">';

// ---------------------------------------------------------------- the end of the body (unit, then the browser)

const FALLBACK = [
  // [name, code, expected: 'refused' with the text, or 'end' with the code after the insertion]
  ['an open comment at the end of the code (implied body)', '<!doctype html><title>T</title><p>Text</p><!-- open', 'refused',
    'Nichts eingefügt: Am Ende deiner Seite ist ein Kommentar <!-- nicht mit --> geschlossen. Prüfe den HTML-Code.'],
  ['an open comment in front of </body>', '<!doctype html>\n<html>\n<head><title>T</title></head>\n<body>\n<p>Text</p>\n<!-- open\n</body>\n</html>', 'nobody'],
  // the browser drops a tag left unfinished at the end of the code: the picture goes in front of it (as in 1.0.1)
  ['an unfinished tag at the end of the code', '<!doctype html><title>T</title><p>Text</p><img src="a', 'end',
    '<!doctype html><title>T</title><p>Text</p>' + IMG + '<img src="a'],
  ['the only <body> pair inside a <template> of the head', '<!doctype html><html><head><template><body><p>Vorlage</p></body></template></head><p>Text</p></html>', 'end',
    '<!doctype html><html><head><template><body><p>Vorlage</p></body></template></head><p>Text</p>' + IMG + '</html>'],
  ['a <body> pair inside a <template> and one outside', '<!doctype html>\n<html>\n<head><template><body>x</body></template></head>\n<body>\n<p>Text</p>\n</body>\n</html>', 'end',
    '<!doctype html>\n<html>\n<head><template><body>x</body></template></head>\n<body>\n<p>Text</p>\n' + IMG + '\n</body>\n</html>'],
  ['a <template> left open in the body', '<!doctype html>\n<html>\n<head><title>T</title></head>\n<body>\n<template><p>a</p>\n</body>\n</html>', 'nobody'],
  // unchanged: a closed comment at the end of the body, and the implied body
  ['a closed comment at the end', '<!doctype html><title>T</title><p>Text</p><!-- zu -->', 'end', '<!doctype html><title>T</title><p>Text</p><!-- zu -->' + IMG],
  ['an implied body', '<!doctype html><title>T</title><p>Text</p>', 'end', '<!doctype html><title>T</title><p>Text</p>' + IMG],
];

test('#63 follow-up unit: the end of the body is used only where the new element really stands in the body', () => {
  for (const [name, src, expected, value] of FALLBACK) {
    const r = placeFor(src, null, IMG);
    if (expected === 'nobody') { assert.equal(r, null, name); continue; }
    if (expected === 'refused') { assert.equal(r?.refused, value, name); continue; }
    assert.equal(r?.fallback, true, name);
    assert.equal(src.slice(0, r.at) + r.text + src.slice(r.end), value, name);
  }
  // a caret the pupil set right at the end of an open comment is no place either
  const src = FALLBACK[0][1];
  assert.equal(placeFor(src, [src.length, src.length], IMG)?.refused, FALLBACK[0][3]);
});

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

test('#63 follow-up browser: where the end of the body is used, the new picture is in the page\'s body', async () => {
  const page = await browser.newPage();
  for (const [name, src, expected, value] of FALLBACK) {
    if (expected !== 'end') continue;
    const found = await page.evaluate((html) => {
      const doc = new DOMParser().parseFromString(html, 'text/html');
      const probe = doc.getElementById('probe');
      return !!probe && doc.body.contains(probe);
    }, value);
    assert.equal(found, true, name);
  }
  await page.close();
});

// ---------------------------------------------------------------- the editor (MOCK of the C++ core)

const H = '<!DOCTYPE html>\n<html lang="de">\n<head>\n  <meta charset="utf-8">\n  <title>Tiere</title>\n</head>\n';
const LIST = H + '<body>\n  <ul><li>Vogel</li></ul>\n  <p>Vor<button type="button">Taste</button>Nach</p>\n</body>\n</html>\n';
const PIC = '<img src="bilder/katze.png" alt="">';
const atEnd = (src, line) => src.replace('</body>', line + '\n</body>');

async function openPage(source, shown = true) {
  const ui = await openUi(browser);
  await ui.page.route('https://projekt.example/**', (route) => route.fulfill({ contentType: 'image/svg+xml', body: '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="16"/>' }));
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(source)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  if (shown) {
    await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
    await ui.frame.locator('body').waitFor();
  }
  return ui;
}
const status = (ui) => ui.page.textContent('#status');
// the picture command is in the header; the others are in the page's toolbar
const button = (command) => (command === 'image' ? '#bPicture' : `[data-edit="${command}"]`);
// a caret or selection in the page, set by a function of the page's body
const select = (ui, fn) => ui.frame.locator('body').evaluate((b, fn) => {
  const d = b.ownerDocument;
  d.defaultView.focus();
  b.focus();
  new Function('b', 'd', fn)(b, d);
}, fn);
async function answerLink(ui, href) {
  await ui.page.waitForSelector('#dlg[open]');
  await ui.page.fill('#dlg input[type="text"]', href);
  await ui.answer('#dlg button[value="insert"]');
}
// carets directly in a list or a table: in front of the list item, in the white space the browser keeps in a list
// written over several lines, and in the white space of a table row
const SPREAD = H + '<body>\n  <ul>\n    <li>Vogel</li>\n  </ul>\n  <table>\n    <tr>\n      <td>Igel</td>\n    </tr>\n  </table>\n</body>\n</html>\n';
const IN_LIST = [
  ['in front of the list item', LIST, 'd.getSelection().collapse(b.querySelector("ul"), 0);'],
  ['in the white space of a list', SPREAD, 'd.getSelection().collapse(b.querySelector("ul").firstChild, 2);'],
  ['in the white space of a table row', SPREAD, 'd.getSelection().collapse(b.querySelector("tr").firstChild, 2);'],
];

test('#63 follow-up: a new link, picture or line break at a caret directly in a list or table row goes to the end of the body, the list stays as written', async () => {
  for (const [where, source, fn] of IN_LIST) {
    for (const [command, line, answer] of [
      ['link', '  <a href="igel.html">igel.html</a>', (ui) => answerLink(ui, 'igel.html')],
      ['image', '  ' + PIC, (ui) => ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' })],
      ['br', '  <br>', async () => {}],
    ]) {
      const LIST = source;
      const ui = await openPage(LIST);
      await select(ui, fn);
      await ui.page.click(button(command));
      await answer(ui);
      const name = command + ' ' + where;
      assert.equal(await ui.text(), atEnd(LIST, line), name);
      assert.match(await status(ui), /m Ende deiner Seite/i, name);
      await ui.page.click('#bUndo');
      assert.equal(await ui.text(), LIST, name + ': one undo step');
      assert.deepEqual(ui.errors, []);
      await ui.page.close();
    }
  }
  // a caret in the list item is still used
  const ui = await openPage(LIST);
  await select(ui, 'd.getSelection().collapse(b.querySelector("li").firstChild, 5);');
  await ui.page.click('[data-edit="link"]');
  await answerLink(ui, 'igel.html');
  assert.equal(await ui.text(), LIST.replace('Vogel</li>', 'Vogel<a href="igel.html">igel.html</a></li>'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('#63 follow-up: a link around a selection that holds a button is refused before the dialog; in the button it goes to the end of the body', async () => {
  const ui = await openPage(LIST);
  await select(ui, 'const p = b.querySelector("p"); d.getSelection().setBaseAndExtent(p.firstChild, 0, p.lastChild, p.lastChild.length);');
  await ui.page.click('[data-edit="link"]');
  await ui.page.waitForTimeout(200);
  assert.equal(await ui.page.locator('#dlg[open]').count(), 0, 'no dialog');
  assert.equal(await ui.text(), LIST);
  assert.match(await status(ui), /Knopf/);
  assert.equal(await ui.page.locator('#status.warn').count(), 1);
  // the caret inside the button's text: a link may not stand in a button
  await select(ui, 'd.getSelection().collapse(b.querySelector("button").firstChild, 2);');
  await ui.page.click('[data-edit="link"]');
  await answerLink(ui, 'igel.html');
  assert.equal(await ui.text(), atEnd(LIST, '  <a href="igel.html">igel.html</a>'));
  assert.match(await status(ui), /m Ende deiner Seite/i);
  // a selection of text only is still linked
  await ui.page.click('#bUndo');
  await select(ui, 'const t = b.querySelector("p").firstChild; d.getSelection().setBaseAndExtent(t, 0, t, 3);');
  await ui.page.click('[data-edit="link"]');
  await answerLink(ui, 'igel.html');
  assert.equal(await ui.text(), LIST.replace('<p>Vor', '<p><a href="igel.html">Vor</a>'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('#63 follow-up: without an unambiguous body the page view inserts nothing at a chosen place either, as the code does', async () => {
  const open = H + '<body>\n  <p>Hier steht dein Text.</p>\n  <p><a href="igel.html">Zum Igel</a></p>\n</html>\n';     // </body> left out
  const ui = await openPage(open);
  const at = 'd.getSelection().collapse(b.querySelector("p").firstChild, 4);';
  for (const [command, answer] of [
    ['br', async () => {}],
    ['link', null],
    ['image', null],
  ]) {
    await select(ui, at);
    await ui.page.click(button(command));
    if (answer) await answer(ui);
    await ui.page.waitForTimeout(150);
    assert.equal(await ui.page.locator('#dlg[open]').count(), 0, command + ': no dialog');
    assert.equal(await ui.count('pickPicture'), 0, command + ': no file dialog');
    assert.equal(await ui.text(), open, command);
    assert.match(await status(ui), /Nichts eingefügt: Im HTML-Code ist nicht klar/, command);
  }
  // the editor's own copy of a link, pasted at the chosen place: nothing either
  const clip = (type) => ui.page.evaluate((type) => {
    const win = document.getElementById('visualFrame').contentWindow;
    if (type !== 'paste') window.clipForTest = new win.DataTransfer();
    win.document.dispatchEvent(new win.ClipboardEvent(type, { clipboardData: window.clipForTest, bubbles: true, cancelable: true }));
  }, type);
  await select(ui, 'const t = b.querySelector("a").firstChild; d.getSelection().setBaseAndExtent(t, 0, t, t.length);');
  await clip('copy');
  await select(ui, at);
  await clip('paste');
  await ui.page.waitForTimeout(150);
  assert.equal(await ui.text(), open, 'paste');
  assert.match(await status(ui), /Nichts eingefügt: Im HTML-Code ist nicht klar/, 'paste');
  // typing in the page still works
  await select(ui, at);
  await ui.page.keyboard.type('X');
  assert.equal(await ui.text(), open.replace('Hier steht', 'HierX steht'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});
