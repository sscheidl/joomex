// Browser tests of the corrections for 1.0.0-beta.2 (owner's decisions of 2026-11-28 after the native check of
// beta.1): Enter makes no second empty paragraph, deleting goes into the Recycle Bin, the printout has no automatic
// header and footer, the file menu moves with the arrow keys, the page pane keeps its name. Each was run against
// beta.1 (8608d4e) first and failed there (negative control, see docs/STATUS.md). MOCK of the C++ core as in
// ui.test.mjs.
import test from 'node:test';
import assert from 'node:assert/strict';
import { chromium, openUi, b64, PROJECT } from './harness.mjs';

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

async function openPage(source, width = 1280) {
  const ui = await openUi(browser);
  await ui.page.setViewportSize({ width, height: 760 });
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(source)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
  await ui.frame.locator('body').waitFor();
  return ui;
}
// The caret into the `n`th element matching `selector`, at `offset` of its first text ('end': after its last text).
async function caret(ui, selector, offset, n = 0) {
  await ui.frame.locator(selector).nth(n).evaluate((el, at) => {
    const d = el.ownerDocument;
    d.defaultView.focus();
    d.body.focus();
    const w = d.createTreeWalker(el, 4);
    let t, last = null, first = null;
    while ((t = w.nextNode())) { first ??= t; last = t; }
    if (at === 'end') d.getSelection().collapse(last, last.data.length);
    else d.getSelection().collapse(first, at);
  }, offset);
}
const body = async (ui) => (await ui.text()).split('\n').slice(2).join('\n');

test('Enter makes no second empty paragraph: the browser shows neither of them', async () => {
  const ui = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Vorher <b>fett</b></p>\r\n<p>Danach</p>\r\n');
  await caret(ui, 'b', 'end');
  await ui.page.keyboard.press('Enter');
  assert.equal(await body(ui), '<p>Vorher <b>fett</b></p>\n<p></p>\n<p>Danach</p>\n', 'the first Enter starts a paragraph');
  await ui.page.keyboard.press('Enter');
  await ui.page.keyboard.press('Enter');
  assert.equal(await body(ui), '<p>Vorher <b>fett</b></p>\n<p></p>\n<p>Danach</p>\n', 'further Enter changes nothing');
  assert.equal(await ui.page.textContent('#status'), 'Hier ist schon ein leerer Absatz. Schreib zuerst etwas hinein.');
  await ui.page.keyboard.type('neu');
  assert.equal(await body(ui), '<p>Vorher <b>fett</b></p>\n<p>neu</p>\n<p>Danach</p>\n', 'typing fills the one new paragraph');
  // then Enter works again
  await ui.page.keyboard.press('Enter');
  await ui.page.keyboard.type('zwei');
  assert.equal(await body(ui), '<p>Vorher <b>fett</b></p>\n<p>neu</p>\n<p>zwei</p>\n<p>Danach</p>\n');

  // next to an empty paragraph already in the code: Enter at the start of the paragraph behind it and at the end of
  // the one before it adds no second one
  const start = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Eins</p>\r\n<p></p>\r\n<p>Zwei</p>\r\n');
  await caret(start, 'p', 0, 2);
  await start.page.keyboard.press('Enter');
  assert.equal(await body(start), '<p>Eins</p>\n<p></p>\n<p>Zwei</p>\n', 'at the start of the paragraph behind');
  await caret(start, 'p', 'end', 0);
  await start.page.keyboard.press('Enter');
  assert.equal(await body(start), '<p>Eins</p>\n<p></p>\n<p>Zwei</p>\n', 'at the end of the paragraph before');
  // Enter at the start of a paragraph never leaves a paragraph the browser does not show
  const top = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Eins</p>\r\n<p>Zwei</p>\r\n');
  await caret(top, 'p', 0, 1);
  for (let i = 0; i < 3; i++) await top.page.keyboard.press('Enter');
  assert.doesNotMatch(await body(top), /<p><\/p>/);
  assert.deepEqual(await top.frame.locator('p').evaluateAll((ps) => ps.filter((p) => p.getBoundingClientRect().height === 0).length), 0);

  // a line the code shows (<p><br></p>) is not empty: Enter there still starts a paragraph
  const shown = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Eins</p>\r\n<p><br></p>\r\n');
  await shown.frame.locator('p').nth(1).evaluate((p) => { const d = p.ownerDocument; d.defaultView.focus(); d.body.focus(); d.getSelection().collapse(p, 0); });
  await shown.page.keyboard.press('Enter');
  assert.notEqual(await body(shown), '<p>Eins</p>\n<p><br></p>\n', 'Enter in a seen blank line works');
  // Shift+Enter is not limited
  const br = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Eins</p>\r\n');
  await caret(br, 'p', 'end');
  await br.page.keyboard.press('Shift+Enter');
  await br.page.keyboard.press('Shift+Enter');
  assert.equal(await body(br), '<p>Eins<br><br></p>\n');
  for (const u of [ui, start, top, shown, br]) assert.deepEqual(u.errors, []);
});

test('deleting puts the file into the Recycle Bin, and says so', async () => {
  const ui = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Hallo</p>\r\n');
  await ui.page.locator('#files [data-path="seiten/tiere.html"]').click({ button: 'right' });
  await ui.page.click('#bDeleteFile');
  await ui.page.waitForSelector('dialog[open]');
  assert.equal(await ui.page.textContent('#dlgBody'), 'Möchtest du „seiten/tiere.html“ löschen? Sie kommt in den Papierkorb.');
  await ui.answer('#dlg button[value="delete"]');
  const request = await ui.last('deletePage');
  assert.equal(await ui.page.textContent('#status'), 'Kommt in den Papierkorb: seiten/tiere.html');
  await ui.deliver({ type: 'deletedPage', id: request.id });
  assert.equal(await ui.page.textContent('#status'), 'In den Papierkorb verschoben: seiten/tiere.html');
  // where Windows deleted the file for good after all, the status says so, as a warning
  await ui.page.locator('#files [data-path="index.html"]').click({ button: 'right' });
  await ui.page.click('#bDeleteFile');
  await ui.answer('#dlg button[value="delete"]');
  const second = await ui.last('deletePage');
  await ui.deliver({ type: 'deletedPage', id: second.id, message: '', forGood: true });
  assert.equal(await ui.page.textContent('#status'), 'Gelöscht, aber nicht im Papierkorb (Windows hat sie endgültig gelöscht): index.html');
  assert.equal(await ui.page.$eval('#status', (s) => s.classList.contains('warn')), true);
  // a file that cannot go into the Recycle Bin stays in the list, and the core's reason is shown
  const kept = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Hallo</p>\r\n');
  await kept.page.locator('#files [data-path="seiten/tiere.html"]').click({ button: 'right' });
  await kept.page.click('#bDeleteFile');
  await kept.answer('#dlg button[value="delete"]');
  const refused = await kept.last('deletePage');
  await kept.deliver({ type: 'deletedPage', id: refused.id, message: 'Diese Datei kann nicht in den Papierkorb …' });
  assert.equal(await kept.page.textContent('#dlgTitle'), 'Die Datei konnte nicht gelöscht werden');
  assert.equal(await kept.page.textContent('#dlgBody'), 'Diese Datei kann nicht in den Papierkorb …');
  assert.equal(await kept.page.locator('#files [data-path="seiten/tiere.html"]').count(), 1);
  assert.deepEqual(kept.errors, []);
  assert.deepEqual(ui.errors, []);
});

test('the file menu moves with the arrow keys, Home and End as well as Tab', async () => {
  const ui = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Hallo</p>\r\n');
  const row = ui.page.locator('#files [data-path="index.html"]');
  await row.focus();
  await ui.page.keyboard.press('Shift+F10');
  const focused = () => ui.page.evaluate(() => document.activeElement.id);
  assert.equal(await focused(), 'bRevealFile');
  await ui.page.keyboard.press('ArrowDown');
  assert.equal(await focused(), 'bDeleteFile');
  await ui.page.keyboard.press('ArrowDown');
  assert.equal(await focused(), 'bRevealFile', 'round again');
  await ui.page.keyboard.press('ArrowUp');
  assert.equal(await focused(), 'bDeleteFile');
  await ui.page.keyboard.press('Home');
  assert.equal(await focused(), 'bRevealFile');
  await ui.page.keyboard.press('End');
  assert.equal(await focused(), 'bDeleteFile');
  assert.equal(await ui.page.isVisible('#fileMenu'), true, 'the keys keep the menu open');
  assert.equal(await ui.page.evaluate(() => document.getElementById('files').scrollTop), 0, 'the list does not scroll');
  await ui.page.keyboard.press('Escape');
  assert.equal(await ui.page.isVisible('#fileMenu'), false);
  assert.deepEqual(ui.errors, []);
});

test('the printout has page margin boxes of its own: the file name and the page number, nothing automatic', async () => {
  const ui = await openUi(browser);
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'seiten/tiere.html', name: 'tiere.html', data: b64(Buffer.from('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Hallo</p>\r\n')) });
  await ui.page.click('#bPrint');
  assert.equal(await ui.count('printCode'), 1);
  // the margin boxes as the browser read them: top left the file, bottom right the page; the browser leaves its
  // own header and footer out at an edge that has one of these
  // (the interface's own sheet and the constructed one of main.js, in the order the browser applies them)
  const boxes = () => ui.page.evaluate(() => {
    const out = {};
    for (const sheet of [...document.styleSheets, ...document.adoptedStyleSheets]) {
      for (const rule of sheet.cssRules) {
        if (!(rule instanceof CSSPageRule)) continue;
        for (const inner of rule.cssRules || []) out[inner.name] = inner.style.getPropertyValue('content');
      }
    }
    return out;
  });
  assert.equal((await boxes())['top-left'], '"seiten/tiere.html"');
  assert.match((await boxes())['bottom-right'], /^"Seite " counter\(page\) " von " counter\(pages\)$/);
  // a quotation mark or a backslash in the name cannot end the CSS string
  await ui.deliver({ ...PROJECT, files: [...PROJECT.files, { path: 'a\\"b}.html', kind: 'page' }] });
  await ui.page.locator('#files li', { hasText: 'b}.html' }).click();
  await ui.opened({ type: 'opened', seq: 2, path: 'a\\"b}.html', name: 'a\\"b}.html', data: b64(Buffer.from('<p>x</p>')) });
  await ui.page.waitForFunction(() => document.getElementById('docName').textContent.endsWith('b}.html'));
  await ui.page.click('#bPrint');
  assert.equal((await boxes())['top-left'], '"a\\\\\\"b}.html"');
  assert.deepEqual(ui.errors, []);
});

test('the page pane keeps its name "Deine Seite" whole when "Tabelle markieren" appears', async () => {
  for (const width of [1138, 1280]) {
    const ui = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<table border="1"><tr><td>a</td><td>b</td></tr></table>\r\n', width);
    await caret(ui, 'td', 0);
    await ui.page.waitForSelector('#bPickTable', { state: 'visible' });
    const head = await ui.page.$eval('#pvPane .paneHead h2', (h) => ({ text: h.textContent, cut: h.scrollWidth > h.clientWidth }));
    assert.deepEqual(head, { text: 'Deine Seite', cut: false }, width + ' CSS pixels');
    const inside = await ui.page.evaluate(() => {
      const pane = document.getElementById('pvPane').getBoundingClientRect(), b = document.getElementById('bPickTable').getBoundingClientRect();
      return b.left >= pane.left && b.right <= pane.right + 0.5;
    });
    assert.ok(inside, width + ': the button stays inside the pane');
    assert.deepEqual(ui.errors, []);
  }
});
