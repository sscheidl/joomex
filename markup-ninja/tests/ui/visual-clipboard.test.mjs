import assert from 'node:assert/strict';
import test from 'node:test';
import { b64, chromium, openUi, PROJECT } from './harness.mjs';

const LINK = `<a HREF = 'igel.html?x=1&amp;y=2#profil' title="Tier"><em>Zum Igel</em></a>`;
const IMG = `<img src="bilder/igel.jpg" alt="Igel" width="24" height="16">`;
const INDEX = `<!doctype html><title>Tiere</title><p>${LINK}</p><p id="at">Hier: </p><p>${IMG}</p>`;
const NESTED = '<!doctype html><title>Tiere</title><p id="at">Hier: </p>';
let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

async function openPage(source = INDEX) {
  const ui = await openUi(browser);
  await ui.page.route('https://projekt.example/**', (route) => route.fulfill({ contentType: 'image/svg+xml', body: '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="16"/>' }));
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(source)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  return ui;
}

async function clip(ui, type, foreign = false) {
  return ui.page.evaluate(({ type, foreign }) => {
    const frame = document.getElementById('visualFrame');
    const win = frame.contentWindow;
    if (type !== 'paste' || foreign) window.clipForTest = new win.DataTransfer();
    if (foreign) {
      window.clipForTest.setData('text/html', '<a href="ignored.html">Extern</a>');
      window.clipForTest.setData('text/plain', 'Extern <Igel>');
    }
    win.document.dispatchEvent(new win.ClipboardEvent(type, { clipboardData: window.clipForTest, bubbles: true, cancelable: true }));
    return window.clipForTest.getData('text/plain');
  }, { type, foreign });
}

async function caret(ui, offset) {
  await ui.frame.locator('#at').evaluate((el, offset) => {
    const doc = el.ownerDocument;
    doc.defaultView.focus();
    doc.body.focus();
    doc.getSelection().collapse(el.firstChild, offset ?? el.firstChild.length);
  }, offset);
}

test('copying the visible label preserves the full link and adjusts its relative destination on another page', async () => {
  const ui = await openPage();
  await ui.frame.locator('a em').evaluate((el) => {
    const doc = el.ownerDocument;
    doc.defaultView.focus();
    doc.body.focus();
    doc.getSelection().setBaseAndExtent(el.firstChild, 0, el.firstChild, el.firstChild.length);
  });
  assert.equal(await clip(ui, 'copy'), 'Zum Igel');
  assert.equal(await ui.text(), INDEX);
  await ui.page.locator('#files li[data-path="seiten/tiere.html"]').click();
  await ui.opened({ type: 'opened', seq: 2, path: 'seiten/tiere.html', name: 'tiere.html', data: b64(Buffer.from(NESTED)) });
  await caret(ui);
  await clip(ui, 'paste');
  assert.equal(await ui.text(), NESTED.replace('Hier: ', 'Hier: ' + LINK.replace('igel.html', '../igel.html')));
  await ui.page.keyboard.press('Control+z');
  assert.equal(await ui.text(), NESTED);
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('a picture can be cut and pasted with its attributes, with separately undoable source changes', async () => {
  const ui = await openPage();
  await ui.frame.locator('img').click();
  assert.equal(await clip(ui, 'cut'), 'Igel');
  assert.equal(await ui.text(), INDEX.replace(IMG, ''));
  await caret(ui);
  await clip(ui, 'paste');
  assert.equal(await ui.text(), INDEX.replace(IMG, '').replace('Hier: ', 'Hier: ' + IMG));
  await ui.page.keyboard.press('Control+z');
  assert.equal(await ui.text(), INDEX.replace(IMG, ''));
  await ui.page.keyboard.press('Control+z');
  assert.equal(await ui.text(), INDEX);
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('copying an image into a nested page rewrites only the source path', async () => {
  const ui = await openPage();
  await ui.frame.locator('img').click();
  await clip(ui, 'copy');
  await ui.page.locator('#files li[data-path="seiten/tiere.html"]').click();
  await ui.opened({ type: 'opened', seq: 2, path: 'seiten/tiere.html', name: 'tiere.html', data: b64(Buffer.from(NESTED)) });
  await caret(ui);
  await clip(ui, 'paste');
  assert.equal(await ui.text(), NESTED.replace('Hier: ', 'Hier: ' + IMG.replace('bilder/', '../bilder/')));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('a misplaced picture can be cut from the head and pasted into the body in the page view', async () => {
  const source = `<!doctype html><head>${IMG}</head><body><p id="at">Hier: </p></body>`;
  const ui = await openPage(source);
  await ui.frame.locator('img').click();
  await ui.page.keyboard.press('Control+x');
  assert.equal(await ui.text(), source.replace(IMG, ''));
  await caret(ui);
  await ui.page.keyboard.press('Control+v');
  assert.equal(await ui.text(), source.replace(IMG, '').replace('Hier: ', 'Hier: ' + IMG));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('pasting from an unrelated clipboard payload continues to insert plain text', async () => {
  const source = INDEX.replace('Hier: ', 'Hier: Rest');
  const ui = await openPage(source);
  await caret(ui, 'Hier: '.length);
  await clip(ui, 'paste', true);
  assert.equal(await ui.text(), source.replace('Hier: ', 'Hier: Extern &lt;Igel&gt;'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('browser cut and paste shortcuts transfer a link with its HTML', async () => {
  const ui = await openPage();
  await ui.frame.locator('a em').evaluate((el) => {
    const doc = el.ownerDocument;
    doc.defaultView.focus();
    doc.body.focus();
    doc.getSelection().setBaseAndExtent(el.firstChild, 0, el.firstChild, el.firstChild.length);
  });
  await ui.page.keyboard.press('Control+x');
  assert.equal(await ui.text(), INDEX.replace(LINK, ''));
  await caret(ui);
  await ui.page.keyboard.press('Control+v');
  assert.equal(await ui.text(), INDEX.replace(LINK, '').replace('Hier: ', 'Hier: ' + LINK));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});
