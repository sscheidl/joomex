import assert from 'node:assert/strict';
import test from 'node:test';
import { b64, chromium, openUi, PROJECT } from './harness.mjs';

const HTML = '<html lang="de"><head><title>Tiere</title></head><body><p>Igel</p></body></html>';
const SOURCE = '<!doctype html>\n' + HTML;
const IMAGE = '<img src="bilder/igel.jpg" alt="Igel">';
const STATUS = '#status';
let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

async function openPage(source = SOURCE) {
  const ui = await openUi(browser);
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(source)) });
  return ui;
}

async function select(ui, start, end = start) {
  await ui.page.locator('#src').evaluate((src, [from, to]) => {
    src.focus();
    src.setSelectionRange(from, to);
  }, [start, end]);
}

test('content before the explicit document opening is refused without an edit or a history step', async () => {
  for (const [source, places] of [[SOURCE, [0, SOURCE.indexOf('<html')]], [HTML, [0]], ['<!doctype html>\n<title>Tiere</title><p>Igel</p>', [0]]]) {
    const ui = await openPage(source);
    for (const at of places) {
      await select(ui, at);
      await ui.page.keyboard.type('X');
      await ui.page.keyboard.insertText(IMAGE);
      assert.equal(await ui.text(), source);
      assert.equal(await ui.page.locator('#src').evaluate((src) => src.selectionStart), at);
      assert.equal(await ui.page.locator('#bUndo').isDisabled(), true);
      assert.match(await ui.page.textContent(STATUS), /<body>/);
    }
    await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('a pasted tag before the opening is rolled back, while a comment and a full document paste go through', async () => {
  const ui = await openPage();
  // Apply the textarea change and its input event, as the browser does when clipboard data is unavailable to beforeinput.
  const paste = (value) => ui.page.locator('#src').evaluate((src, data) => {
    src.dispatchEvent(new InputEvent('beforeinput', { bubbles: true, cancelable: true, inputType: 'insertFromPaste' }));
    src.setRangeText(data, src.selectionStart, src.selectionEnd, 'end');
    src.dispatchEvent(new InputEvent('input', { bubbles: true, inputType: 'insertFromPaste' }));
  }, value);
  await select(ui, 0);
  await paste(IMAGE);
  assert.equal(await ui.text(), SOURCE);
  await paste('<!-- unerledigt');
  assert.equal(await ui.text(), SOURCE, 'a draft comment cannot swallow the document');
  const leading = '<!-- Ein Kommentar mit <html> im Text -->\n\t\n';
  await paste(leading);
  assert.equal(await ui.text(), leading + SOURCE);
  await select(ui, 0, (await ui.text()).length);
  const replacement = SOURCE.replace('Igel', 'Fuchs');
  await paste(replacement);
  assert.equal(await ui.text(), replacement);
  await ui.page.close();
});

test('already misplaced content can be removed and reinserted into the body', async () => {
  const ui = await openPage(IMAGE + '\n' + SOURCE);
  await ui.page.waitForSelector('#visualFrame', { state: 'hidden' });
  await select(ui, 0, IMAGE.length + 1);
  await ui.page.keyboard.press('Delete');
  assert.equal(await ui.text(), SOURCE);
  await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
  const at = SOURCE.indexOf('<body>') + '<body>'.length;
  await select(ui, at);
  await ui.page.keyboard.insertText(IMAGE);
  assert.equal(await ui.text(), SOURCE.slice(0, at) + IMAGE + SOURCE.slice(at));
  await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
  await ui.page.close();
});

test('Bild einfügen waits for a position beyond the document opening and still inserts into the code', async () => {
  const ui = await openPage();
  for (const at of [0, SOURCE.indexOf('<html')]) {
    await select(ui, at);
    await ui.page.click('#bPicture');
    assert.equal(await ui.count('pickPicture'), 0);
    assert.match(await ui.page.textContent(STATUS), /Cursor in den <body>/);
    assert.equal(await ui.text(), SOURCE);
  }
  await select(ui, 0, SOURCE.length);
  await ui.page.click('#bPicture');
  assert.equal(await ui.count('pickPicture'), 0, 'a picture cannot replace the opening along with the rest of the document');
  const at = SOURCE.indexOf('</p>');
  await select(ui, at);
  await ui.page.click('#bPicture');
  assert.equal(await ui.count('pickPicture'), 1);
  await ui.pictureReply({ type: 'picture', src: 'bilder/igel.jpg' });
  await ui.deliver({ type: 'dialogDone' });
  assert.equal(await ui.text(), SOURCE.slice(0, at) + '<img src="bilder/igel.jpg" alt="">' + SOURCE.slice(at));
  assert.deepEqual(ui.errors, []);
  await ui.page.close();
});
