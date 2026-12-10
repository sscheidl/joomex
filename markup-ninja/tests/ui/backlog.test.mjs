// Release 1.0.3: findings B-1 and B-2 of docs/BACKLOG.md. MOCK of the C++ core as in ui.test.mjs. Both tests
// failed against the interface of 1.0.2 before the correction (negative control, see docs/STATUS.md).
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
const lf = (s) => s.replace(/\r\n/g, '\n');
