// Browser tests of 1.0.0-beta.3: the interface side of Codex's review of beta.2 (2026-11-28, findings 3 and 4) and
// the owner's wish for the version at the top of "Hilfe". The native parts of beta.3 (the context menu, no reload of
// the interface, the Recycle Bin size and the file identity) are checked in the core tests and natively. Each test
// was run against beta.2 (acd3fdf) first and failed there (negative control, see docs/STATUS.md). MOCK of the C++
// core as in ui.test.mjs.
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
const body = async (ui) => (await ui.text()).split('\n').slice(2).join('\n');
// the caret into the `n`th paragraph: `at` child nodes from its start ('end': after its last child)
async function caretAt(ui, n, at) {
  await ui.frame.locator('p').nth(n).evaluate((p, i) => {
    const d = p.ownerDocument;
    d.defaultView.focus();
    d.body.focus();
    d.getSelection().collapse(p, i === 'end' ? p.childNodes.length : i);
  }, at);
}

test('Enter: a written <br> before the caret is content, a paragraph of spaces is empty (review of beta.2, finding 3)', async () => {
  // Enter right behind a <br> the code holds, with an empty paragraph before: a new paragraph is made
  const br = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p></p>\r\n<p><br>Text</p>\r\n');
  await caretAt(br, 1, 1);
  await br.page.keyboard.press('Enter');
  assert.notEqual(await body(br), '<p></p>\n<p><br>Text</p>\n', 'Enter behind the <br> works');
  assert.match(await body(br), /<p><br><\/p>\s*<p>Text<\/p>/);
  // a paragraph of spaces is shown with no height: no second one after it
  const spaces = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Text</p>\r\n<p> </p>\r\n');
  await caretAt(spaces, 0, 'end');
  await spaces.page.keyboard.press('Enter');
  assert.equal(await body(spaces), '<p>Text</p>\n<p> </p>\n', 'no further paragraph');
  assert.equal(await spaces.page.textContent('#status'), 'Hier ist schon ein leerer Absatz. Schreib zuerst etwas hinein.');
  // a no-break space is text, and spaces in a paragraph that keeps them are seen: Enter works there
  const nbsp = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Text</p>\r\n<p>&nbsp;</p>\r\n');
  await caretAt(nbsp, 0, 'end');
  await nbsp.page.keyboard.press('Enter');
  assert.notEqual(await body(nbsp), '<p>Text</p>\n<p>&nbsp;</p>\n');
  const pre = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>Text</p>\r\n<p style="white-space: pre-wrap">   </p>\r\n');
  await caretAt(pre, 0, 'end');
  await pre.page.keyboard.press('Enter');
  assert.notEqual(await body(pre), '<p>Text</p>\n<p style="white-space: pre-wrap">   </p>\n');
  for (const u of [br, spaces, nbsp, pre]) assert.deepEqual(u.errors, []);
});

test('the narrowest page pane: "Deine Seite" whole and "Tabelle markieren" inside the window (review of beta.2, finding 4)', async () => {
  const ui = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<table border="1"><tr><td>a</td></tr></table>\r\n', 1138);
  await ui.frame.locator('td').evaluate((td) => { const d = td.ownerDocument; d.defaultView.focus(); d.body.focus(); d.getSelection().collapse(td.firstChild, 0); });
  await ui.page.waitForSelector('#bPickTable', { state: 'visible' });
  // the divider dragged as far to the right as it goes
  const s = await ui.page.locator('#split').boundingBox();
  await ui.page.mouse.move(s.x + 2, s.y + 200);
  await ui.page.mouse.down();
  await ui.page.mouse.move(1137, s.y + 200, { steps: 8 });
  await ui.page.mouse.up();
  const m = await ui.page.evaluate(() => {
    const pane = document.getElementById('pvPane').getBoundingClientRect(), b = document.getElementById('bPickTable').getBoundingClientRect();
    const h = document.querySelector('#pvPane .paneHead h2');
    return { pane: Math.round(pane.width), right: b.right, inPane: b.left >= pane.left && b.right <= pane.right + 0.5, inWindow: b.right <= innerWidth, cut: h.scrollWidth > h.clientWidth, name: document.getElementById('bPickTable').getAttribute('aria-label') };
  });
  assert.ok(m.pane < 330, 'the pane is narrow: ' + m.pane);
  assert.ok(m.inPane && m.inWindow, 'the button stays inside: ' + JSON.stringify(m));
  assert.equal(m.cut, false, '"Deine Seite" whole');
  assert.equal(m.name, 'Tabelle markieren', 'the symbol keeps its name');
  // the code pane at its narrowest the same
  await ui.page.mouse.move(1137 - 3, s.y + 200);
  await ui.page.mouse.down();
  await ui.page.mouse.move(1, s.y + 200, { steps: 8 });
  await ui.page.mouse.up();
  const c = await ui.page.evaluate(() => {
    const pane = document.getElementById('srcPane').getBoundingClientRect();
    return [...document.querySelectorAll('#srcPane .paneHead button')].every((b) => { const r = b.getBoundingClientRect(); return r.left >= pane.left && r.right <= pane.right + 0.5; })
      && document.querySelector('#srcPane .paneHead h2').scrollWidth <= document.querySelector('#srcPane .paneHead h2').clientWidth;
  });
  assert.equal(c, true, 'code pane head inside, "HTML-Code" whole');
  assert.deepEqual(ui.errors, []);
});

test('"Hilfe" names the version right below the picture as well (owner, 2026-11-28)', async () => {
  const ui = await openPage('<!DOCTYPE html>\r\n<title>T</title>\r\n<p>x</p>\r\n');
  await ui.page.click('#bHelp');
  await ui.page.waitForSelector('dialog[open]');
  const next = await ui.page.$eval('#dlg img.helpHero', (img) => img.nextElementSibling && [img.nextElementSibling.className, img.nextElementSibling.textContent]);
  assert.deepEqual(next, ['helpVersion', 'Markup Ninja, Version 0.1.0-test']);
  assert.match(await ui.page.textContent('#dlgBody'), /Über dieses Programm.*Version 0\.1\.0-test/s, 'and still in "Über dieses Programm"');
  assert.deepEqual(ui.errors, []);
});
