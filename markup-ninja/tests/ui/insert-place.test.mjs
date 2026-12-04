// Issue #52: assisted insertions (pictures, new links, tables, line breaks, pictures and links from the editor's
// clipboard) never put markup outside the <body> of the code. A valid place in the body is used; without one the
// markup goes right before </body>; without an unambiguous body nothing changes and the pupil reads a hint.
// Markup typed by hand in the wrong place stays allowed (see document-opening.test.mjs, #42).
// Unit tests of ui/js/insertplace.js in Node, and browser tests with the MOCK of the C++ core (harness.mjs).
import test from 'node:test';
import assert from 'node:assert/strict';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { stageUi, ROOT } from '../../tools/stage-ui.mjs';
import { b64, chromium, openUi, PROJECT } from './harness.mjs';

const stage = stageUi(path.join(ROOT, 'tests', '.stage', 'unit'));
const { bodyBounds, validPlace, bodyEndInsert, placeFor, tableMarkup, linkTag, NO_BODY, AT_BODY_END } = await import(pathToFileURL(path.join(stage, 'js', 'insertplace.js')).href);

// ---------------------------------------------------------------- unit tests

test('#52 unit: an unambiguous body is one <body> and one </body>, or neither (implied body)', () => {
  const src = '<!doctype html>\n<html>\n<head><title>T</title></head>\n<body>\n  <p>A</p>\n</body>\n</html>\n';
  const b = bodyBounds(src);
  assert.equal(src.slice(b.start, b.closeStart), '\n  <p>A</p>\n');
  assert.equal(b.implied, false);
  // tags inside comments and scripts do not count
  const commented = src.replace('<p>A</p>', '<!-- <body> --><script>"</body>"</script><p>A</p>');
  assert.equal(commented.slice(bodyBounds(commented).start, bodyBounds(commented).closeStart).includes('<p>A</p>'), true);
  // an implied body: from the first node after the head's content to the end
  const implied = '<!doctype html><title>T</title><p id="at">Hier</p>';
  const ib = bodyBounds(implied);
  assert.equal(implied.slice(ib.start, ib.closeStart), '<p id="at">Hier</p>');
  assert.equal(ib.implied, true);
  // ambiguous
  for (const bad of [
    src.replace('</body>', ''),                     // <body> without </body>
    src.replace('<body>', ''),                      // </body> without <body>
    src.replace('<p>A</p>', '<body><p>A</p>'),      // two <body>
    src.replace('<p>A</p>', '</body><p>A</p>'),     // two </body>
    '<html></body><body></html>',                   // </body> first
  ]) assert.equal(bodyBounds(bad), null, bad);
});

test('#52 unit: a valid place lies in the body content, not in a tag, a comment, a script or a character reference', () => {
  const src = '<!doctype html>\n<html>\n<head><title>T</title></head>\n<body>\n  <p class="x">A &amp; B</p><script>x</script><style></style><!-- c -->\n</body>\n</html>\n';
  const b = bodyBounds(src);
  const at = (s, d = 0) => src.indexOf(s) + d;
  assert.equal(validPlace(src, b, 0), false, 'offset 0, in front of the doctype');
  assert.equal(validPlace(src, b, at('<title>')), false, 'in the head');
  assert.equal(validPlace(src, b, at('</html>')), false, 'behind </body>');
  assert.equal(validPlace(src, b, b.start), true, 'right behind <body>');
  assert.equal(validPlace(src, b, b.closeStart), true, 'right in front of </body>');
  assert.equal(validPlace(src, b, at('A &amp;')), true, 'in front of text');
  assert.equal(validPlace(src, b, at('class')), false, 'inside a start tag');
  assert.equal(validPlace(src, b, at('&amp;', 2)), false, 'inside a character reference');
  assert.equal(validPlace(src, b, at('&amp;', 5)), true, 'behind a character reference');
  assert.equal(validPlace(src, b, at('x</script>')), false, 'in a script');
  assert.equal(validPlace(src, b, at('</style>')), false, 'in an empty style');
  assert.equal(validPlace(src, b, at(' c '), 1), false, 'in a comment');
  assert.equal(validPlace(src, b, at('A &'), at('</p>')), true, 'a selection in the body');
  assert.equal(validPlace(src, b, at('<title>'), at('</p>')), false, 'a selection reaching into the head');
});

test('#52 unit: the end of the body keeps the indentation and the line of </body>', () => {
  const ins = (src, markup) => { const r = bodyEndInsert(src, bodyBounds(src), markup); return src.slice(0, r.at) + r.text + src.slice(r.at); };
  assert.equal(ins('<body>\n  <h1>T</h1>\n  <p>A</p>\n</body>', '<br>'), '<body>\n  <h1>T</h1>\n  <p>A</p>\n  <br>\n</body>');
  assert.equal(ins('<body>\n</body>', '<br>'), '<body>\n  <br>\n</body>', 'empty body: one step deeper than </body>');
  assert.equal(ins('  <body>\n  </body>', '<br>'), '  <body>\n    <br>\n  </body>');
  assert.equal(ins('<body>\n\t<p>A</p>\n</body>', '<br>'), '<body>\n\t<p>A</p>\n\t<br>\n</body>', 'tabs');
  assert.equal(ins('<body></body>', '<br>'), '<body><br></body>', 'body on one line');
  assert.equal(ins('<body>\n<p>A</p></body>', '<br>'), '<body>\n<p>A</p><br></body>', '</body> behind content');
  assert.equal(ins('<p>A</p>\n', '<br>'), '<p>A</p>\n<br>\n', 'implied body: at the end of the text');
  assert.equal(ins('<html><title>T</title><p>A</p></html>', '<br>'), '<html><title>T</title><p>A</p><br></html>', 'implied body: before </html>');
  // a table: every line indented, the caret index maps into its first cell
  const table = tableMarkup(2, 2, true, true);
  const src = '<body>\n  <p>A</p>\n</body>';
  const r = bodyEndInsert(src, bodyBounds(src), table.markup);
  assert.equal(r.text, '  <table border="1">\n    <tr>\n      <th></th>\n      <th></th>\n    </tr>\n    <tr>\n      <td></td>\n      <td></td>\n    </tr>\n  </table>\n');
  assert.equal(r.text.slice(r.map(table.caret)).startsWith('</th>'), true);
  assert.equal(r.text.slice(0, r.map(table.caret)).endsWith('<th>'), true);
});

test('#52 unit: placeFor uses a valid place, else the end of the body, else nothing', () => {
  const src = '<!doctype html>\n<html><head><title>T</title></head>\n<body>\n  <p>A</p>\n</body>\n</html>';
  const caret = src.indexOf('A</p>') + 1;
  assert.deepEqual((({ at, end, text, fallback }) => ({ at, end, text, fallback }))(placeFor(src, [caret, caret], '<br>')), { at: caret, end: caret, text: '<br>', fallback: false });
  const end = placeFor(src, [0, 0], '<br>');
  assert.equal(end.fallback, true);
  assert.equal(src.slice(0, end.at) + end.text + src.slice(end.end), src.replace('</body>', '  <br>\n</body>'));
  assert.equal(placeFor(src, null, '<br>').fallback, true);
  assert.equal(placeFor(src.replace('</body>', ''), [caret, caret], '<br>'), null);
  assert.equal(linkTag('a.html?x=1&y="2"', true), '<a href="a.html?x=1&amp;y=&quot;2&quot;" target="_blank">a.html?x=1&amp;y="2"</a>');
  assert.equal(typeof NO_BODY, 'string');
  assert.equal(typeof AT_BODY_END, 'string');
});

// ---------------------------------------------------------------- browser tests

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

const DOC = '<!DOCTYPE html>\r\n<html lang="de">\r\n<head>\r\n  <meta charset="utf-8">\r\n  <title>Tiere</title>\r\n</head>\r\n<body>\r\n  <h1>Tiere</h1>\r\n  <p>Hier steht dein Text.</p>\r\n</body>\r\n</html>\r\n';
const LF = DOC.replace(/\r\n/g, '\n');
const EMPTY = LF.replace('  <h1>Tiere</h1>\n  <p>Hier steht dein Text.</p>\n', '');
const IMG = '<img src="bilder/katze.png" alt="">';
const atEnd = (src, line) => src.replace('</body>', line + '\n</body>');

async function openPage(source = DOC, shown = true) {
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
const editable = (ui) => ui.page.textContent('#visualHint');
// The source never holds markup in front of the doctype or behind </body> except what it held before.
function onlyInBody(text, before) {
  assert.equal(text.slice(0, text.indexOf('<body>')), before.slice(0, before.indexOf('<body>')), 'nothing new in front of <body>');
  assert.equal(text.slice(text.indexOf('</body>')), before.slice(before.indexOf('</body>')), 'nothing new behind </body>');
}
async function typeInPage(ui, selector, text) {
  await ui.frame.locator(selector).first().evaluate((el) => {
    const doc = el.ownerDocument;
    doc.defaultView.focus();
    doc.body.focus();
    const t = el.lastChild;
    doc.getSelection().collapse(t, t.nodeType === 3 ? t.length : t.childNodes.length);
  });
  await ui.page.keyboard.type(text);
}
async function clip(ui, type) {
  return ui.page.evaluate((type) => {
    const win = document.getElementById('visualFrame').contentWindow;
    if (type !== 'paste') window.clipForTest = new win.DataTransfer();
    win.document.dispatchEvent(new win.ClipboardEvent(type, { clipboardData: window.clipForTest, bubbles: true, cancelable: true }));
  }, type);
}
// The page was the last place written in, but no place is chosen in it any more (focusing an editable body again
// would let the browser put a caret at its start, which is a valid place).
const noSelection = (ui) => ui.frame.locator('body').evaluate((b) => { b.ownerDocument.defaultView.focus(); b.focus(); b.blur(); b.ownerDocument.getSelection().removeAllRanges(); });

test('#52: "Bild einfügen" without a chosen place puts the picture before </body>, also in an empty body; one undo step; visual editing goes on', async () => {
  for (const source of [DOC, EMPTY]) {
    const ui = await openPage(source);
    const before = await ui.text();
    await ui.page.click('#bPicture');                       // nothing clicked, nothing marked: the code's caret is at 0
    await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
    const text = await ui.text();
    assert.equal(text, atEnd(before, '  ' + IMG));
    assert.equal(text.split('<img').length, 2, 'exactly one picture');
    onlyInBody(text, before);
    assert.match(await status(ui), /m Ende deiner Seite/i);
    await ui.frame.locator('img').waitFor();
    assert.equal(await ui.frame.locator('img').count(), 1);
    await ui.page.waitForFunction(() => document.getElementById('visualHint').textContent === 'Hier kannst du schreiben.');
    assert.equal(await editable(ui), 'Hier kannst du schreiben.', 'the page can still be edited');
    await ui.page.keyboard.press('Control+z');
    assert.equal(await ui.text(), before, 'one undo step');
    await ui.page.keyboard.press('Control+y');
    assert.equal(await ui.text(), text);
    if (source === DOC) {
      await typeInPage(ui, 'p', '!');
      assert.equal(await ui.text(), text.replace('Text.</p>', 'Text.!</p>'), 'typing in the page after the insertion');
      // the line breaks of the file: the new line gets CRLF like its neighbours
      await ui.page.keyboard.press('Control+s');
      assert.equal((await ui.last('save')).text, DOC.replace('</body>', '  ' + IMG + '\r\n</body>').replace('Text.</p>', 'Text.!</p>'));
    }
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('#52: the code\'s caret is used inside the body; in the head, in a tag or in front of <html> the end of the body is used', async () => {
  const cases = [
    [LF.indexOf('Hier'), LF.replace('Hier', IMG + 'Hier')],       // valid caret in the body
    [LF.indexOf('</h1>'), LF.replace('Tiere</h1>', 'Tiere' + IMG + '</h1>')],
    [LF.indexOf('<title>') + 3, atEnd(LF, '  ' + IMG)],          // inside a tag of the head
    [LF.indexOf('<meta'), atEnd(LF, '  ' + IMG)],                // in the head
    [LF.indexOf('lang'), atEnd(LF, '  ' + IMG)],                 // inside <html …>
    [LF.indexOf('</html>'), atEnd(LF, '  ' + IMG)],              // behind </body>
  ];
  for (const [offset, expected] of cases) {
    const ui = await openPage();
    await ui.page.locator('#src').evaluate((src, o) => { src.focus(); src.setSelectionRange(o, o); }, offset);
    await ui.page.click('#bPicture');
    await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
    assert.equal(await ui.text(), expected, 'caret at ' + offset);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('#52: without an unambiguous body nothing is inserted and the pupil reads a short hint', async () => {
  for (const source of [LF.replace('</body>\n', ''), LF.replace('<h1>', '<body><h1>')]) {
    const ui = await openPage(source, false);
    await ui.page.waitForTimeout(300);
    await ui.page.click('#bPicture');
    assert.equal(await ui.count('pickPicture'), 0, 'no file dialog for a picture that cannot go anywhere');
    assert.equal(await ui.text(), source);
    assert.match(await status(ui), /Nichts eingefügt/);
    assert.equal(await ui.page.locator('#status.warn').count(), 1);
    // the toolbar of the page without a chosen place: nothing changes either
    if (await editable(ui) === 'Hier kannst du schreiben.') {
      await ui.page.click('[data-edit="br"]');
      assert.equal(await ui.text(), source);
      assert.match(await status(ui), /Nichts eingefügt/);
    }
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('#52: link, table, line break and picture from the page\'s toolbar without a chosen place go before </body>', async () => {
  const table = '  <table border="1">\n' + '    <tr>\n      <td></td>\n      <td></td>\n    </tr>\n'.repeat(3) + '  </table>';
  const commands = [
    ['link', '  <a href="igel.html">igel.html</a>', async (ui) => {
      await ui.page.waitForSelector('#dlg[open]');
      await ui.page.fill('#dlg input[type="text"]', 'igel.html');
      await ui.answer('#dlg button[value="insert"]');
    }],
    ['br', '  <br>', async () => {}],
    ['table', table, async (ui) => { await ui.page.waitForSelector('#dlg[open]'); await ui.answer('#dlg button[value="insert"]'); }],
  ];
  for (const [command, line, answer] of commands) {
    const ui = await openPage();                       // nothing clicked in the page
    await ui.page.click(`[data-edit="${command}"]`);
    await answer(ui);
    const text = await ui.text();
    assert.equal(text, atEnd(LF, line), command);
    onlyInBody(text, LF);
    assert.match(await status(ui), /m Ende deiner Seite/i);
    await ui.page.click('#bUndo');
    assert.equal(await ui.text(), LF, command + ': one undo step');
    await ui.page.click('#bRedo');
    assert.equal(await ui.text(), text, command + ': redo');
    if (command === 'table') assert.equal(await ui.frame.locator('td').count(), 6);
    assert.equal(await editable(ui), 'Hier kannst du schreiben.');
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
  // "Bild einfügen" in the header with the page as the last place written in, but no place chosen in it
  const ui = await openPage();
  await noSelection(ui);
  await ui.page.click('#bPicture');
  await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
  assert.equal(await ui.text(), atEnd(LF, '  ' + IMG));
  await ui.frame.locator('img').waitFor();
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('#52: a chosen place in the page is still used; a place that is gone when the dialog closes inserts nothing', async () => {
  const ui = await openPage();
  await ui.frame.locator('p').evaluate((p) => { const d = p.ownerDocument; d.defaultView.focus(); d.body.focus(); d.getSelection().collapse(p.firstChild, 4); });
  await ui.page.click('[data-edit="br"]');
  assert.equal(await ui.text(), LF.replace('Hier steht', 'Hier<br>steht'), 'the caret in the page (the space at a break goes, as with Shift+Enter)');
  await ui.page.keyboard.press('Control+z');
  // no place: the end of the body is taken when the dialog opens; the code changes meanwhile: nothing is inserted
  await noSelection(ui);
  await ui.page.click('#bPicture');
  assert.equal(await ui.count('pickPicture'), 1);
  await ui.page.locator('#src').evaluate((src) => { src.focus(); src.setSelectionRange(src.value.indexOf('Hier'), src.value.indexOf('Hier')); });
  await ui.page.keyboard.type('X');
  const typed = await ui.text();
  await ui.pictureReply({ type: 'picture', src: 'bilder/katze.png' });
  assert.equal(await ui.text(), typed, 'nothing replaced, nothing inserted');
  assert.match(await status(ui), /inzwischen geändert/);
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('#52: pasting a picture or link without a valid place goes before </body>; a misplaced picture stays editable and removable', async () => {
  const misplaced = '<img src="bilder/igel.jpg" alt="Igel">';
  const source = misplaced + LF.replace('<p>Hier steht dein Text.</p>', '<p><a href="igel.html">Zum Igel</a></p>');
  const ui = await openPage(source);
  // copy the link of the body
  await ui.frame.locator('a').evaluate((a) => { const d = a.ownerDocument; d.defaultView.focus(); d.body.focus(); d.getSelection().setBaseAndExtent(a.firstChild, 0, a.firstChild, a.firstChild.length); });
  await clip(ui, 'copy');
  // paste with no place in the page
  await noSelection(ui);
  await clip(ui, 'paste');
  const once = atEnd(source, '  <a href="igel.html">Zum Igel</a>');
  assert.equal(await ui.text(), once);
  assert.equal((await ui.text()).startsWith(misplaced + '<!DOCTYPE'), true, 'the misplaced picture is not moved');
  // paste over the chosen misplaced picture: it stays, the link goes to the end of the body
  await ui.frame.locator('img').click();
  await clip(ui, 'paste');
  assert.equal(await ui.text(), atEnd(once, '  <a href="igel.html">Zum Igel</a>'));
  await ui.page.keyboard.press('Control+z');
  assert.equal(await ui.text(), once, 'one undo step');
  // the misplaced picture can still be chosen and taken out in the page (beta.7, #42)
  await ui.frame.locator('img').click();
  await ui.page.keyboard.press('Delete');
  assert.equal(await ui.text(), once.slice(misplaced.length));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});
