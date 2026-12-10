// Release 1.0.3: findings B-1, B-2, B-4 and B-5 of docs/BACKLOG.md. MOCK of the C++ core as in ui.test.mjs. All
// tests failed against the interface of 1.0.2 before the correction (negative control, see docs/STATUS.md).
import test from 'node:test';
import assert from 'node:assert/strict';
import { chromium, openUi, b64, PROJECT } from './harness.mjs';

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

async function openPage(source) {
  const ui = await openUi(browser);
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(source)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
  await ui.frame.locator('body').waitFor();
  return ui;
}
// The caret at offset `at` of the first text of the `n`th element matching `selector`.
async function caret(ui, selector, at, n = 0) {
  await ui.frame.locator(selector).nth(n).evaluate((el, a) => {
    el.ownerDocument.defaultView.focus();
    el.ownerDocument.body.focus();
    el.ownerDocument.getSelection().setBaseAndExtent(el.firstChild, a, el.firstChild, a);
  }, at);
}
// The caret at the end of the visible text of the `n`th list item (in an empty item: at its start).
async function caretAtItemEnd(ui, n) {
  await ui.frame.locator('li').nth(n).evaluate((el) => {
    el.ownerDocument.defaultView.focus();
    el.ownerDocument.body.focus();
    const t = el.firstChild, sel = el.ownerDocument.getSelection();
    if (!t) { sel.setBaseAndExtent(el, 0, el, 0); return; }
    const at = t.data.replace(/[ \t\n\f\r]+$/, '').length;
    sel.setBaseAndExtent(t, at, t, at);
  });
}
const HEAD = '<!DOCTYPE html>\r\n<title>T</title>\r\n';
// Opens HEAD + body, presses Enter `enters` times at the end of item `n`, types "Neu"; returns the code (LF) and
// the code after one undo step.
async function leaveList(body, n, enters = 2) {
  const ui = await openPage(HEAD + body);
  await caretAtItemEnd(ui, n);
  for (let i = 0; i < enters; i++) await ui.page.keyboard.press('Enter');
  await ui.page.keyboard.type('Neu');
  const code = (await ui.text()).slice(lf(HEAD).length);
  const nested = await ui.frame.locator('ul > ul, ul > ol, ol > ul, ol > ol').count();
  await ui.page.keyboard.press('Control+z');
  const undone = (await ui.text()).slice(lf(HEAD).length);
  assert.deepEqual(ui.errors, []);
  return { code, nested, undone };
}
const lf = (s) => s.replace(/\r\n/g, '\n');
const unsaved = async (ui) => (await ui.last('unsaved')).value;

test('B-1: a typed title counts as unsaved for logoff until it is taken in or put back', async () => {
  const ui = await openPage('<!DOCTYPE html>\r\n<title>Alt</title>\r\n<p>Hallo</p>\r\n');
  assert.equal(await unsaved(ui), false, 'the page as it is on disk');
  await ui.page.click('#pageTitle');
  await ui.page.keyboard.type('x');
  assert.equal(await unsaved(ui), true, 'a title typed, not yet confirmed');
  await ui.page.keyboard.press('Escape');
  assert.equal(await unsaved(ui), false, 'Escape puts the old title back');
  assert.equal(await ui.page.inputValue('#pageTitle'), 'Alt');
  await ui.page.click('#pageTitle');
  await ui.page.keyboard.press('End');
  await ui.page.keyboard.type(' Neu');
  assert.equal(await unsaved(ui), true);
  await ui.page.keyboard.press('Enter');
  assert.match(await ui.text(), /<title>Alt Neu<\/title>/, 'Enter takes the title into the code');
  assert.equal(await unsaved(ui), true, 'now the code is unsaved');
  await ui.page.keyboard.press('Control+s');
  await ui.reply({ type: 'saved', path: 'index.html' });
  assert.equal(await unsaved(ui), false, 'saved');
  assert.deepEqual(ui.errors, []);
});

test('B-2: leaving a list with Enter twice leaves no line of spaces in the list', async () => {
  const cases = [
    // [source, item with the caret at its end, code afterwards]
    ['<ul>\r\n  <li>Eins</li>\r\n  <li>Zwei</li>\r\n</ul>\r\n<p>Ende</p>\r\n', 1, '<ul>\n  <li>Eins</li>\n  <li>Zwei</li>\n</ul>\n<p>Neu</p>\n<p>Ende</p>\n'],
    ['<ol>\r\n  <li>Eins</li>\r\n  <li>Zwei</li>\r\n</ol>\r\n', 1, '<ol>\n  <li>Eins</li>\n  <li>Zwei</li>\n</ol>\n<p>Neu</p>\n'],
    // a blank line the pupil wrote in the list stays
    ['<ul>\r\n  <li>Eins</li>\r\n\r\n  <li>Zwei</li>\r\n</ul>\r\n', 1, '<ul>\n  <li>Eins</li>\n\n  <li>Zwei</li>\n</ul>\n<p>Neu</p>\n'],
  ];
  for (const [body, n, expected] of cases) {
    const head = '<!DOCTYPE html>\r\n<title>T</title>\r\n';
    const ui = await openPage(head + body);
    const length = (await ui.frame.locator('li').nth(n).textContent()).length;
    await caret(ui, 'li', length, n);
    await ui.page.keyboard.press('Enter');
    await ui.page.keyboard.press('Enter');
    await ui.page.keyboard.type('Neu');
    assert.equal(await ui.text(), lf(head) + expected);
    await ui.page.keyboard.press('Control+z');
    assert.doesNotMatch(await ui.text(), /\n[ \t]+\n/, 'undo gives no line of spaces either');
    assert.deepEqual(ui.errors, []);
  }
});

test('B-4: Enter twice in a middle item splits the list without an indented closing tag', async () => {
  const cases = [
    ['<ul>\r\n  <li>Eins</li>\r\n  <li>Zwei</li>\r\n</ul>\r\n<p>Ende</p>\r\n', 0,
      '<ul>\n  <li>Eins</li>\n</ul>\n<p>Neu</p>\n<ul>\n  <li>Zwei</li>\n</ul>\n<p>Ende</p>\n'],
    ['<ol>\r\n  <li>Eins</li>\r\n  <li>Zwei</li>\r\n  <li>Drei</li>\r\n</ol>\r\n', 1,
      '<ol>\n  <li>Eins</li>\n  <li>Zwei</li>\n</ol>\n<p>Neu</p>\n<ol>\n  <li>Drei</li>\n</ol>\n'],
  ];
  for (const [body, n, expected] of cases) {
    const { code, undone } = await leaveList(body, n);
    assert.equal(code, expected);
    assert.equal(undone, lf(body), 'one undo step gives the code back');
  }
});

test('B-5: Enter twice in an inner list makes an item of the outer list, never a list directly in a list', async () => {
  const cases = [
    // the last inner item, written compactly and written with indentation, with an outer item behind it
    ['<ol>\r\n  <li>Eins</li>\r\n  <li>Drei<ul>\r\n    <li>Tief</li>\r\n  </ul></li>\r\n</ol>\r\n', 2, 2,
      '<ol>\n  <li>Eins</li>\n  <li>Drei<ul>\n    <li>Tief</li>\n  </ul></li>\n  <li>Neu</li>\n</ol>\n'],
    ['<ol>\r\n  <li>Drei\r\n    <ul>\r\n      <li>Tief</li>\r\n    </ul>\r\n  </li>\r\n  <li>Vier</li>\r\n</ol>\r\n', 1, 2,
      '<ol>\n  <li>Drei\n    <ul>\n      <li>Tief</li>\n    </ul>\n  </li>\n  <li>Neu</li>\n  <li>Vier</li>\n</ol>\n'],
    // a middle inner item: the items behind it stay inner items, now of the new item
    ['<ol>\r\n  <li>Drei<ul>\r\n    <li>A</li>\r\n    <li>B</li>\r\n  </ul></li>\r\n</ol>\r\n', 1, 2,
      '<ol>\n  <li>Drei<ul>\n    <li>A</li>\n  </ul></li>\n  <li>Neu\n    <ul><li>B</li></ul>\n  </li>\n</ol>\n'],
    // the only inner item, already empty: the inner list goes
    ['<ol>\r\n  <li>Drei\r\n    <ul>\r\n      <li></li>\r\n    </ul>\r\n  </li>\r\n</ol>\r\n', 1, 1,
      '<ol>\n  <li>Drei\n  </li>\n  <li>Neu</li>\n</ol>\n'],
  ];
  for (const [body, n, enters, expected] of cases) {
    const { code, nested, undone } = await leaveList(body, n, enters);
    assert.equal(code, expected);
    assert.equal(nested, 0, 'no list directly inside a list in the page');
    assert.equal(undone, lf(body), 'one undo step gives the code back');
  }
});
