import assert from 'node:assert/strict';
import test from 'node:test';
import { b64, chromium, openUi, PROJECT } from './harness.mjs';

const SOURCE = '<!doctype html>\n<head><title>Tiere</title></head>\n<body><p>Igel</p></body>\n</html>';
const IMAGE = `<img SRC = 'bilder/igel.jpg' alt="Igel" width="24">`;
let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

async function openPage(source = SOURCE) {
  const ui = await openUi(browser);
  await ui.page.route('https://projekt.example/**', (route) => route.fulfill({ contentType: 'image/svg+xml', body: '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24"/>' }));
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(source)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  return ui;
}

test('the code editor accepts misplaced markup at the opening and preserves it when editing the body visually', async () => {
  const ui = await openPage();
  await ui.page.locator('#src').evaluate((src) => { src.focus(); src.setSelectionRange(0, 0); });
  await ui.page.keyboard.insertText(IMAGE);
  assert.equal(await ui.text(), IMAGE + SOURCE);
  await ui.frame.locator('img').waitFor();
  await ui.frame.locator('p').evaluate((p) => {
    const doc = p.ownerDocument;
    doc.defaultView.focus();
    doc.body.focus();
    doc.getSelection().collapse(p.firstChild, p.firstChild.length);
  });
  await ui.page.keyboard.type('!');
  assert.equal(await ui.text(), IMAGE + SOURCE.replace('Igel</p>', 'Igel!</p>'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('a picture in head can be replaced, deleted and restored from the page side', async () => {
  const source = SOURCE.replace('<head>', '<head>' + IMAGE);
  const ui = await openPage(source);
  const img = ui.frame.locator('img');
  await img.dblclick();
  assert.equal(await ui.count('pickPicture'), 1);
  await ui.pictureReply({ type: 'picture', src: 'bilder/fuchs.jpg' });
  await ui.deliver({ type: 'dialogDone' });
  assert.equal(await ui.text(), source.replace('bilder/igel.jpg', 'bilder/fuchs.jpg'));
  await img.click();
  await ui.page.keyboard.press('Delete');
  assert.equal(await ui.text(), SOURCE);
  await ui.page.keyboard.press('Control+z');
  assert.equal(await ui.text(), source.replace('bilder/igel.jpg', 'bilder/fuchs.jpg'));
  await ui.page.keyboard.press('Control+z');
  assert.equal(await ui.text(), source);
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('a misplaced link can be edited and unlinked with the source spelling and label intact', async () => {
  const anchor = `<a HREF = 'igel.html' class="tier"><strong>Zum Igel</strong></a>`;
  const source = SOURCE.replace('<head>', '<head>' + anchor);
  const ui = await openPage(source);
  const link = ui.frame.locator('a');
  await link.click();
  await ui.page.click('[data-edit="link"]');
  assert.equal(await ui.page.inputValue('#linkAddress'), 'igel.html');
  await ui.page.fill('#linkAddress', 'fuchs.html');
  await ui.answer('#dlg button[value="insert"]');
  assert.equal(await ui.text(), source.replace('igel.html', 'fuchs.html'));
  await link.click();
  await ui.page.click('[data-edit="unlink"]');
  assert.equal(await ui.text(), source.replace(anchor, '<strong>Zum Igel</strong>'));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('an image can still be removed when the body has no safe editable range', async () => {
  const source = '<!doctype html><head>' + IMAGE + '</head><body><p>Igel';
  const ui = await openPage(source);
  await ui.frame.locator('img').click();
  await ui.page.keyboard.press('Delete');
  assert.equal(await ui.text(), source.replace(IMAGE, ''));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});

test('identical images in head and body map to different source tags', async () => {
  const normal = SOURCE.replace('Igel</p>', IMAGE + 'Igel</p>');
  const source = normal.replace('<head>', '<head>' + IMAGE);
  const ui = await openPage(source);
  await ui.frame.locator('img').first().click();
  await ui.page.keyboard.press('Delete');
  assert.equal(await ui.text(), normal);
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});
