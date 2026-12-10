// S01–S06 and the start without a learning platform: the SCORM 1.2 contract against a strict MOCK LMS
// (tests/browser/mock-lms.js, not Moodle, not Mebis), with the unpacked final SCORM ZIP.
import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import { unzipSync } from '../../media/vendor/fflate/browser.js';
import { launch, openApp, openContext, helpers, LMS, CONTENT, OTHER } from './harness.mjs';

let browser;
before(async () => { browser = await launch(); });
after(async () => { await browser?.close(); });

const lmsCalls = (calls) => calls.filter((c) => !/^LMSGet(LastError|ErrorString|Diagnostic)$/.test(c.name)).map((c) => c.name + '(' + c.args.map((a) => JSON.stringify(a)).join(',') + ')=' + c.result);
const START = ['LMSInitialize("")=true', 'LMSGetValue("cmi.core.lesson_status")=not attempted', 'LMSSetValue("cmi.core.lesson_status","incomplete")=true', 'LMSCommit("")=true'];
const finishButton = (app) => app.frame.evaluate(() => ({ hidden: document.getElementById('bFinish').hidden, disabled: document.getElementById('bFinish').disabled }));
async function finish(app, { download = 'skip' } = {}) {
  await app.frame.click('#bFinish');
  const title = await app.frame.waitForFunction(() => document.getElementById('dlg').open && document.getElementById('dlgTitle').textContent).then((h) => h.jsonValue());
  let dl = null;
  if (title === 'Erst dein Projekt herunterladen?') {
    if (download === 'export') dl = await app.download(() => app.frame.click('#dlg button[value="export"]'));
    else await app.frame.click('#dlg button[value="' + download + '"]');
    if (download === 'cancel') return { dl, title };
  }
  await app.waitDialog('Übung beenden?');
  await app.answer('#dlg button[value="finish"]');
  const result = await app.frame.waitForFunction(() => document.getElementById('dlg').open && document.getElementById('dlgTitle').textContent).then((h) => h.jsonValue());
  return { dl, title: result };
}
const noPupilData = (calls) => assert.ok(!calls.some((c) => /student_|suspend_data|score|session_time|lesson_location/.test(c.args[0] || '')), 'no pupil data, score, time or suspend data');

test('S01: a new attempt: LMSInitialize("") once, status incomplete, never completed', async () => {
  const app = await openApp(browser);
  const calls = await app.calls();
  assert.deepEqual(lmsCalls(calls), START);
  noPupilData(calls);
  const data = await app.lmsData();
  assert.equal(data.committed['cmi.core.lesson_status'], 'incomplete');
  assert.equal(data.state, 'running');
  assert.equal(await app.frame.textContent('#lmsState'), 'Lernplattform verbunden');
  assert.deepEqual(await finishButton(app), { hidden: false, disabled: false });
  // working and downloading do not touch the learning platform
  await app.replaceInCode('Willkommen', 'Hallo');
  await app.openFile('seiten/sonne.html');
  await app.download(() => app.frame.click('#bExport'));
  assert.deepEqual(lmsCalls(await app.calls()), START);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('S02: "Übung beenden" takes the open input, offers the download, then completed, commit and one LMSFinish', async () => {
  const app = await openApp(browser);
  await app.replaceInCode('Willkommen an Bord!', 'Fertig mit S02!');     // typed, not yet taken by a page switch
  const { dl, title } = await finish(app, { download: 'export' });
  assert.equal(title, 'Übung beendet');
  assert.match(new TextDecoder().decode(unzipSync(dl.bytes)['index.html']), /Fertig mit S02!/, 'the open input is in the download');
  await app.answer('#dlg button[value="ok"]');
  assert.deepEqual(lmsCalls(await app.calls()), [...START, 'LMSSetValue("cmi.core.lesson_status","completed")=true', 'LMSSetValue("cmi.core.exit","")=true', 'LMSCommit("")=true', 'LMSFinish("")=true']);
  const data = await app.lmsData();
  assert.equal(data.committed['cmi.core.lesson_status'], 'completed');
  assert.equal(data.state, 'finished');
  // locked afterwards; downloading still works
  assert.equal(await app.frame.evaluate(() => document.getElementById('src').readOnly), true);
  assert.equal(await app.frame.isVisible('#finishedBanner'), true);
  assert.deepEqual(await finishButton(app), { hidden: false, disabled: true });
  assert.equal(await app.frame.textContent('#lmsState'), 'Abschluss gemeldet');
  for (const b of ['#bNew', '#bProject', '#bPicture']) assert.equal(await app.frame.isDisabled(b), true, b);
  const again = await app.download(() => app.frame.click('#bExport'));
  assert.match(new TextDecoder().decode(unzipSync(again.bytes)['index.html']), /Fertig mit S02!/);
  // leaving the page now does not call the LMS again
  await app.frame.evaluate(() => { location.href = 'about:blank'; });
  await app.page.waitForFunction(() => document.getElementById('scorm_object').contentWindow.location.href === 'about:blank');
  assert.equal((await app.calls()).filter((c) => c.name === 'LMSFinish').length, 1);
  assert.deepEqual(app.errors, []);
  await app.context.close();
});

test('S02: finishing without download, and cancelling the finish, are both possible', async () => {
  const app = await openApp(browser);
  await app.replaceInCode('Willkommen', 'Hallo');
  const cancelled = await finish(app, { download: 'cancel' });
  assert.equal(cancelled.title, 'Erst dein Projekt herunterladen?');
  assert.deepEqual(lmsCalls(await app.calls()), START, 'nothing reported after cancelling');
  assert.equal(await app.frame.evaluate(() => document.getElementById('src').readOnly), false);
  const { title } = await finish(app, { download: 'skip' });
  assert.equal(title, 'Übung beendet');
  assert.equal((await app.lmsData()).committed['cmi.core.lesson_status'], 'completed');
  await app.context.close();
});

test('S03: an attempt already completed is not reset', async () => {
  for (const status of ['completed', 'passed']) {
    const app = await openApp(browser, { lms: { status } });
    assert.deepEqual(lmsCalls(await app.calls()), ['LMSInitialize("")=true', 'LMSGetValue("cmi.core.lesson_status")=' + status]);
    assert.equal(await app.frame.textContent('#lmsState'), 'Lernplattform: schon abgeschlossen');
    assert.equal((await app.lmsData()).values['cmi.core.lesson_status'], status);
    await app.context.close();
  }
});

test('S04: without a learning platform, or with one that answers "false": no crash, no false success, download works', async () => {
  // opened directly: no API at all
  const alone = await openApp(browser, { standalone: true });
  assert.equal(await alone.frame.textContent('#lmsState'), 'Ohne Verbindung zur Lernplattform');
  assert.equal(await alone.frame.isVisible('#lmsState'), true, 'the hint is shown, also on a smaller screen');
  assert.deepEqual(await finishButton(alone), { hidden: true, disabled: true });
  const dl = await alone.download(() => alone.frame.click('#bExport'));
  assert.ok(unzipSync(dl.bytes)['index.html']);
  assert.deepEqual(alone.errors, []);
  await alone.context.close();

  // LMSInitialize answers "false"
  const app = await openApp(browser, { lms: { fail: { initialize: true } } });
  assert.deepEqual(lmsCalls(await app.calls()), ['LMSInitialize("")=false']);
  assert.ok((await app.calls()).some((c) => c.name === 'LMSGetLastError'), 'the error is asked for');
  assert.equal(await app.frame.textContent('#lmsState'), 'Lernplattform: keine Verbindung');
  assert.match(await app.status(), /^(Die Verbindung zur Lernplattform hat nicht geklappt|Übungsprojekt)/);
  assert.equal((await finishButton(app)).hidden, true);
  await app.download(() => app.frame.click('#bExport'));
  assert.equal((await app.lmsData()).committed, null);
  assert.deepEqual(app.errors, []);
  await app.context.close();

  // LMSSetValue answers "false": the finish is refused, no LMSFinish, still editable
  const set = await openApp(browser, { lms: { fail: { setvalue: true } } });
  const { title } = await finish(set);
  assert.equal(title, 'Abschluss nicht gemeldet');
  assert.match(await set.frame.textContent('#dlgBody'), /nicht angenommen \(Fehler 101: General exception\)/);
  await set.answer('#dlg button[value="ok"]');
  assert.equal((await set.calls()).filter((c) => c.name === 'LMSFinish').length, 0);
  assert.equal(await set.frame.evaluate(() => document.getElementById('src').readOnly), false);
  assert.notEqual(await set.frame.textContent('#lmsState'), 'Abschluss gemeldet');
  await set.context.close();
});

test('S05: a failed commit reports no completion and leaves the session open for another try', async () => {
  const app = await openApp(browser, { lms: { fail: { commitAfterStart: true } } });
  const { title } = await finish(app);
  assert.equal(title, 'Abschluss nicht gemeldet');
  assert.match(await app.frame.textContent('#dlgBody'), /Fehler 101/);
  await app.answer('#dlg button[value="ok"]');
  const calls = lmsCalls(await app.calls());
  assert.ok(!calls.some((c) => c.startsWith('LMSFinish')), 'no LMSFinish after a failed commit');
  const data = await app.lmsData();
  assert.equal(data.committed['cmi.core.lesson_status'], 'incomplete', 'the stored status is not completed');
  assert.equal(data.state, 'running');
  assert.match(await app.status(), /^Abschluss nicht gemeldet \(Fehler 101/);
  assert.equal(await app.frame.evaluate(() => document.getElementById('src').readOnly), false);
  assert.deepEqual(await finishButton(app), { hidden: false, disabled: false }, 'another try is possible');
  await app.context.close();
});

test('S06: going to the background ends nothing; finishing twice calls LMSFinish once; leaving without finishing reports no success', async () => {
  const app = await openApp(browser);
  // background: visibility, focus, a page kept in the back-forward cache
  await app.frame.evaluate(() => {
    Object.defineProperty(document, 'visibilityState', { value: 'hidden', configurable: true });
    document.dispatchEvent(new Event('visibilitychange'));
    dispatchEvent(new Event('blur'));
    dispatchEvent(new PageTransitionEvent('pagehide', { persisted: true }));
    dispatchEvent(new PageTransitionEvent('pageshow', { persisted: true }));
  });
  const other = await app.context.newPage();
  await other.goto(CONTENT + 'LICENSE.txt');
  await app.page.bringToFront();
  assert.deepEqual(lmsCalls(await app.calls()), START, 'nothing ended in the background');
  assert.equal(await app.frame.evaluate(() => document.getElementById('src').readOnly), false);
  // finishing twice: the second time the button is off and the function does nothing
  await finish(app);
  await app.answer('#dlg button[value="ok"]');
  await app.frame.evaluate(() => document.getElementById('bFinish').click());
  await app.frame.evaluate(() => new Promise((r) => setTimeout(r, 200)));
  assert.equal(await app.dialogTitle(), '');
  assert.equal((await app.calls()).filter((c) => c.name === 'LMSFinish').length, 1);
  await app.context.close();

  // really leaving without finishing: best effort "suspend", commit, finish; never completed
  const left = await openApp(browser);
  await left.frame.evaluate(() => { location.href = 'about:blank'; });
  await left.page.waitForFunction(() => window.__lmsData.state === 'finished');
  const calls = lmsCalls(await left.calls());
  assert.deepEqual(calls, [...START, 'LMSSetValue("cmi.core.exit","suspend")=true', 'LMSCommit("")=true', 'LMSFinish("")=true']);
  assert.equal((await left.lmsData()).committed['cmi.core.lesson_status'], 'incomplete');
  await left.context.close();
});

// ---------------------------------------------------------------- where the API is found

const page = (body) => ({ status: 200, contentType: 'text/html', body: '<!doctype html><html><head><meta charset="utf-8"><title>t</title><style>html,body,iframe{margin:0;border:0;width:100%;height:100%}</style></head><body>' + body + '</body></html>' });
const withMock = (body) => page('<script>window.__lmsOptions = {};</script><script src="/mock-lms.js"></script>' + body);

async function openNested(routes, start, findFrame) {
  const ctx = await openContext(browser, { extraRoutes: routes });
  const p = await ctx.context.newPage();
  p.on('pageerror', (e) => ctx.errors.push(String(e)));
  await p.goto(start);
  const frame = await findFrame(p, ctx);
  await frame.waitForFunction(() => document.getElementById('docName')?.textContent === 'index.html');
  return { ...helpers(p, frame, ctx), ctx };
}
const appFrame = async (p) => {
  for (let i = 0; i < 100; i++) {
    const f = p.frames().find((x) => x.url() === CONTENT + 'index.html');
    if (f) return f;
    await new Promise((r) => setTimeout(r, 100));
  }
  throw new Error('no app frame');
};

test('S06/S01: the API is found two frames up, behind a frame of another origin, and through the opener', async () => {
  // two levels: player (API) > wrapper > package
  const nested = await openNested({
    [LMS + '/mod/scorm/player2.php']: withMock('<iframe src="/mod/scorm/wrapper.php"></iframe>'),
    [LMS + '/mod/scorm/wrapper.php']: page('<iframe src="' + CONTENT + 'index.html"></iframe>'),
  }, LMS + '/mod/scorm/player2.php', appFrame);
  assert.deepEqual(lmsCalls(await nested.page.evaluate(() => window.__lmsCalls)), START);
  await nested.context.close();

  // a frame of another origin between the package and the API: not readable, skipped without error
  const locked = await openNested({
    [LMS + '/mod/scorm/player3.php']: withMock('<iframe src="' + OTHER + '/zwischen.html"></iframe>'),
    [OTHER + '/zwischen.html']: page('<iframe src="' + CONTENT + 'index.html"></iframe>'),
  }, LMS + '/mod/scorm/player3.php', appFrame);
  assert.deepEqual(lmsCalls(await locked.page.evaluate(() => window.__lmsCalls)), START);
  assert.deepEqual(locked.errors, []);
  await locked.context.close();

  // the package in a window of its own, opened by the player (the API is in the opener)
  const ctx = await openContext(browser, { extraRoutes: { [LMS + '/mod/scorm/opener.php']: withMock('<button id="go" onclick="window.open(\'' + CONTENT + 'index.html\', \'scorm\')">Start</button>') } });
  const opener = await ctx.context.newPage();
  await opener.goto(LMS + '/mod/scorm/opener.php');
  const [popup] = await Promise.all([ctx.context.waitForEvent('page'), opener.click('#go')]);
  await popup.waitForFunction(() => document.getElementById('docName')?.textContent === 'index.html');
  assert.deepEqual(lmsCalls(await opener.evaluate(() => window.__lmsCalls)), START);
  assert.equal(await popup.textContent('#lmsState'), 'Lernplattform verbunden');
  // closing the window without finishing: no completion
  await popup.close({ runBeforeUnload: false });
  await opener.waitForFunction(() => window.__lmsData.state === 'finished');
  assert.equal(await opener.evaluate(() => window.__lmsData.committed['cmi.core.lesson_status']), 'incomplete');
  await ctx.context.close();

  // a top window of another origin around the player: the API in the player is still found
  const framed = await openNested({
    [OTHER + '/kurs.html']: page('<iframe src="' + LMS + '/mod/scorm/player.php?a=3&scoid=7&opts=%7B%7D"></iframe>'),
  }, OTHER + '/kurs.html', appFrame);
  const player = framed.page.frames().find((f) => f.url().startsWith(LMS + '/mod/scorm/player.php'));
  assert.deepEqual(lmsCalls(await player.evaluate(() => window.__lmsCalls)), START);
  assert.deepEqual(framed.errors, []);
  await framed.context.close();
});
