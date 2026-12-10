// Unit tests of the modules without DOM (markup-ninja-web). They import the BUILT package (dist/package), which
// holds the same files as the SCORM ZIP; run `node tools/build.mjs` first.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { zipSync, strToU8 } from '../../media/vendor/fflate/browser.js';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const PKG = path.join(ROOT, 'dist', 'package', 'js');
const { resolveAddress, relativeAddress, cleanPath, kindOf } = await import(path.join(PKG, 'paths.js'));
const { cssLoads } = await import(path.join(PKG, 'css-check.js'));
const { readProjectZip, writeProjectZip, exportProjectZip } = await import(path.join(PKG, 'project-zip.js'));
const { createProjectStore, LIMITS } = await import(path.join(PKG, 'project-store.js'));
const { createScorm, findApi } = await import(path.join(PKG, 'scorm12.js'));

const u8 = (s) => strToU8(s);
const PNG = Uint8Array.of(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 0);
const PAGE = '<!DOCTYPE html><html><head><title>x</title></head><body><p>x</p></body></html>';
const zip = (files) => zipSync(Object.fromEntries(Object.entries(files).map(([k, v]) => [k, typeof v === 'string' ? u8(v) : v])));
const urls = { create: () => 'blob:test/' + Math.random(), revoke: () => {} };

test('P05/U03: addresses resolve from the page, each %-sequence decoded once', () => {
  assert.deepEqual(resolveAddress('bilder/erde.png', 'index.html'), { type: 'file', path: 'bilder/erde.png', fragment: '' });
  assert.deepEqual(resolveAddress('../bilder/erde.png', 'seiten/a.html'), { type: 'file', path: 'bilder/erde.png', fragment: '' });
  assert.equal(resolveAddress('../../x.png', 'seiten/a.html').kind, 'outside');
  assert.equal(resolveAddress('%2e%2e/%2e%2e/x.png', 'seiten/a.html').kind, 'outside');
  assert.equal(resolveAddress('seiten/kräuter%20und%20tee.html#giessen', 'index.html').path, 'seiten/kräuter und tee.html');
  assert.equal(resolveAddress('seiten/kräuter%20und%20tee.html#giessen', 'index.html').fragment, 'giessen');
  assert.equal(resolveAddress('seiten/über uns.html', 'index.html').path, 'seiten/über uns.html');
  assert.equal(resolveAddress('seiten/%C3%BCber%20uns.html', 'index.html').path, 'seiten/über uns.html');
  assert.equal(resolveAddress('a%2520b.png', 'index.html').path, 'a%20b.png', 'decoded once only');
  assert.equal(resolveAddress('u\u0308ber.html', 'index.html').path, 'über.html', 'NFC');
  assert.equal(resolveAddress('a%2Fb.png', 'index.html').type, 'other');
  assert.deepEqual(resolveAddress('#phasen', 'seiten/mond.html'), { type: 'fragment', fragment: 'phasen' });
  assert.equal(resolveAddress('', 'index.html').type, 'empty');
  assert.equal(resolveAddress('/bilder/x.png', 'index.html').kind, 'root');
  assert.equal(resolveAddress('bilder\\x.png', 'index.html').kind, 'backslash');
  assert.equal(resolveAddress('C:\\Schule\\x.png', 'index.html').kind, 'disk');
  assert.equal(resolveAddress('https://www.esa.int/', 'index.html').type, 'external');
  assert.equal(resolveAddress('//example.org/a', 'index.html').url, 'https://example.org/a');
  assert.equal(resolveAddress('javascript:alert(1)', 'index.html').type, 'other');
  assert.equal(resolveAddress('mailto:a@example.org', 'index.html').type, 'mail');
  assert.equal(resolveAddress('seiten/', 'index.html').path, 'seiten/index.html');
  // no case correction: the path is returned as written
  assert.equal(resolveAddress('Bilder/Erde.PNG', 'index.html').path, 'Bilder/Erde.PNG');
});

test('relative addresses written by the editor', () => {
  assert.equal(relativeAddress('index.html', 'bilder/erde.png'), 'bilder/erde.png');
  assert.equal(relativeAddress('seiten/a.html', 'bilder/erde.png'), '../bilder/erde.png');
  assert.equal(relativeAddress('seiten/a.html', 'seiten/b.html'), 'b.html');
  assert.equal(relativeAddress('a/b/c.html', 'index.html'), '../../index.html');
  assert.equal(relativeAddress('index.html', 'bilder/mein bild#1.png'), 'bilder/mein%20bild%231.png');
  assert.equal(relativeAddress('index.html', 'bilder/kürbis.png'), 'bilder/kürbis.png');
  for (const [from, to] of [['seiten/x.html', 'bilder/a b.png'], ['a/b/c.html', 'a/d/e f#.html'], ['index.html', 'seiten/über uns.html']]) {
    assert.equal(resolveAddress(relativeAddress(from, to), from).path, to, 'round trip ' + to);
  }
});

test('cleanPath refuses names that leave the project or that systems do not accept', () => {
  assert.equal(cleanPath('a/b.html').path, 'a/b.html');
  for (const bad of ['../a.html', 'a/../b.html', '/a.html', 'C:/a.html', 'a//b.html', 'a/./b.html', 'a:b.html', 'a/b?.html', 'a/b.html ', 'a /b.html', 'a./b.html', 'a\u0001.html']) assert.ok(cleanPath(bad).error, bad);
  assert.equal(kindOf('x.HTM'), 'page');
  assert.equal(kindOf('x.svg'), '');
  // bidirectional formatting controls are refused (they make a shown name read differently); RTL letters are not
  for (const c of ['\u202e', '\u202a', '\u202d', '\u2066', '\u2067', '\u2068', '\u2069', '\u200e', '\u200f', '\u061c']) {
    assert.ok(cleanPath('bild' + c + 'lmth.html').error, 'U+' + c.codePointAt(0).toString(16));
    assert.ok(cleanPath('ordner' + c + '/a.html').error, 'folder with U+' + c.codePointAt(0).toString(16));
  }
  assert.equal(cleanPath('صفحة/שלום.html').path, 'صفحة/שלום.html');
});

test('a picture name with bidirectional formatting controls is cleaned before it is shown', () => {
  const store = createProjectStore('t', readProjectZip(zip({ 'index.html': PAGE })).files, urls);
  const r = store.addPicture('katze\u202egnp.png', PNG);
  assert.equal(r.path, 'bilder/katze_gnp.png');
  assert.equal(/[\u202a-\u202e\u2066-\u2069\u200e\u200f\u061c]/.test(r.path), false);
});

test("Moodle's documented web server rules: the patterns, and no package path matches them", async () => {
  const { MOODLE_DENIED } = await import('../../tools/moodle-rules.mjs');
  for (const p of ['/x/vendor/a.js', '/x/node_modules/a.js', '/composer.json', '/x/readme.md', '/x/README', '/x/upgrade.txt',
    '/x/UPGRADING.md', '/x/UPGRADING-CURRENT.md', '/db/install.xml', '/x/install.xml', '/x/moodle_readme.txt', '/x/fixtures/a',
    '/x/behat/a', '/phpunit.xml', '/x/a.lock', '/environment.xml', '/x/.git/config', '/x/.hidden']) assert.ok(MOODLE_DENIED.test(p), p);
  const pkg = path.join(ROOT, 'dist', 'package');
  const walk = (d) => fs.readdirSync(d, { withFileTypes: true }).flatMap((e) => (e.isDirectory() ? walk(path.join(d, e.name)) : [path.join(d, e.name)]));
  const names = walk(pkg).map((f) => '/pluginfile.php/1/mod_scorm/content/1/' + path.relative(pkg, f).split(path.sep).join('/'));
  assert.ok(names.length > 30);
  assert.deepEqual(names.filter((n) => MOODLE_DENIED.test(n)), []);
});

test('CSS check finds loading rules by syntax, not by plain text', () => {
  assert.deepEqual(cssLoads('body { color: red; }'), []);
  assert.deepEqual(cssLoads('/* url(x.png) @import */ a::after { content: "url(x) @import"; }'), []);
  assert.equal(cssLoads('body { background: url(x.png) }')[0].name, 'url()');
  assert.equal(cssLoads('body { background: URL( "x.png" ) }')[0].name, 'url()');
  assert.equal(cssLoads('body { background: u\\72l(x.png) }')[0].name, 'url()');
  assert.equal(cssLoads('@import "a.css";')[0].name, '@import');
  assert.equal(cssLoads('@IMPORT url(a.css);')[0].name, '@import');
  assert.equal(cssLoads('@font-face { font-family: x; }')[0].name, '@font-face');
  assert.equal(cssLoads('a { background-image: image-set("a.png" 1x) }')[0].name, 'image-set()');
  assert.deepEqual(cssLoads('.url { color: red } #url { x: y } .curl(x) {}'), [], 'url as part of another name or as a class is no function');
});

test('ZIP import: a valid project, platform files ignored, one folder around it accepted', () => {
  const r = readProjectZip(zip({ 'index.html': PAGE, 'css/a.css': 'p{color:red}', 'bilder/x.png': PNG, '__MACOSX/._x': 'junk', 'bilder/.DS_Store': 'junk', 'Thumbs.db': 'junk' }));
  assert.ok(r.ok, r.message);
  assert.deepEqual(r.files.map((f) => f.path).sort(), ['bilder/x.png', 'css/a.css', 'index.html']);
  const w = readProjectZip(zip({ 'mein projekt/index.html': PAGE, 'mein projekt/b.html': PAGE }));
  assert.ok(w.ok);
  assert.equal(w.root, 'mein projekt');
  assert.deepEqual(w.files.map((f) => f.path).sort(), ['b.html', 'index.html']);
});

test('Z04: ZIP import refuses broken, unsupported, unsafe and too large projects with a German reason', () => {
  const cases = [
    [u8('nope'), /keine ZIP-Datei/],
    [zip({ 'a.html': PAGE }), /index\.html/],
    [zip({ 'index.html': PAGE, 'script.js': 'x' }), /script\.js.*gehört nicht/],
    [zip({ 'index.html': PAGE, 'bilder/x.svg': '<svg/>' }), /x\.svg/],
    [zip({ 'index.html': PAGE, '../böse.html': PAGE }), /\.\./],
    [zip({ 'index.html': PAGE, 'A.html': PAGE, 'a.html': PAGE }), /Groß- und Kleinschreibung/],
    [zip({ 'index.html': PAGE, 'bilder/x.png': u8('not a png') }), /kein Bild/],
    [zip({ 'index.html': PAGE, 'bilder/x.jpg': PNG }), /falsche Endung/],
    [zip({ 'index.html': PAGE, 'css/a.css': 'a{background:url(x.png)}' }), /url\(\)/],
    [zip({ 'index.html': Uint8Array.of(0xc3, 0x28) }), /UTF-8/],
    [zip({ 'index.html': Uint8Array.of(0xff, 0xfe, 0x3c, 0) }), /UTF-16/],
    [zip({ 'index.html': new Uint8Array(LIMITS.textBytes + 1).fill(0x61) }), /größer als 1 MB/],
    [zip(Object.fromEntries([['index.html', PAGE], ...Array.from({ length: 50 }, (_, i) => ['p' + i + '.html', PAGE])])), /höchstens 50/],
  ];
  for (const [bytes, re] of cases) {
    const r = readProjectZip(bytes);
    assert.equal(r.ok, false, String(re));
    assert.match(r.message, re);
  }
  // a truncated archive
  const good = zip({ 'index.html': PAGE + 'x'.repeat(5000) });
  assert.equal(readProjectZip(good.subarray(0, good.length - 40)).ok, false);
  assert.equal(readProjectZip(good.subarray(0, good.length - 300)).ok, false);
});

test('Z04: the size limits hold while decompressing, also against a wrong size in the archive', () => {
  const big = new Uint8Array(LIMITS.textBytes * 3).fill(0x61);   // compresses to a few kB
  const z = zip({ 'index.html': PAGE, 'b.html': big });
  // claim a small size in the local header and central directory: the check must count the real bytes
  const view = new DataView(z.buffer, z.byteOffset, z.byteLength);
  for (let i = 0; i < z.length - 4; i++) {
    const sig = view.getUint32(i, true);
    if (sig === 0x04034b50 && new TextDecoder().decode(z.subarray(i + 30, i + 30 + view.getUint16(i + 26, true))) === 'b.html') view.setUint32(i + 22, 100, true);
    if (sig === 0x02014b50 && new TextDecoder().decode(z.subarray(i + 46, i + 46 + view.getUint16(i + 28, true))) === 'b.html') view.setUint32(i + 24, 100, true);
  }
  const r = readProjectZip(z);
  assert.equal(r.ok, false);
  assert.match(r.message, /b\.html.*größer als 1 MB/);
});

test('Z02/Z03: export keeps unchanged files byte for byte (BOM, CRLF, CSS, pictures) and writes changed pages in UTF-8', () => {
  const bomCrlf = Uint8Array.from([0xef, 0xbb, 0xbf, ...u8('<!DOCTYPE html>\r\n<html>\r\n<body>\r\n<p>Grüße</p>\r\n</body>\r\n</html>\r\n')]);
  const css = u8('p {\r\n  color: red;\r\n}\r\n');
  const r = readProjectZip(zip({ 'index.html': bomCrlf, 'css/a.css': css, 'bilder/x.png': PNG, 'b.html': PAGE }));
  assert.ok(r.ok);
  const store = createProjectStore('t', r.files, urls);
  assert.equal(store.page('index.html').bom, true);
  assert.equal(store.page('index.html').raw.includes('\r\n'), true);
  store.setPage('b.html', PAGE.replace('<p>x</p>', '<p>neu</p>'));
  const back = readProjectZip(writeProjectZip(store.exportEntries()));
  assert.ok(back.ok);
  const get = (p) => back.files.find((f) => f.path === p).bytes;
  assert.deepEqual(get('index.html'), bomCrlf);
  assert.deepEqual(get('css/a.css'), css);
  assert.deepEqual(get('bilder/x.png'), PNG);
  assert.match(new TextDecoder().decode(get('b.html')), /<p>neu<\/p>/);
  // a page changed and changed back counts as unchanged: original bytes again
  store.setPage('index.html', store.page('index.html').raw + 'x');
  store.setPage('index.html', store.page('index.html').raw.slice(0, -1));
  assert.deepEqual(store.exportEntries().find((e) => e.path === 'index.html').bytes, bomCrlf);
});

test('P08: pictures of the same name are never replaced', () => {
  const r = readProjectZip(zip({ 'index.html': PAGE }));
  const store = createProjectStore('t', r.files, urls);
  const other = Uint8Array.from([...PNG, 1]);
  assert.deepEqual(store.addPicture('katze.png', PNG), { path: 'bilder/katze.png', reused: false, renamed: false });
  assert.deepEqual(store.addPicture('katze.png', PNG), { path: 'bilder/katze.png', reused: true, renamed: false });
  assert.deepEqual(store.addPicture('katze.png', other), { path: 'bilder/katze-2.png', reused: false, renamed: true });
  assert.deepEqual(store.addPicture('Katze.PNG', Uint8Array.from([...PNG, 2])), { path: 'bilder/Katze-3.png', reused: false, renamed: true }, 'katze-2.png is taken regardless of case');
  assert.equal(store.addPicture('IMG_0001.HEIC', PNG).path, 'bilder/IMG_0001.png', 'the ending follows the real type');
  assert.throws(() => store.addPicture('x.png', u8('<svg/>')), /kein Bild/);
  assert.throws(() => store.addPicture('x.png', Uint8Array.from({ length: LIMITS.pictureBytes + 1 }, (_, i) => (i < 8 ? PNG[i] : 0))), /5 MB/);
  assert.ok(store.unexported);
});

// a picture of `n` bytes: a PNG signature, then bytes that do not compress
const bigPng = (n, seed) => { const b = new Uint8Array(n); let x = seed * 2654435761 >>> 0; for (let i = 0; i < n; i++) { x = (x * 1664525 + 1013904223) >>> 0; b[i] = x >>> 24; } b.set(PNG.subarray(0, 8)); return b; };

test('P08/Z04: added pictures count with their real size; a download always stays within the import limit', () => {
  const store = createProjectStore('t', readProjectZip(zip({ 'index.html': PAGE })).files, urls);
  const before = store.totalBytes;
  store.addPicture('a.png', bigPng(4 * 1024 * 1024, 1));
  assert.equal(store.totalBytes, before + 4 * 1024 * 1024, 'a new picture counts with its bytes');
  store.addPicture('b.png', bigPng(4 * 1024 * 1024, 2));
  store.addPicture('c.png', bigPng(4 * 1024 * 1024, 3));
  store.addPicture('d.png', bigPng(4 * 1024 * 1024, 4));
  // a fifth picture: still below 30 MB of files, but the stored pictures would make the ZIP larger than 20 MB
  assert.throws(() => store.addPicture('e.png', bigPng(4 * 1024 * 1024, 5)), /größer als 20 MB/);
  assert.ok(store.zipBound <= LIMITS.zipBytes);
  const out = exportProjectZip(store.exportEntries());
  assert.equal(out.ok, true, out.message);
  assert.ok(out.bytes.length <= store.zipBound, 'the bound holds: ' + out.bytes.length + ' <= ' + store.zipBound);
  assert.equal(readProjectZip(out.bytes).ok, true, 'the download opens again');
  // an export that could not be opened again is reported (entries made directly, beyond what the store allows)
  const tooBig = exportProjectZip([{ path: 'index.html', kind: 'page', bytes: u8(PAGE) },
    ...[1, 2, 3, 4, 5].map((i) => ({ path: 'bilder/p' + i + '.png', kind: 'picture', bytes: bigPng(4.5 * 1024 * 1024, i) }))]);
  assert.equal(tooBig.ok, false);
  assert.match(tooBig.message, /größer als 20 MB/);
});

test('the export state: revision counts changes, only a created ZIP marks them exported', () => {
  const store = createProjectStore('t', readProjectZip(zip({ 'index.html': PAGE })).files, urls);
  assert.equal(store.unexported, false);
  store.setPage('index.html', PAGE + ' ');
  assert.equal(store.unexported, true);
  const rev = store.revision;
  store.markExported(rev);
  assert.equal(store.unexported, false);
  store.addPage('neu.html', PAGE);
  assert.equal(store.unexported, true);
  assert.throws(() => store.addPage('NEU.html', PAGE), /gibt es schon/);
});

// ---------------------------------------------------------------- SCORM 1.2 adapter with plain objects as windows

function fakeLms({ status = 'not attempted', fail = {} } = {}) {
  const calls = [];
  let st = 'new';
  const values = { 'cmi.core.lesson_status': status };
  const r = (name, v, err = '0') => { calls.push([name, v]); last = err; return v; };
  let last = '0';
  return {
    calls, values,
    api: {
      LMSInitialize: (p) => (p !== '' || st !== 'new' || fail.init ? r('LMSInitialize', 'false', '101') : ((st = 'run'), r('LMSInitialize', 'true'))),
      LMSGetValue: (k) => {
        if (fail.getThrows) { calls.push(['LMSGetValue:' + k, 'threw']); throw new Error('API not ready'); }
        return fail.get ? r('LMSGetValue:' + k, '', '101') : r('LMSGetValue:' + k, st === 'run' ? values[k] ?? '' : '');
      },
      LMSSetValue: (k, v) => (fail.set ? r('LMSSetValue', 'false', '101') : ((values[k] = v), r('LMSSetValue:' + k + '=' + v, 'true'))),
      LMSCommit: () => (fail.commit ? r('LMSCommit', 'false', '391') : r('LMSCommit', 'true')),
      LMSFinish: () => (fail.finish ? ((st = 'done'), r('LMSFinish', 'false', '101')) : ((st = 'done'), r('LMSFinish', 'true'))),
      LMSGetLastError: () => { if (fail.errorThrows) throw new Error('API not ready'); return last; },
      LMSGetErrorString: (c) => 'Fehler ' + c,
      LMSGetDiagnostic: () => '',
    },
  };
}
const win = (props = {}) => { const w = { ...props }; if (!('parent' in w)) w.parent = w; return w; };

test('S01/S03: findApi climbs parents and openers without loops; start sets incomplete only for a new attempt', () => {
  const lms = fakeLms();
  const top = win({ API: lms.api });
  const mid = win({ parent: top });
  const inner = win({ parent: mid });
  assert.equal(findApi(inner), lms.api);
  // a parent of another origin throws on access: it is skipped, no endless loop
  const locked = { get API() { throw new Error('SecurityError'); } };
  locked.parent = locked;
  assert.equal(findApi(win({ parent: locked })), null);
  assert.equal(findApi(win({ opener: win({ API: lms.api }) })), lms.api);
  const s = createScorm(inner);
  assert.deepEqual(s.start(), { ok: true, status: 'incomplete' });
  assert.equal(lms.values['cmi.core.lesson_status'], 'incomplete');
  assert.deepEqual(s.start(), { ok: true, status: 'incomplete' }, 'a second start does not initialize again');
  assert.equal(lms.calls.filter((c) => c[0] === 'LMSInitialize').length, 1);
  const done = fakeLms({ status: 'completed' });
  const s2 = createScorm(win({ API: done.api }));
  assert.equal(s2.start().status, 'completed');
  assert.equal(done.calls.some((c) => c[0].startsWith('LMSSetValue')), false, 'a completed attempt is not reset');
});

test('S03: a status that cannot be read is never overwritten (a completed attempt stays completed)', () => {
  const lms = fakeLms({ status: 'completed', fail: { get: true } });
  const s = createScorm(win({ API: lms.api }));
  const r = s.start();
  assert.equal(r.ok, true);
  assert.equal(r.status, '');
  assert.equal(s.problem.code, '101');
  assert.equal(lms.calls.some((c) => c[0].startsWith('LMSSetValue') || c[0] === 'LMSCommit'), false, 'nothing is written');
  assert.equal(lms.values['cmi.core.lesson_status'], 'completed');
  // a temporarily failing API: the read throws, and the error check throws or claims "0" (review round 2)
  for (const fail of [{ getThrows: true, errorThrows: true }, { getThrows: true }, { get: false, errorThrows: true }]) {
    const broken = fakeLms({ status: 'completed', fail });
    const sb = createScorm(win({ API: broken.api }));
    assert.equal(sb.start().status, '', JSON.stringify(fail));
    assert.equal(broken.calls.some((c) => c[0].startsWith('LMSSetValue') || c[0] === 'LMSCommit'), false, 'nothing is written: ' + JSON.stringify(fail));
    assert.equal(broken.values['cmi.core.lesson_status'], 'completed');
  }
  // a value that is no SCORM 1.2 status (for example "false" from a broken API) is unknown too
  const odd = fakeLms({ status: 'false' });
  createScorm(win({ API: odd.api })).start();
  assert.equal(odd.calls.some((c) => c[0].startsWith('LMSSetValue')), false);
});

test('Z04: typed text and new pages keep the project within both limits; shrinking always works', () => {
  const files = readProjectZip(zip({ 'index.html': PAGE })).files;
  const store = createProjectStore('t', files, urls);
  for (let i = 1; i <= 4; i++) store.addPicture('p' + i + '.png', bigPng(4 * 1024 * 1024, i));
  store.addPicture('p5.png', bigPng(LIMITS.zipBytes - store.zipBound - 800 * 1024, 5));
  // random text barely deflates, so the bound counts it at full size
  const text = (n) => PAGE.replace('<p>x</p>', '<p>' + Array.from({ length: n }, (_, i) => String.fromCharCode(97 + ((i * 7919) % 26))).join('') + '</p>');
  const room = LIMITS.zipBytes - store.zipBound;
  assert.ok(room > 0 && room < 1024 * 1024, 'less than one page of room left: ' + room);
  assert.throws(() => store.setPage('index.html', text(room + 100)), /größer als 20 MB/);
  assert.equal(store.page('index.html').raw, PAGE, 'the refused text is not taken');
  assert.throws(() => store.addPage('neu.html', text(room + 100)), /größer als 20 MB/);
  assert.equal(store.has('neu.html'), false);
  store.setPage('index.html', text(Math.floor(room / 2)));
  assert.ok(store.zipBound <= LIMITS.zipBytes);
  store.setPage('index.html', PAGE.replace('x</p>', 'y</p>'));
  const out = exportProjectZip(store.exportEntries());
  assert.equal(out.ok, true, out.message);
});

test('S04/S05: "false" is failure; a failed commit reports nothing; LMSFinish is tried once', () => {
  assert.equal(createScorm(win({})).start().reason, 'none');
  const noInit = createScorm(win({ API: fakeLms({ fail: { init: true } }).api }));
  assert.equal(noInit.start().ok, false);
  assert.equal(noInit.state, 'failed');
  const commit = fakeLms({ fail: { commit: true } });
  const s = createScorm(win({ API: commit.api }));
  s.start();
  const r = s.complete();
  assert.equal(r.ok, false);
  assert.equal(r.reason, 'commit');
  assert.equal(r.problem.code, '391');
  assert.equal(commit.calls.some((c) => c[0] === 'LMSFinish'), false);
  const fin = fakeLms({ fail: { finish: true } });
  const s3 = createScorm(win({ API: fin.api }));
  s3.start();
  assert.equal(s3.complete().reason, 'finish');
  assert.equal(s3.complete().ok, false);
  assert.equal(fin.calls.filter((c) => c[0] === 'LMSFinish').length, 1);
  assert.equal(s3.leave(), false);
  assert.equal(fin.calls.filter((c) => c[0] === 'LMSFinish').length, 1);
});
