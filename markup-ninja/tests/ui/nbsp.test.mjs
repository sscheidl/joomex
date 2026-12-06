// Browser tests for unneeded no-break spaces after Enter in the page view (owner's report of 2026-12-06, with a
// screenshot from class: "&nbsp;" at the end of every new paragraph and one more space of indentation in front of
// the next). Cause: at a split the editing engine replaces a line break of the code with its indentation by one
// no-break space at the edge of a part; the split cleanup of B3 left such runs alone. Each test was run against
// 1.0.0 (79c5bb1) first and failed there, except the ones marked as unchanged behaviour (negative control).
// MOCK of the C++ core as in ui.test.mjs.
import test from 'node:test';
import assert from 'node:assert/strict';
import { chromium, openUi, b64, PROJECT } from './harness.mjs';

let browser;
test.before(async () => { browser = await chromium.launch(); });
test.after(async () => { await browser.close(); });

const HEAD = '<!DOCTYPE html>\n<html lang="de">\n<head>\n  <meta charset="UTF-8">\n  <title>Astronomie</title>\n</head>\n<body>\n';
const END = '</body>\n</html>\n';

async function openPage(body) {
  const ui = await openUi(browser);
  await ui.deliver(PROJECT);
  await ui.opened({ type: 'opened', seq: 1, path: 'index.html', name: 'index.html', data: b64(Buffer.from(HEAD + body + END)) });
  ui.frame = ui.page.frameLocator('#visualFrame');
  await ui.page.waitForSelector('#visualFrame', { state: 'visible' });
  await ui.frame.locator('body').waitFor();
  return ui;
}
const body = async (ui) => { const t = await ui.text(); return t.slice(t.indexOf('<body>') + 6, t.indexOf('</body>')); };
// The caret in the page at the `nth` text holding `word`: 'at' the word (behind the white space in front of it,
// where a click in front of the word lands), 'behind' the text in front of it (in front of that white space), or
// at the 'end' of the word.
async function caret(ui, word, where = 'at', nth = 0) {
  await ui.frame.locator('body').evaluate((b, [w, where, nth]) => {
    const d = b.ownerDocument;
    d.defaultView.focus();
    b.focus();
    const walker = d.createTreeWalker(b, 4);
    for (let n = walker.nextNode(), k = 0; n; n = walker.nextNode()) {
      const i = n.data.indexOf(w);
      if (i < 0 || k++ !== nth) continue;
      let o = where === 'end' ? i + w.length : i;
      if (where === 'behind') while (o > 0 && /[ \t\n\r\f]/.test(n.data[o - 1])) o--;
      d.getSelection().collapse(n, o);
      return;
    }
    throw new Error('not in the page: ' + w);
  }, [word, where, nth]);
}

// The lines of the screenshot, as plain text in the body: the exercise before the pupil adds tags.
const PLAIN = '  Astronomische Phänomene\n  Viele Erscheinungen am Himmel lassen sich durch Licht und Schatten erklären.\n  Themenübersicht\n  Mondphasen\n';

test('the classroom case: Enter in front of each line of plain text gives paragraphs without &nbsp; or growing indentation', async () => {
  for (const where of ['at', 'behind']) {
    const ui = await openPage(PLAIN);
    for (const word of ['Viele', 'Themen', 'Mond']) {
      await caret(ui, word, where);
      await ui.page.keyboard.press('Enter');
    }
    assert.equal(await body(ui),
      '\n  <p>\n  Astronomische Phänomene</p>\n  <p>\n  Viele Erscheinungen am Himmel lassen sich durch Licht und Schatten erklären.</p>\n'
      + '  <p>\n  Themenübersicht</p>\n  <p>\n  Mondphasen\n</p>\n', where);
    assert.equal(await ui.frame.locator('p').count(), 4);
    assert.deepEqual(await ui.frame.locator('p').evaluateAll((ps) => ps.map((p) => p.textContent.includes(' '))), [false, false, false, false]);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
  // the same lines already in one paragraph
  const ui = await openPage('  <p>\n' + PLAIN + '  </p>\n');
  for (const word of ['Viele', 'Themen', 'Mond']) {
    await caret(ui, word);
    await ui.page.keyboard.press('Enter');
  }
  const text = await body(ui);
  assert.doesNotMatch(text, /&nbsp;/, text);
  assert.match(text, /<p>\n {2}Astronomische Phänomene<\/p>\n {2}<p>\n {2}Viele [^<]*<\/p>\n {2}<p>\n {2}Themenübersicht<\/p>\n {2}<p>\n {2}Mondphasen\n {2}<\/p>/, text);
  assert.deepEqual(ui.errors, []);
});

test('headings, list items and Shift+Enter at a line break of the code', async () => {
  for (const where of ['at', 'behind']) {
    const h = await openPage('  <h2>Astronomie\n    und Raumfahrt</h2>\n');
    await caret(h, 'und', where);
    await h.page.keyboard.press('Enter');
    assert.equal(await body(h), '\n  <h2>Astronomie</h2>\n  <h2>und Raumfahrt</h2>\n', 'heading, ' + where);
    const li = await openPage('  <ul>\n    <li>Mond\n      Sonne</li>\n  </ul>\n');
    await caret(li, 'Sonne', where);
    await li.page.keyboard.press('Enter');
    assert.equal(await body(li), '\n  <ul>\n    <li>Mond</li>\n    <li>Sonne</li>\n  </ul>\n', 'list item, ' + where);
    const br = await openPage('  <p>Eins\n    zwei</p>\n');
    await caret(br, 'zwei', where);
    await br.page.keyboard.press('Shift+Enter');
    assert.equal(await body(br), '\n  <p>Eins<br>zwei</p>\n', 'Shift+Enter, ' + where);
    for (const u of [h, li, br]) { assert.deepEqual(u.errors, []); await u.page.close(); }
  }
  // unchanged behaviour (passed on 1.0.0 already): a space typed at the end, then Enter
  const h1 = await openPage('  <h1>Titel</h1>\n  <p>Text</p>\n');
  await caret(h1, 'Titel', 'end');
  await h1.page.keyboard.type(' Mond ');
  await h1.page.keyboard.press('Enter');
  await h1.page.keyboard.type('Neu');
  assert.equal(await body(h1), '\n  <h1>Titel Mond</h1>\n  <p>Neu</p>\n  <p>Text</p>\n');
  const li = await openPage('  <ul>\n    <li>Mond</li>\n  </ul>\n');
  await caret(li, 'Mond', 'end');
  await li.page.keyboard.type(' Erde ');
  await li.page.keyboard.press('Enter');
  await li.page.keyboard.type('Sonne');
  assert.equal(await body(li), '\n  <ul>\n    <li>Mond Erde</li>\n    <li>Sonne</li>\n  </ul>\n');
  for (const u of [h1, li]) assert.deepEqual(u.errors, []);
});

test('links: Enter in front of, behind and at the end of a link leaves the link whole and adds no &nbsp;', async () => {
  const LINK = '<a href="astro.html">Mehr über Astronomie</a>';
  for (const where of ['end', 'behind']) {
    // in front of a link on the next line of the code (the caret behind the text, or behind the line break)
    const ui = await openPage('  <p>Weitere Informationen\n    ' + LINK + '</p>\n');
    if (where === 'end') await caret(ui, 'Informationen', 'end');
    else await ui.frame.locator('p').evaluate((p) => { const t = p.firstChild; p.ownerDocument.defaultView.focus(); p.ownerDocument.body.focus(); p.ownerDocument.getSelection().collapse(t, t.data.length); });
    await ui.page.keyboard.press('Enter');
    assert.equal(await body(ui), '\n  <p>Weitere Informationen</p>\n  <p>\n    ' + LINK + '</p>\n', where);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
  // behind a link, in front of text on the next line of the code
  const after = await openPage('  <p>' + LINK + '\n    und mehr</p>\n');
  await caret(after, 'und');
  await after.page.keyboard.press('Enter');
  assert.equal(await body(after), '\n  <p>' + LINK + '</p>\n  <p>\n    und mehr</p>\n');
  // a space typed at the end of the link text, then Enter: the new paragraph is not part of the link, and the
  // space does not stay as &nbsp; inside the link
  const end = await openPage('  <p>Siehe <a href="astro.html">Astronomie</a></p>\n');
  await caret(end, 'Astronomie', 'end');
  await end.page.keyboard.type(' ');
  await end.page.keyboard.press('Enter');
  await end.page.keyboard.type('Neu');
  assert.equal(await body(end), '\n  <p>Siehe <a href="astro.html">Astronomie</a></p>\n  <p>Neu</p>\n');
  for (const u of [after, end]) assert.deepEqual(u.errors, []);
});

test('a no-break space written in the code stays, also next to a split at a line break of the code', async () => {
  // Enter behind the line break: the written &nbsp; stays at the end of the first part, nothing is added
  const ui = await openPage('  <p>Seite&nbsp;\n    mehr</p>\n  <p>5&nbsp;km weit</p>\n');
  await caret(ui, 'mehr');
  await ui.page.keyboard.press('Enter');
  assert.equal(await body(ui), '\n  <p>Seite&nbsp;</p>\n  <p>mehr</p>\n  <p>5&nbsp;km weit</p>\n');
  // unchanged behaviour: Enter in front of the written &nbsp;: it goes with the text behind it
  const ui2 = await openPage('  <p>Seite&nbsp;\n    mehr</p>\n  <p>5&nbsp;km weit</p>\n');
  await caret(ui2, 'Seite', 'end');
  await ui2.page.keyboard.press('Enter');
  assert.equal(await body(ui2), '\n  <p>Seite</p>\n  <p>&nbsp;\n    mehr</p>\n  <p>5&nbsp;km weit</p>\n');
  // unchanged behaviour: a no-break space at the edge of a part and a split in another paragraph
  const ui3 = await openPage('  <p>Ende&nbsp;</p>\n  <p>Eins\n    zwei</p>\n');
  await caret(ui3, 'zwei');
  await ui3.page.keyboard.press('Enter');
  assert.equal(await body(ui3), '\n  <p>Ende&nbsp;</p>\n  <p>Eins</p>\n  <p>zwei</p>\n');
  for (const u of [ui, ui2, ui3]) assert.deepEqual(u.errors, []);
});

test('native check: a written no-break space in front of a split stays, between letters as well', async () => {
  // the engine puts the part in front of the caret into a new text node; the writer wrote "5 km" (also in 1.0.0)
  const cases = [
    ['  <p>Strecke: 5&nbsp;km\n    weit</p>\n', 'weit', 'Enter', '\n  <p>Strecke: 5&nbsp;km</p>\n  <p>weit</p>\n'],
    ['  <p>Strecke: 5&nbsp;km weit</p>\n', 'weit', 'Enter', '\n  <p>Strecke: 5&nbsp;km</p>\n  <p>weit</p>\n'],
    ['  <p>Strecke: 5&nbsp;km weit</p>\n', 'weit', 'Shift+Enter', '\n  <p>Strecke: 5&nbsp;km<br>weit</p>\n'],
    ['  <p>Lauf 5&nbsp;km weit</p>\n', '5', 'Enter', '\n  <p>Lauf</p>\n  <p>5&nbsp;km weit</p>\n'],
  ];
  for (const [source, word, key, want] of cases) {
    const ui = await openPage(source);
    await caret(ui, word);
    await ui.page.keyboard.press(key);
    assert.equal(await body(ui), want, source + ' ' + key);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('native check: Enter in plain text in front of a paragraph of the code leaves that paragraph outside the new one', async () => {
  // the engine moved the <p> behind the text into the new paragraph: the code got <p> inside <p> and one </p>
  // too many (also in 1.0.0)
  const ui = await openPage('  Mondphasen\n  Sonnenfinsternis\n  <p>Weitere <a href="astro.html">Informationen</a></p>\n');
  await caret(ui, 'Sonnen');
  await ui.page.keyboard.press('Enter');
  await ui.page.keyboard.type('Die ');
  const text = await body(ui);
  assert.equal(text, '\n  <p>\n  Mondphasen</p>\n  <p>\n  Die Sonnenfinsternis\n  </p><p>Weitere <a href="astro.html">Informationen</a></p>\n');
  assert.equal(text.match(/<p>/g).length, text.match(/<\/p>/g).length, 'as many <p> as </p>');
  assert.deepEqual(await ui.frame.locator('body > p').evaluateAll((ps) => ps.map((p) => p.textContent.trim())), ['Mondphasen', 'Die Sonnenfinsternis', 'Weitere Informationen']);
  assert.deepEqual(ui.errors, []);
});

test('Enter in plain text in front of other blocks of the code: the split ends at the text, the blocks stay behind it', async () => {
  // review of PR #67, P3 (also in 1.0.0): the engine moved an <address> behind the text into the new paragraph, and
  // reading the code back made an empty paragraph from the </p>. The rule is the one of the HTML parser: every
  // element whose start tag ends a <p> stays a sibling behind the new paragraph, followed by all after it.
  const blocksBehind = [
    ['  Alpha\n  Beta\n  <address>Kontakt</address>\n', '\n  <p>\n  Alpha</p>\n  <p>\n  Beta\n  </p><address>Kontakt</address>\n', ['address']],
    ['  Alpha\n  Beta\n  <address>Kontakt</address>\n  <p>Ende</p>\n', '\n  <p>\n  Alpha</p>\n  <p>\n  Beta\n  </p><address>Kontakt</address>\n  <p>Ende</p>\n', ['address', 'p']],
    ['  Alpha\n  Beta\n  <details><summary>Mehr</summary>Text</details>\n', '\n  <p>\n  Alpha</p>\n  <p>\n  Beta\n  </p><details><summary>Mehr</summary>Text</details>\n', ['details']],
    ['  Alpha\n  Beta\n  <form><fieldset>Name</fieldset></form>\n', '\n  <p>\n  Alpha</p>\n  <p>\n  Beta\n  </p><form><fieldset>Name</fieldset></form>\n', ['div']], // the page shows a <form> as a stand-in <div> (project.js); the code keeps <form>
  ];
  for (const [code, want, after] of blocksBehind) {
    const ui = await openPage(code);
    await caret(ui, 'Beta');
    await ui.page.keyboard.press('Enter');
    const text = await body(ui);
    assert.equal(text, want, code);
    assert.equal(text.match(/<p>/g).length, text.match(/<\/p>/g).length, 'as many <p> as </p>: ' + code);
    const kids = await ui.frame.locator('body').evaluate((b) => Array.from(b.children, (k) => k.localName + ':' + k.textContent.trim()));
    assert.deepEqual(kids.slice(0, 2), ['p:Alpha', 'p:Beta'], code);
    assert.deepEqual(kids.slice(2).map((k) => k.split(':')[0]), after, code);
    assert.equal(await ui.frame.locator('p:empty').count(), 0, 'no empty paragraph: ' + code);
    assert.deepEqual(ui.errors, []);
    await ui.page.close();
  }
});

test('switching between the code and the page: lines written in the code, split in the page, written on in the code', async () => {
  const ui = await openPage(PLAIN);
  // a line added in the code shows in the page
  await ui.page.click('#src');
  await ui.page.locator('#src').evaluate((f) => { const at = f.value.indexOf('Mondphasen') + 10; f.setSelectionRange(at, at); });
  await ui.page.keyboard.type('\n  Sonnenfinsternis &nbsp;5&nbsp;km');
  await ui.frame.locator('body', { hasText: 'Sonnenfinsternis' }).waitFor();
  // split in the page in front of it and in front of "Mondphasen"
  for (const word of ['Mond', 'Sonnen']) {
    await caret(ui, word);
    await ui.page.keyboard.press('Enter');
  }
  const split = await body(ui);
  assert.equal(split, '\n  <p>\n  Astronomische Phänomene\n  Viele Erscheinungen am Himmel lassen sich durch Licht und Schatten erklären.\n  Themenübersicht</p>\n'
    + '  <p>\n  Mondphasen</p>\n  <p>\n  Sonnenfinsternis &nbsp;5&nbsp;km\n</p>\n', 'the &nbsp; written in the code stay, none is added');
  // written on in the code: the page follows, and the code is the pupil's text
  await ui.page.click('#src');
  await ui.page.locator('#src').evaluate((f) => { const at = f.value.indexOf('Mondphasen') + 10; f.setSelectionRange(at, at); });
  await ui.page.keyboard.type(' und Finsternisse');
  await ui.frame.locator('p', { hasText: 'Mondphasen und Finsternisse' }).waitFor();
  assert.equal(await body(ui), split.replace('Mondphasen', 'Mondphasen und Finsternisse'));
  // Enter in the page at the end of that text, then text: the new paragraph is clean as well
  await caret(ui, 'Finsternisse', 'end');
  await ui.page.keyboard.press('Enter');
  await ui.page.keyboard.type('Jahreszeiten');
  const text = await body(ui);
  assert.match(text, /<p>\n {2}Mondphasen und Finsternisse<\/p>\n {2}<p>Jahreszeiten<\/p>/, text);
  assert.equal((text.match(/&nbsp;/g) || []).length, 2, 'only the two written in the code');
  assert.deepEqual(ui.errors, []);
});
