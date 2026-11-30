// Browser tests of 1.0.0-beta.5: classroom feedback of 2026-11-30 about links (BUG-001 a link makes a paragraph,
// BUG-002 the label is too close to the focused field, BUG-003 an existing link cannot be changed, FEATURE-001
// "Ziel suchen …" chooses a link target in the project through the system file dialog). Each test was run against
// beta.4 (9eeca8c) first and failed there (negative control, see docs/STATUS.md). MOCK of the C++ core as in
// ui.test.mjs: the native file dialog, the project boundary and the relative address are the core's work and are
// checked in the core tests and natively, not here.
import test from 'node:test';
import assert from 'node:assert/strict';
import { chromium, openUi, b64, PROJECT } from './harness.mjs';

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

const HEAD = '<!DOCTYPE html>\r\n<html>\r\n<head>\r\n<title>IGEL</title>\r\n</head>\r\n';
const page = (body) => HEAD + body + '\r\n</html>\r\n';
const WIKI = 'https://de.wikipedia.org/wiki/Igel';

async function openPage(source, path = 'index.html', scale = 1) {
  const ui = await openUi(browser, scale);
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path, name: path.split('/').pop(), data: b64(Buffer.from(source)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
  await ui.frame.locator('body').waitFor();
  return ui;
}
// The text between <body> and </body> (line breaks as LF).
const bodyOf = async (ui) => /<body>([\s\S]*)<\/body>/.exec((await ui.text()).replace(/\r\n/g, '\n'))[1];

// Selects `word` in the page: the `n`th text node that contains it (in document order). `to` given: from the start
// of `word` to the end of `to` (which may lie in a later text node). `caret`: a collapsed caret at that place.
async function select(ui, word, { n = 0, to = null, caret = false, at = 0 } = {}) {
  await ui.frame.locator('body').evaluate((b, [w, k, end, collapsed, offset]) => {
    const d = b.ownerDocument;
    d.defaultView.focus();
    b.focus();
    const find = (text, skip, from) => {
      const walker = d.createTreeWalker(b, 4);
      let seen = 0;
      for (let t = walker.nextNode(); t; t = walker.nextNode()) {
        if (from && from.compareDocumentPosition(t) & 2) continue;  // only from `from` on
        const i = t.data.indexOf(text);
        if (i >= 0 && seen++ === skip) return [t, i];
      }
      throw new Error('not found: ' + text);
    };
    const [t, i] = find(w, k, null);
    if (collapsed) { d.getSelection().collapse(t, i + offset); return; }
    const [u, j] = end ? find(end, 0, t) : [t, i];
    d.getSelection().setBaseAndExtent(t, i, u, j + (end || w).length);
  }, [word, n, to, caret, at]);
}

const dialogOpen = (ui) => ui.page.waitForSelector('#dlg[open]');
const addressField = '#dlg input[type="text"]';
const box = (ui, i) => ui.page.locator('#dlg label.check').nth(i).locator('input');

// "Link einfügen" (or "Link bearbeiten") with the address `href`; `newTab`/`mail` tick the boxes.
async function link(ui, href, { newTab, mail } = {}) {
  await ui.page.click('[data-edit="link"]');
  await dialogOpen(ui);
  await ui.page.fill(addressField, href);
  if (newTab !== undefined) await box(ui, 0).setChecked(newTab);
  if (mail !== undefined) await box(ui, 1).setChecked(mail);
  await ui.answer('#dlg button[value="insert"]');
}

// ---------------------------------------------------------------- BUG-001

test('BUG-001: a link made from text directly in the body stays in that line, no paragraph', async () => {
  const ui = await openPage(page('<body>Hier findest du Informationen zum Igel:</body>'));
  await select(ui, 'Informationen zum Igel');
  await link(ui, WIKI);
  assert.equal(await bodyOf(ui), `Hier findest du <a href="${WIKI}">Informationen zum Igel</a>:`);
  // the beginning and the end of text in the body, and a caret without a selection
  const start = await openPage(page('<body>Igel sind Säugetiere.</body>'));
  await select(start, 'Igel');
  await link(start, 'igel.html');
  assert.equal(await bodyOf(start), '<a href="igel.html">Igel</a> sind Säugetiere.');
  const end = await openPage(page('<body>Mehr über den Igel</body>'));
  await select(end, 'Igel');
  await link(end, 'igel.html');
  assert.equal(await bodyOf(end), 'Mehr über den <a href="igel.html">Igel</a>');
  const caret = await openPage(page('<body>Siehe  hier.</body>'));
  await select(caret, '  hier', { caret: true, at: 1 });
  await link(caret, 'igel.html');
  assert.equal(await bodyOf(caret), 'Siehe <a href="igel.html">igel.html</a> hier.');
  // the body of the classroom page: text, then paragraphs on lines of their own
  const mixed = await openPage(page('<body>Hier findest du Informationen zum Igel:\r\n  <p><img src="bilder/igel.jpg" alt="Igel"></p>\r\n</body>'));
  await select(mixed, 'Informationen zum Igel');
  await link(mixed, WIKI);
  assert.equal(await bodyOf(mixed), `Hier findest du <a href="${WIKI}">Informationen zum Igel</a>:\n  <p><img src="bilder/igel.jpg" alt="Igel"></p>\n`);
  for (const u of [ui, start, end, caret, mixed]) assert.deepEqual(u.errors, []);
});

test('BUG-001: links in paragraphs, headings, list items, cells and formatted text keep the block as it is', async () => {
  const cases = [
    ['<p>Hier findest du Informationen zum Igel:</p>', 'Informationen zum Igel', {}, `<p>Hier findest du <a href="${WIKI}">Informationen zum Igel</a>:</p>`],
    ['<p>Igel, Fuchs und Hase.</p>', 'Fuchs', {}, `<p>Igel, <a href="${WIKI}">Fuchs</a> und Hase.</p>`],
    ['<h1>Der Igel</h1>', 'Igel', {}, `<h1>Der <a href="${WIKI}">Igel</a></h1>`],
    ['<ul>\r\n  <li>Igel und Fuchs</li>\r\n</ul>', 'Igel', {}, `<ul>\n  <li><a href="${WIKI}">Igel</a> und Fuchs</li>\n</ul>`],
    ['<table><tr><td>Der Igel.</td></tr></table>', 'Igel', {}, `<table><tr><td>Der <a href="${WIKI}">Igel</a>.</td></tr></table>`],
    ['<p>Der <strong>stachelige</strong> Igel</p>', 'stachelige', {}, `<p>Der <strong><a href="${WIKI}">stachelige</a></strong> Igel</p>`],
    ['<p>Der <strong>stachelige</strong> <em>kleine</em> Igel</p>', 'stachelige', { to: 'kleine' }, `<p>Der <a href="${WIKI}"><strong>stachelige</strong> <em>kleine</em></a> Igel</p>`],
    ['<body>Der <em>kleine</em> Igel!</body>', 'Igel', {}, `Der <em>kleine</em> <a href="${WIKI}">Igel</a>!`],
  ];
  for (const [source, word, options, want] of cases) {
    const ui = await openPage(page(source.startsWith('<body>') ? source : '<body>' + source + '</body>'));
    await select(ui, word, options);
    await link(ui, WIKI);
    assert.equal(await bodyOf(ui), want, source);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('BUG-001: a selection over two paragraphs is refused and changes nothing; undo takes a link back in one step', async () => {
  const source = page('<body>\r\n<p>Igel</p>\r\n<p>Fuchs</p>\r\n</body>');
  const ui = await openPage(source);
  await select(ui, 'Igel', { to: 'Fuchs' });
  await ui.page.click('[data-edit="link"]');
  // refused before any dialog
  await ui.page.waitForFunction(() => /Absatz/.test(document.getElementById('status').textContent));
  assert.equal(await ui.page.evaluate(() => document.getElementById('dlg').open), false);
  assert.equal(await ui.text(), source.replace(/\r\n/g, '\n'), 'the code field holds LF breaks; the file keeps its own');
  await ui.frame.locator('body').evaluate((body) => {
    const doc = body.ownerDocument;
    doc.defaultView.focus();
    body.focus();
    const range = doc.createRange();
    range.setStartBefore(body.firstElementChild);
    range.setEndAfter(body.lastElementChild);
    const selection = doc.getSelection();
    selection.removeAllRanges();
    selection.addRange(range);
  });
  await ui.page.click('[data-edit="link"]');
  assert.equal(await ui.page.locator('#dlg').evaluate((dialog) => dialog.open), false, 'the element-offset selection also fails before a dialog');
  assert.equal(await ui.text(), source.replace(/\r\n/g, '\n'));
  const text = await openPage(page('<body>Hier findest du Informationen zum Igel:</body>'));
  await select(text, 'Igel');
  await link(text, WIKI);
  await text.page.keyboard.press('Control+z');
  assert.equal(await bodyOf(text), 'Hier findest du Informationen zum Igel:');
  await text.page.keyboard.press('Control+y');
  assert.equal(await bodyOf(text), `Hier findest du Informationen zum <a href="${WIKI}">Igel</a>:`);
  // Enter in text directly in the body still makes paragraphs, and new text in an empty body is a paragraph
  const enter = await openPage(page('<body></body>'));
  await enter.frame.locator('body').click();
  await enter.page.keyboard.type('Neu');
  assert.equal(await bodyOf(enter), '\n  <p>Neu</p>\n', 'a paragraph on a line of its own, as before');
  for (const u of [ui, text, enter]) assert.deepEqual(u.errors, []);
});

// ---------------------------------------------------------------- BUG-002

// The visible gap in CSS pixels between the bottom of the label's text and the top of the focus ring of the field.
async function labelGap(ui) {
  return ui.page.evaluate(() => {
    const input = document.querySelector('#dlg input[type="text"]');
    input.focus();
    const label = input.closest('label') || document.querySelector(`#dlg label[for="${input.id}"]`);
    const r = document.createRange();
    r.selectNodeContents(label.firstChild);
    const textBottom = r.getBoundingClientRect().bottom;
    const cs = getComputedStyle(input);
    const ring = cs.outlineStyle === 'none' ? 0 : parseFloat(cs.outlineWidth) + parseFloat(cs.outlineOffset);
    return { gap: input.getBoundingClientRect().top - ring - textBottom, ring };
  });
}

test('BUG-002: the label of a dialog field stays clear of the focused field (light, dark, 150 %)', async () => {
  for (const [theme, scale] of [['light', 1], ['dark', 1], ['light', 1.5]]) {
    const ui = await openPage(page('<body><p>Igel</p></body>'), 'index.html', scale);
    await ui.page.evaluate((t) => { document.body.dataset.theme = t; }, theme);
    await select(ui, 'Igel');
    await ui.page.click('[data-edit="link"]');
    await dialogOpen(ui);
    await ui.page.keyboard.press('Tab');
    await ui.page.keyboard.press('Shift+Tab');
    const { gap, ring } = await labelGap(ui);
    assert.ok(ring >= 3, 'the focus ring is kept: ' + ring);
    assert.ok(gap >= 6 && gap <= 9, `gap ${gap} px (${theme}, ${scale})`);
    // the checkboxes stay as they were: box and text on one line
    const aligned = await ui.page.$$eval('#dlg label.check', (ls) => ls.every((l) => {
      const i = l.querySelector('input').getBoundingClientRect(), r = l.getBoundingClientRect();
      return Math.abs((i.top + i.bottom) / 2 - (r.top + r.bottom) / 2) <= 2;
    }));
    assert.ok(aligned);
    await ui.answer('#dlg button[value="cancel"]');
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
  // the size step of "Bild einfügen": the same gap for its separate labels
  const pic = await openPage(page('<body><p>Igel</p></body>'));
  await pic.page.locator('#src').evaluate((src) => {
    const at = src.value.indexOf('Igel');
    src.setSelectionRange(at, at);
  });
  await pic.page.evaluate(() => { document.getElementById('bPicture').click(); });
  await pic.pictureReply({ type: 'picture', src: 'bilder/katze.png' }, true);
  await pic.page.waitForSelector('#psWidth');
  const sized = await pic.page.evaluate(() => {
    const input = document.getElementById('psWidth');
    input.focus();
    const label = document.querySelector('#dlg label[for="psWidth"]');
    const cs = getComputedStyle(input);
    return input.getBoundingClientRect().top - parseFloat(cs.outlineWidth) - parseFloat(cs.outlineOffset) - label.getBoundingClientRect().bottom;
  });
  assert.ok(sized >= 6 && sized <= 9, 'size step gap ' + sized);
});

// ---------------------------------------------------------------- BUG-003

async function editLink(ui, word, fill, { newTab, mail, expectTitle = 'Link bearbeiten', options = {} } = {}) {
  await select(ui, word, options);
  await ui.page.click('[data-edit="link"]');
  await dialogOpen(ui);
  assert.equal(await ui.page.textContent('#dlgTitle'), expectTitle);
  const before = { href: await ui.page.inputValue(addressField), newTab: await box(ui, 0).isChecked(), mail: await box(ui, 1).isChecked() };
  if (fill !== null) await ui.page.fill(addressField, fill);
  if (newTab !== undefined) await box(ui, 0).setChecked(newTab);
  if (mail !== undefined) await box(ui, 1).setChecked(mail);
  return before;
}

test('BUG-003: "Link bearbeiten" changes the address of the link at the caret or selection', async () => {
  const cases = [
    // [source, word, caret?, new address, wanted]
    [`<p>Mehr: <a href="${WIKI}">Igel</a>.</p>`, 'Igel', false, 'https://example.org/igel', '<p>Mehr: <a href="https://example.org/igel">Igel</a>.</p>'],
    ['<p><a href="tiere/igel.html">Igel</a></p>', 'Igel', false, 'tiere/fuchs.html', '<p><a href="tiere/fuchs.html">Igel</a></p>'],
    [`<p><a href="${WIKI}">Igel</a></p>`, 'Igel', false, '../index.html', '<p><a href="../index.html">Igel</a></p>'],
    ['<p><a href="igel.html">Igel</a></p>', 'Igel', false, WIKI, `<p><a href="${WIKI}">Igel</a></p>`],
    ['<p><a href="igel.html">Der Igel</a></p>', 'Igel', true, 'fuchs.html', '<p><a href="fuchs.html">Der Igel</a></p>'],
    ['<p><a href="igel.html">Der <strong>stachelige</strong> Igel</a></p>', 'stachelige', false, 'fuchs.html', '<p><a href="fuchs.html">Der <strong>stachelige</strong> Igel</a></p>'],
    ['<p><a class="nav" id="z" title="Zurück" href="index.html" data-x="1">Zurück</a></p>', 'Zurück', true, 'start.html', '<p><a class="nav" id="z" title="Zurück" href="start.html" data-x="1">Zurück</a></p>'],
  ];
  for (const [body, word, caret, address, want] of cases) {
    const ui = await openPage(page('<body>' + body + '</body>'));
    const before = await editLink(ui, word, address, { options: caret ? { caret: true, at: 1 } : {} });
    assert.equal(before.href, /href="([^"]*)"/.exec(body)[1], 'the dialog shows the address as written: ' + body);
    assert.equal(await ui.page.textContent('#dlg button[value="insert"]'), 'Übernehmen');
    await ui.answer('#dlg button[value="insert"]');
    assert.equal(await bodyOf(ui), want);
    assert.equal((await bodyOf(ui)).split('<a ').length, 2, 'no second or nested link');
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('BUG-003: target, mailto, cancel, an unchanged link, undo and redo, save', async () => {
  // the box "In neuem Fenster öffnen" shows and changes target="_blank"; another target stays
  const tab = await openPage(page(`<body><p><a href="${WIKI}" target="_blank">Igel</a></p></body>`));
  const t1 = await editLink(tab, 'Igel', null, { newTab: false });
  assert.equal(t1.newTab, true);
  await tab.answer('#dlg button[value="insert"]');
  assert.equal(await bodyOf(tab), `<p><a href="${WIKI}">Igel</a></p>`);
  await editLink(tab, 'Igel', null, { newTab: true });
  await tab.answer('#dlg button[value="insert"]');
  assert.equal(await bodyOf(tab), `<p><a href="${WIKI}" target="_blank">Igel</a></p>`);
  // a mailto link is shown as an e-mail address and stays one
  const mail = await openPage(page('<body><p><a href="mailto:klasse@example.org">Post</a></p></body>'));
  const m1 = await editLink(mail, 'Post', 'lehrer@example.org');
  assert.deepEqual([m1.href, m1.mail], ['klasse@example.org', true]);
  await mail.answer('#dlg button[value="insert"]');
  assert.equal(await bodyOf(mail), '<p><a href="mailto:lehrer@example.org">Post</a></p>');
  // cancel: nothing changes; confirming an unchanged link makes no undo step
  const same = await openPage(page('<body><p><a href="igel.html">Igel</a></p></body>'));
  const source = await same.text();
  await editLink(same, 'Igel', 'fuchs.html');
  await same.answer('#dlg button[value="cancel"]');
  assert.equal(await same.text(), source);
  await editLink(same, 'Igel', null);
  await same.answer('#dlg button[value="insert"]');
  assert.equal(await same.text(), source);
  assert.equal(await same.page.evaluate(() => document.getElementById('bUndo').disabled), true, 'no undo step');
  // undo and redo of a change are one step each; the saved text holds the new address
  await editLink(same, 'Igel', 'tiere/fuchs.html');
  await same.answer('#dlg button[value="insert"]');
  await same.page.keyboard.press('Control+z');
  assert.equal(await same.text(), source);
  await same.page.keyboard.press('Control+y');
  assert.equal(await bodyOf(same), '<p><a href="tiere/fuchs.html">Igel</a></p>');
  await same.page.keyboard.press('Control+s');
  assert.match((await same.last('save')).text, /<p><a href="tiere\/fuchs\.html">Igel<\/a><\/p>/);
  // a selection that reaches beyond a link is refused before any dialog, and nothing changes
  const over = await openPage(page('<body><p>Der <a href="igel.html">Igel</a> und Fuchs</p></body>'));
  const overSource = await over.text();
  await select(over, 'Igel', { to: 'Fuchs' });
  await over.page.click('[data-edit="link"]');
  await over.page.waitForFunction(() => /Cursor in den Link/.test(document.getElementById('status').textContent));
  assert.equal(await over.page.evaluate(() => document.getElementById('dlg').open), false);
  assert.equal(await over.text(), overSource);
  for (const u of [tab, mail, same, over]) assert.deepEqual(u.errors, []);
});

test('BUG-003: the link is checked again after the dialog: a change in the code meanwhile cancels it', async () => {
  const ui = await openPage(page('<body><p><a href="igel.html">Igel</a></p></body>'));
  await editLink(ui, 'Igel', 'fuchs.html');
  // the code changes while the dialog is open (as by an undo or a save-as reply that re-renders the page)
  await ui.page.evaluate(() => {
    const src = document.getElementById('src');
    src.value = src.value.replace('Igel</a>', 'Igel!</a>');
    src.dispatchEvent(new Event('input', { bubbles: true }));
  });
  await ui.page.waitForTimeout(400);
  await ui.answer('#dlg button[value="insert"]');
  assert.match(await bodyOf(ui), /<a href="igel\.html">Igel!<\/a>/, 'the old place is not used');
  assert.deepEqual(ui.errors, []);
});

// ---------------------------------------------------------------- FEATURE-001

const pick = (ui) => ui.last('pickLinkTarget');

test('FEATURE-001: "Ziel suchen …" asks the core for a target and puts its relative address into the field', async () => {
  const ui = await openPage(page('<body><p>Der Igel</p></body>'), 'tiere/test.html');
  const source = await ui.text();
  await select(ui, 'Igel');
  await ui.page.click('[data-edit="link"]');
  await dialogOpen(ui);
  assert.equal(await ui.page.textContent('#bLinkTarget'), 'Ziel suchen …');
  await ui.page.click('#bLinkTarget');
  const req = await pick(ui);
  assert.equal(req.page, 'tiere/test.html', 'the page as the core knows it');
  assert.ok(req.op > 0);
  // one system dialog at a time: a second click sends nothing while the first is open
  assert.equal(await ui.page.isDisabled('#bLinkTarget'), true);
  await ui.page.click('#bLinkTarget', { force: true });
  assert.equal(await ui.count('pickLinkTarget'), 1);
  // the answer fills the field only; the code is unchanged until the pupil confirms
  await ui.deliver({ type: 'linkTarget', op: req.op, href: '../index.html' });
  await ui.deliver({ type: 'dialogDone' });
  assert.equal(await ui.page.inputValue(addressField), '../index.html');
  assert.equal(await ui.text(), source);
  assert.equal(await ui.page.isDisabled('#bLinkTarget'), false);
  await ui.answer('#dlg button[value="insert"]');
  assert.equal(await bodyOf(ui), '<p>Der <a href="../index.html">Igel</a></p>');
  assert.deepEqual(ui.errors, []);
});

test('FEATURE-001: cancel, a file outside the project, late and foreign answers, e-mail and "Link bearbeiten"', async () => {
  const ui = await openPage(page('<body><p>Igel und Fuchs</p></body>'));
  await select(ui, 'Igel');
  await ui.page.click('[data-edit="link"]');
  await dialogOpen(ui);
  await ui.page.fill(addressField, 'von-hand.html');
  // the system dialog is cancelled: the field keeps what was typed
  await ui.page.click('#bLinkTarget');
  await ui.deliver({ type: 'dialogDone' });
  assert.equal(await ui.page.inputValue(addressField), 'von-hand.html');
  // a file outside the project: the pupil is told, no address
  await ui.page.click('#bLinkTarget');
  const outside = await pick(ui);
  await ui.deliver({ type: 'linkTargetOutside', op: outside.op, name: 'igel.html' });
  await ui.deliver({ type: 'dialogDone' });
  assert.equal(await ui.page.inputValue(addressField), 'von-hand.html');
  assert.match(await ui.page.textContent('#dlg .err'), /außerhalb deines Projektordners\. Kopiere sie zuerst/);
  // an answer to an older request or with a foreign op is not taken
  await ui.deliver({ type: 'linkTarget', op: outside.op - 1, href: 'alt.html' });
  await ui.deliver({ type: 'linkTarget', op: outside.op + 50, href: 'fremd.html' });
  assert.equal(await ui.page.inputValue(addressField), 'von-hand.html');
  // with "Das ist eine E-Mail-Adresse" the search is off
  await box(ui, 1).check();
  assert.equal(await ui.page.isDisabled('#bLinkTarget'), true);
  await box(ui, 1).uncheck();
  // an answer that comes after the dialog was closed changes nothing
  await ui.page.click('#bLinkTarget');
  const late = await pick(ui);
  await ui.answer('#dlg button[value="cancel"]');
  await ui.deliver({ type: 'linkTarget', op: late.op, href: 'spaet.html' });
  await ui.deliver({ type: 'dialogDone' });
  assert.doesNotMatch(await ui.text(), /spaet|<a /);
  // "Link bearbeiten" has the search too, and changes the existing link
  const edit = await openPage(page('<body><p><a href="https://example.org/">Igel</a></p></body>'));
  await editLink(edit, 'Igel', null);
  await edit.page.click('#bLinkTarget');
  await edit.deliver({ type: 'linkTarget', op: (await pick(edit)).op, href: 'igel.html' });
  await edit.deliver({ type: 'dialogDone' });
  await edit.answer('#dlg button[value="insert"]');
  assert.equal(await bodyOf(edit), '<p><a href="igel.html">Igel</a></p>');
  for (const u of [ui, edit]) assert.deepEqual(u.errors, []);
});

test('classroom scenario (MOCK of the core): three animals linked through "Ziel suchen …", no paragraphs, undo and save', async () => {
  const ui = await openPage(page('<body>Unsere Tiere: Igel, Fuchs und Hase.\r\n  <p><img src="bilder/igel.jpg" alt="Igel"></p>\r\n</body>'));
  for (const animal of ['Igel', 'Fuchs', 'Hase']) {
    await select(ui, animal);
    await ui.page.click('[data-edit="link"]');
    await dialogOpen(ui);
    await ui.page.click('#bLinkTarget');
    // what the core answers for a file next to index.html (relativeAddress, see the core tests)
    await ui.deliver({ type: 'linkTarget', op: (await pick(ui)).op, href: animal.toLowerCase() + '.html' });
    await ui.deliver({ type: 'dialogDone' });
    await ui.answer('#dlg button[value="insert"]');
  }
  const want = 'Unsere Tiere: <a href="igel.html">Igel</a>, <a href="fuchs.html">Fuchs</a> und <a href="hase.html">Hase</a>.\n  <p><img src="bilder/igel.jpg" alt="Igel"></p>\n';
  assert.equal(await bodyOf(ui), want);
  assert.doesNotMatch(await bodyOf(ui), /<p><a /);
  await ui.page.keyboard.press('Control+z');
  assert.match(await bodyOf(ui), /<a href="fuchs\.html">Fuchs<\/a> und Hase\./);
  await ui.page.keyboard.press('Control+y');
  assert.equal(await bodyOf(ui), want);
  await ui.page.keyboard.press('Control+s');
  assert.ok((await ui.last('save')).text.includes('<a href="hase.html">Hase</a>.'));
  assert.deepEqual(ui.errors, []);
});

// ---------------------------------------------------------------- GPT review of 52aa2b2 (2026-11-30): M-1 to M-3

// Sets a selection by node paths: [path from body to the start node, offset, path to the end node, offset]; a
// path is a list of child indices.
async function selectNodes(ui, start, startOffset, end, endOffset) {
  await ui.frame.locator('body').evaluate((b, [s, so, e, eo]) => {
    const d = b.ownerDocument;
    d.defaultView.focus();
    b.focus();
    const at = (path) => path.reduce((n, i) => n.childNodes[i], b);
    d.getSelection().setBaseAndExtent(at(s), so, at(e), eo);
  }, [start, startOffset, end, endOffset]);
}

test('M-1: a late answer of "Ziel suchen …" does not overwrite what the pupil typed or ticked after the system dialog closed', async () => {
  const ui = await openPage(page('<body><p>Igel</p></body>'));
  await select(ui, 'Igel');
  await ui.page.click('[data-edit="link"]');
  await dialogOpen(ui);
  // the order the core really sends: the dialog closes (dialogDone), the worker checks the file, then the answer
  await ui.page.click('#bLinkTarget');
  const first = await pick(ui);
  await ui.deliver({ type: 'dialogDone' });
  await ui.page.fill(addressField, 'von-hand.html');
  await ui.deliver({ type: 'linkTarget', op: first.op, href: 'spaet.html' });
  assert.equal(await ui.page.inputValue(addressField), 'von-hand.html', 'typing after the dialog wins');
  await ui.deliver({ type: 'linkTargetOutside', op: first.op, name: 'x.html' });
  assert.equal(await ui.page.textContent('#dlg .err'), '', 'no late message either');
  // ticking "E-Mail" after the dialog: the late address is not taken
  await ui.page.click('#bLinkTarget');
  const second = await pick(ui);
  await ui.deliver({ type: 'dialogDone' });
  await box(ui, 1).check();
  await ui.deliver({ type: 'linkTarget', op: second.op, href: 'spaet.html' });
  assert.equal(await ui.page.inputValue(addressField), 'von-hand.html');
  // without anything typed or ticked in between, the answer is still taken after dialogDone
  await box(ui, 1).uncheck();
  await ui.page.click('#bLinkTarget');
  const third = await pick(ui);
  await ui.deliver({ type: 'dialogDone' });
  await ui.deliver({ type: 'linkTarget', op: third.op, href: 'igel.html' });
  assert.equal(await ui.page.inputValue(addressField), 'igel.html');
  await ui.answer('#dlg button[value="insert"]');
  assert.equal(await bodyOf(ui), '<p><a href="igel.html">Igel</a></p>');
  assert.deepEqual(ui.errors, []);
});

test('M-2: a selection that holds one or more whole links is refused before the dialog and changes nothing', async () => {
  for (const body of [
    '<p>Der <a href="igel.html">Igel</a> und der Fuchs</p>',
    '<p>Der <a href="igel.html">Igel</a> und der <a href="fuchs.html">Fuchs</a> laufen</p>',
    '<p>Der <strong><a href="igel.html">Igel</a></strong> und der Fuchs</p>',
  ]) {
    const ui = await openPage(page('<body>' + body + '</body>'));
    const source = await ui.text();
    await select(ui, 'Der', { to: body.includes('laufen') ? 'laufen' : 'Fuchs' });
    await ui.page.click('[data-edit="link"]');
    await ui.page.waitForFunction(() => /schon ein Link/.test(document.getElementById('status').textContent));
    assert.equal(await ui.page.evaluate(() => document.getElementById('dlg').open), false, body);
    assert.equal(await ui.text(), source, body);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('M-3: empty elements that were empty before, and emptied elements with an id, stay; only wrappers the cut emptied go', async () => {
  // an empty anchor and an empty span with an id right next to the selection were there before: they stay
  const anchor = await openPage(page('<body><p><a id="anker"></a>Igel und Fuchs</p></body>'));
  await selectNodes(anchor, [0], 1, [0, 1], 4);
  await link(anchor, 'igel.html');
  assert.equal(await bodyOf(anchor), '<p><a id="anker"></a><a href="igel.html">Igel</a> und Fuchs</p>');
  const span = await openPage(page('<body><p>Der Igel<span id="x"></span> und Fuchs</p></body>'));
  await selectNodes(span, [0, 0], 4, [0], 1);
  await link(span, 'igel.html');
  assert.equal(await bodyOf(span), '<p>Der <a href="igel.html">Igel</a><span id="x"></span> und Fuchs</p>');
  const icon = await openPage(page('<body><p><span class="icon"></span>Igel</p></body>'));
  await selectNodes(icon, [0], 1, [0, 1], 4);
  await link(icon, 'igel.html');
  assert.equal(await bodyOf(icon), '<p><span class="icon"></span><a href="igel.html">Igel</a></p>');
  // a selection across two elements: the emptied <strong> and <em> go, their copies carry the text into the link
  const cross = await openPage(page('<body><p>Der <strong>stachelige</strong> <em>kleine</em> Igel</p></body>'));
  await select(cross, 'stachelige', { to: 'kleine' });
  await link(cross, 'igel.html');
  assert.equal(await bodyOf(cross), '<p>Der <a href="igel.html"><strong>stachelige</strong> <em>kleine</em></a> Igel</p>');
  // the same with an id on the emptied element: it stays where it was (the copy in the link is written without the
  // id, so the id is neither lost nor doubled)
  const ided = await openPage(page('<body><p>Der <strong id="stachel">stachelige</strong> <em>kleine</em> Igel</p></body>'));
  await select(ided, 'stachelige', { to: 'kleine' });
  await link(ided, 'igel.html');
  const out = await bodyOf(ided);
  assert.equal((out.match(/id="stachel"/g) || []).length, 1, out);
  assert.equal(out, '<p>Der <strong id="stachel"></strong><a href="igel.html"><strong>stachelige</strong> <em>kleine</em></a> Igel</p>');
  const comment = await openPage(page('<body><p><strong><!-- stay here -->Igel</strong> und <em>Fuchs</em></p></body>'));
  await select(comment, 'Igel', { to: 'Fuchs' });
  await link(comment, 'igel.html');
  assert.equal(await bodyOf(comment), '<p><strong><!-- stay here --></strong><a href="igel.html"><strong>Igel</strong> und <em>Fuchs</em></a></p>');
  for (const u of [anchor, span, icon, cross, ided, comment]) assert.deepEqual(u.errors, []);
});
