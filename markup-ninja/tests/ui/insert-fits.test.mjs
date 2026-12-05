// Issue #63 (1.0.0): an assisted insertion is never the cause of a defect in the pupil's code. Pupils may hand in
// broken code and correct it themselves; the editor repairs nothing. But what an insertion writes is valid HTML
// where it stands and leaves the rest of the page as it was (insertplace.js, fits). A place where that is not so is
// treated like no place: the end of the body; if an element of the pupil is still open there, nothing is inserted
// and the pupil reads which one.
// Unit tests of ui/js/insertplace.js in Node, a check of the results in a real browser (DOMParser), and browser tests
// with the MOCK of the C++ core (harness.mjs).
import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { stageUi, ROOT } from '../../tools/stage-ui.mjs';
import { b64, chromium, openUi, PROJECT } from './harness.mjs';

const stage = stageUi(path.join(ROOT, 'tests', '.stage', 'unit'));
const { placeFor, tableMarkup } = await import(pathToFileURL(path.join(stage, 'js', 'insertplace.js')).href);

const IMG = '<img id="probe" src="a.png" alt="">';
const LINK = '<a id="probe" href="x.html">x.html</a>';
const BR = '<br id="probe">';
const TABLE = tableMarkup(1, 1, false, true).markup.replace('<table', '<table id="probe"');
const H = '<!doctype html>\n<html>\n<head><title>T</title></head>\n';

// [name, code with the place ("|" a caret, "[…]" a selection, neither: no place), markup, expected outcome]
// outcome: 'place' (at the chosen place), 'end' (at the end of the body), 'refused' (nothing, with a hint).
const CASES = [
  // the five edge cases of Codex's review of beta.8 and the classes they stand for
  ['caret between <tr> and <td>', H + '<body>\n<table>\n  <tr>|<td>x</td></tr>\n</table>\n</body>\n</html>', IMG, 'end'],
  ['caret between </tr> and </table>', H + '<body>\n<table>\n  <tr><td>x</td></tr>|\n</table>\n</body>\n</html>', IMG, 'end'],
  ['a table in a table row', H + '<body>\n<table>\n  <tr>|<td>x</td></tr>\n</table>\n</body>\n</html>', TABLE, 'end'],
  ['a selection over two paragraphs', H + '<body>\n<p>a[b</p><p>c]d</p>\n</body>\n</html>', IMG, 'end'],
  ['a selection that opens a <div>', H + '<body>\n<p>a[b</p><div>c]d</div>\n</body>\n</html>', IMG, 'end'],
  ['a selection over the end of a <b>', H + '<body>\n<p><b>a[b</b>c]d</p>\n</body>\n</html>', IMG, 'end'],
  ['inside &nbsp without its semicolon', H + '<body>\n<p>x &|nbsp y</p>\n</body>\n</html>', IMG, 'end'],
  ['inside &nbsp; behind the &', H + '<body>\n<p>x &|nbsp; y</p>\n</body>\n</html>', IMG, 'end'],
  ['inside &#228;', H + '<body>\n<p>x &#2|28; y</p>\n</body>\n</html>', IMG, 'end'],
  ['a table in the middle of a paragraph', H + '<body>\n<p>a|b</p>\n</body>\n</html>', TABLE, 'end'],
  ['a table in a heading', H + '<body>\n<h1>a|b</h1>\n</body>\n</html>', TABLE, 'end'],
  ['a link in a link', H + '<body>\n<p><a href="y.html">a|b</a></p>\n</body>\n</html>', LINK, 'end'],
  ['a picture between list items', H + '<body>\n<ul>\n  <li>a</li>|\n</ul>\n</body>\n</html>', IMG, 'end'],
  ['a picture in a <select>', H + '<body>\n<select><option>a</option>|</select>\n</body>\n</html>', IMG, 'end'],
  ['a picture in an <svg>', H + '<body>\n<svg>|</svg>\n</body>\n</html>', IMG, 'end'],
  // places that fit stay in use
  ['a picture in a table cell', H + '<body>\n<table>\n  <tr><td>x|</td></tr>\n</table>\n</body>\n</html>', IMG, 'place'],
  ['a table in a table cell', H + '<body>\n<table>\n  <tr><td>x|</td></tr>\n</table>\n</body>\n</html>', TABLE, 'place'],
  ['a table between paragraphs', H + '<body>\n<p>a</p>|\n<p>b</p>\n</body>\n</html>', TABLE, 'place'],
  ['a table in a <div>', H + '<body>\n<div>|</div>\n</body>\n</html>', TABLE, 'place'],
  ['a picture in a link', H + '<body>\n<p><a href="y.html">a|b</a></p>\n</body>\n</html>', IMG, 'place'],
  ['a line break in a paragraph', H + '<body>\n<p>a|b</p>\n</body>\n</html>', BR, 'place'],
  ['a link in a list item', H + '<body>\n<ul>\n  <li>a|</li>\n</ul>\n</body>\n</html>', LINK, 'place'],
  ['a selection of a whole element', H + '<body>\n<p>a[<b>b</b>]c</p>\n</body>\n</html>', IMG, 'place'],
  ['a selection in one text', H + '<body>\n<p>a[bc]d</p>\n</body>\n</html>', IMG, 'place'],
  ['behind &nbsp;', H + '<body>\n<p>x &nbsp;| y</p>\n</body>\n</html>', IMG, 'place'],
  ['a caret in a <template> (the pupil\'s choice, accepted)', H + '<body>\n<template><p>a|b</p></template>\n</body>\n</html>', IMG, 'place'],
  ['an implied body', '<!doctype html><title>T</title><p>A|</p>', IMG, 'place'],
  ['no place, an implied body, a table', '<!doctype html><title>T</title><p>A</p>\n', TABLE, 'end'],
  // broken code of the pupil: never repaired; the end of the body only if the markup is valid there
  ['no place, a table behind an open <p> (valid with <!doctype html>)', H + '<body>\n<p>text\n</body>\n</html>', TABLE, 'end'],
  ['no place, a table behind an open <p> without a doctype (quirks)', '<html><body>\n<p>text\n</body></html>', TABLE, 'refused'],
  ['no place, a picture behind an open <table>', H + '<body>\n<table>\n  <tr><td>x</td></tr>\n</body>\n</html>', IMG, 'refused'],
  ['no place, a link behind an open <a>', H + '<body>\n<p><a href="y.html">text\n</body>\n</html>', LINK, 'refused'],
  ['no place, a picture behind an open <ul>', H + '<body>\n<ul>\n  <li>a</li>\n</body>\n</html>', IMG, 'refused'],
  ['no place, a picture behind an open <div> (valid there)', H + '<body>\n<div>\n  <p>a</p>\n</body>\n</html>', IMG, 'end'],
  ['a misnested <b> before the caret stays as written', H + '<body>\n<p><b><i>a</b></i>|</p>\n</body>\n</html>', IMG, 'place'],
];

function parse(code) {
  let src = code, a = null, b = null;
  if (src.includes('[')) { a = src.indexOf('['); src = src.replace('[', ''); b = src.indexOf(']'); src = src.replace(']', ''); }
  else if (src.includes('|')) { a = b = src.indexOf('|'); src = src.replace('|', ''); }
  return { src, place: a === null ? null : [a, b] };
}
function outcome(code, markup) {
  const { src, place } = parse(code);
  const r = placeFor(src, place, markup);
  if (!r) return { kind: 'nobody' };
  if (r.refused) return { kind: 'refused', text: r.refused, src };
  return { kind: r.fallback ? 'end' : 'place', out: src.slice(0, r.at) + r.text + src.slice(r.end), at: r.at, r, src };
}

// ---------------------------------------------------------------- unit tests

test('#63 unit: a place is used only where the markup is valid HTML; otherwise the end of the body; else nothing', () => {
  for (const [name, code, markup, expected] of CASES) {
    const got = outcome(code, markup);
    assert.equal(got.kind, expected, name);
    if (got.kind !== 'refused') {
      // the code of the pupil stays byte for byte; only the markup (and its line at the end of the body) is new
      assert.equal(got.out.replace(got.r.text, ''), got.src.slice(0, got.at) + got.src.slice(got.r.end), name);
      if (got.kind === 'place') assert.equal(got.r.end - got.at, parse(code).place[1] - parse(code).place[0], name);
    }
  }
});

test('#63 unit: a refusal names the element that is still open at the end of the body', () => {
  const text = (name) => outcome(CASES.find((c) => c[0] === name)[1], CASES.find((c) => c[0] === name)[2]).text;
  assert.equal(text('no place, a picture behind an open <table>'), 'Nichts eingefügt: Am Ende deiner Seite ist <table> noch nicht geschlossen. Prüfe den HTML-Code.');
  assert.match(text('no place, a link behind an open <a>'), /<a> noch nicht geschlossen/);
  assert.match(text('no place, a picture behind an open <ul>'), /<ul> noch nicht geschlossen/);
});

// ---------------------------------------------------------------- the browser's view of the results

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

test('#63 browser: every insertion leaves the page as it was, plus the new element exactly where it was written', async () => {
  const page = await browser.newPage();
  for (const [name, code, markup] of CASES) {
    const got = outcome(code, markup);
    if (got.kind === 'refused' || got.kind === 'nobody') continue;
    // a comment right in front of the new markup: the browser keeps comments where they are written, also in a
    // table, so the new element must follow it directly in the page
    const marked = got.src.slice(0, got.at) + got.r.text.replace(markup, '<!--P-->' + markup) + got.src.slice(got.r.end);
    const problem = await page.evaluate(([before, after]) => {
      const shape = (el) => el.localName + '(' + Array.from(el.children).map(shape).join(',') + ')';
      const text = (doc) => doc.body.textContent.replace(/\s+/g, ' ').trim();
      const a = new DOMParser().parseFromString(before, 'text/html');
      const b = new DOMParser().parseFromString(after, 'text/html');
      if (a.compatMode !== b.compatMode) return 'the document mode changed';
      // the content of a <template> is not part of the page; it is looked at on its own
      const probe = b.getElementById('probe') || Array.from(b.querySelectorAll('template'), (t) => t.content.getElementById('probe')).find(Boolean);
      if (!probe) return 'the new element is not in the page';
      // the comment directly in front, or at the end of an element in front that the new element ends where its
      // end tag may be left out (a table behind an open <p>)
      let mark = probe.previousSibling;
      while (mark && mark.nodeType === 1) mark = mark.lastChild;
      if (!mark || mark.nodeType !== 8 || mark.data !== 'P') return 'the browser moved the new element (now in <' + probe.parentNode.localName + '>)';
      if (b.querySelectorAll('#probe').length > 1) return 'the new element is in the page twice';
      mark.remove();
      probe.remove();
      if (shape(a.documentElement) !== shape(b.documentElement)) return 'the page around it changed: ' + shape(a.body) + ' / ' + shape(b.body);
      if (text(a) !== text(b) && !/^x\.html$/.test(text(b).replace(text(a), '').trim())) return 'the text of the page changed: "' + text(a) + '" / "' + text(b) + '"';
      return '';
    }, [got.src.slice(0, got.at) + got.src.slice(got.r.end), marked]);   // a selection is taken out: the page without it
    assert.equal(problem, '', name);
  }
  // the edge cases as beta.8 wrote them are caught by this check (the check itself is sound)
  const beta8 = [
    H + '<body>\n<table>\n  <tr><img id="probe" src="a.png" alt=""><td>x</td></tr>\n</table>\n</body>\n</html>',
    H + '<body>\n<p>a<table id="probe"><tr><td></td></tr></table>b</p>\n</body>\n</html>',
    H + '<body>\n<p><a href="y.html">a<a id="probe" href="x.html">x.html</a>b</a></p>\n</body>\n</html>',
  ];
  for (const after of beta8) {
    const moved = await page.evaluate((after) => {
      const b = new DOMParser().parseFromString(after.replace(/(<(?:img|table|a) id="probe")/, '<!--P-->$1'), 'text/html');
      const p = b.getElementById('probe');
      return !p.previousSibling || p.previousSibling.nodeType !== 8 || b.body.querySelectorAll('p').length > 1;
    }, after);
    assert.equal(moved, true, after);
  }
  await page.close();
});

// ---------------------------------------------------------------- the editor (MOCK of the C++ core)

const DOC = '<!DOCTYPE html>\n<html lang="de">\n<head>\n  <meta charset="utf-8">\n  <title>Tiere</title>\n</head>\n<body>\n  <table>\n    <tr><td>Igel</td></tr>\n  </table>\n  <p>Hier <b>steht</b> dein Text.</p>\n</body>\n</html>\n';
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

test('#63: "Bild einfügen" with the code\'s caret in a table row or a selection over parts of elements goes before </body>; nothing of the code is deleted', async () => {
  const cases = [
    [[DOC.indexOf('<td>'), DOC.indexOf('<td>')], 'caret between <tr> and <td>'],
    [[DOC.indexOf('ier <b>'), DOC.indexOf('eht</b>')], 'a selection from the text into the <b>'],
  ];
  for (const [[a, b], name] of cases) {
    const ui = await openPage(DOC);
    await ui.page.locator('#src').evaluate((src, [a, b]) => { src.focus(); src.setSelectionRange(a, b); }, [a, b]);
    await ui.page.click('#bPicture');
    await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
    assert.equal(await ui.text(), atEnd(DOC, '  ' + PIC), name);
    assert.match(await status(ui), /m Ende deiner Seite/i, name);
    await ui.page.keyboard.press('Control+z');
    assert.equal(await ui.text(), DOC, name + ': one undo step');
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
  // a caret in a table cell is still used
  const ui = await openPage(DOC);
  const cell = DOC.indexOf('Igel') + 4;
  await ui.page.locator('#src').evaluate((src, o) => { src.focus(); src.setSelectionRange(o, o); }, cell);
  await ui.page.click('#bPicture');
  await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
  assert.equal(await ui.text(), DOC.replace('Igel</td>', 'Igel' + PIC + '</td>'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('#63: an element of the pupil still open at the end of the body: nothing is inserted, the hint names it, the code stays as written', async () => {
  const open = DOC.replace('  </table>\n', '');                 // the pupil forgot </table>
  const ui = await openPage(open, false);
  await ui.page.waitForTimeout(300);
  await ui.page.click('#bPicture');                             // the code's caret at 0: no place
  assert.equal(await ui.count('pickPicture'), 0, 'no file dialog for a picture that cannot go anywhere');
  assert.equal(await ui.text(), open);
  assert.equal(await status(ui), 'Nichts eingefügt: Am Ende deiner Seite ist <table> noch nicht geschlossen. Prüfe den HTML-Code.');
  assert.equal(await ui.page.locator('#status.warn').count(), 1);
  // the page's toolbar without a chosen place: the same
  if (await ui.page.isVisible('#visualFrame') && await ui.page.textContent('#visualHint') === 'Hier kannst du schreiben.') {
    await ui.page.click('[data-edit="br"]');
    assert.equal(await ui.text(), open);
    assert.match(await status(ui), /<table> noch nicht geschlossen/);
  }
  // the pupil corrects the code by hand; then the picture goes in
  await ui.page.locator('#src').evaluate((src) => { const o = src.value.indexOf('<p>'); src.focus(); src.setSelectionRange(o, o); });
  await ui.page.keyboard.type('</table>\n');                    // the new line keeps the indentation of its line
  assert.equal(await ui.text(), DOC);
  await ui.page.locator('#src').evaluate((src) => { src.focus(); src.setSelectionRange(0, 0); });
  await ui.page.click('#bPicture');
  await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
  assert.equal(await ui.text(), atEnd(DOC, '  ' + PIC));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});
