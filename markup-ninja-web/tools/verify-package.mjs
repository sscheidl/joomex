// Checks the built packages of markup-ninja-web (run after tools/build.mjs). Exit code 0: every check passed.
//
//   node tools/verify-package.mjs            checks dist/ as it is
//   node tools/verify-package.mjs --rebuild  also builds a second time and compares the bytes (reproducible build)
//
// What is checked in the SCORM ZIP: imsmanifest.xml at the root and well-formed, SCORM 1.2 with exactly one SCO,
// the manifest's file list equal to the ZIP's entries, no folder around the package, only allowed file types, UTF-8
// text without BOM, every ES module import relative and present, no root-absolute or internet address loaded by
// the app, no fixed host of the Windows app, no browser storage or file-system API, a content policy in every page
// and sandboxed frames without scripts, the practice project and the sample project pass the app's own import
// checks, and SHA256SUMS matches.
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { pathToFileURL } from 'node:url';
import { unzipSync } from '../media/vendor/fflate/browser.js';
import { ROOT, VERSION, build } from './build.mjs';
import { MOODLE_DENIED } from './moodle-rules.mjs';

const DIST = path.join(ROOT, 'dist');
const SCORM = `markup-ninja-scorm-${VERSION}.zip`;
const SAMPLE = `markup-ninja-beispielprojekt-${VERSION}.zip`;
const sha256 = (b) => crypto.createHash('sha256').update(b).digest('hex');
const failures = [];
let checks = 0;
const check = (ok, what) => { checks++; if (!ok) failures.push(what); return ok; };
const utf8 = new TextDecoder('utf-8', { fatal: true });

// ---------------------------------------------------------------- a small XML well-formedness check

function wellFormed(text) {
  if (!text.startsWith('<?xml version="1.0" encoding="UTF-8"?>')) return 'no XML declaration';
  const stack = [];
  const re = /<!--[\s\S]*?-->|<\?[\s\S]*?\?>|<(\/?)([A-Za-z_][\w:.-]*)((?:\s+[A-Za-z_][\w:.-]*\s*=\s*(?:"[^"<]*"|'[^'<]*'))*)\s*(\/?)>|<|&(?!(?:amp|lt|gt|quot|apos|#\d+|#x[0-9a-f]+);)/gi;
  let m, roots = 0;
  while ((m = re.exec(text))) {
    if (m[0] === '<') return 'stray "<" at ' + m.index;
    if (m[0].startsWith('&')) return 'bad entity at ' + m.index;
    if (!m[2]) continue;
    const attrs = [...m[3].matchAll(/([A-Za-z_][\w:.-]*)\s*=/g)].map((a) => a[1]);
    if (new Set(attrs).size !== attrs.length) return 'repeated attribute in <' + m[2] + '>';
    if (m[1]) { if (stack.pop() !== m[2]) return 'unbalanced </' + m[2] + '>'; }
    else if (!m[4]) { if (!stack.length) roots++; stack.push(m[2]); }
    else if (!stack.length) roots++;
  }
  if (stack.length) return 'unclosed <' + stack.at(-1) + '>';
  return roots === 1 ? '' : 'not exactly one root element';
}

// ---------------------------------------------------------------- the SCORM package

const ALLOWED = /\.(html|css|js|svg|xml|txt)$|^lib\/fflate\/LICENSE$/;

function verifyScorm(bytes) {
  const entries = unzipSync(bytes);
  const names = Object.keys(entries);
  check(names.every((n) => !n.endsWith('/')), 'SCORM ZIP: holds folder entries');
  check(names.includes('imsmanifest.xml'), 'SCORM ZIP: imsmanifest.xml is not at the root');
  check(names.includes('index.html'), 'SCORM ZIP: index.html is not at the root');
  check(!names.some((n) => n.startsWith('/') || n.includes('\\') || n.split('/').some((s) => s === '..' || s === '.' || !s)), 'SCORM ZIP: an entry name is not a plain relative path');
  check(new Set(names.map((n) => n.toLowerCase())).size === names.length, 'SCORM ZIP: names differ only in case');
  for (const n of names) check(ALLOWED.test(n), 'SCORM ZIP: file type not allowed: ' + n);
  // Moodle's recommended web server rules (nginx and Apache examples in Moodle's documentation) refuse every address
  // that matches these patterns, also inside pluginfile.php: such a file would not load in Moodle or Mebis.
  for (const n of names) check(!MOODLE_DENIED.test('/' + n), 'SCORM ZIP: refused by Moodle\'s web server rules: ' + n);

  const text = {};
  for (const n of names) {
    try { text[n] = utf8.decode(entries[n]); } catch { check(false, 'not UTF-8: ' + n); continue; }
    check(!text[n].startsWith('﻿'), 'starts with a BOM: ' + n);
  }

  // manifest
  const mf = text['imsmanifest.xml'] || '';
  const bad = wellFormed(mf);
  check(!bad, 'imsmanifest.xml is not well-formed: ' + bad);
  check(/<schema>ADL SCORM<\/schema>/.test(mf) && /<schemaversion>1\.2<\/schemaversion>/.test(mf), 'imsmanifest.xml: not marked as SCORM 1.2');
  check(/xmlns="http:\/\/www\.imsproject\.org\/xsd\/imscp_rootv1p1p2"/.test(mf) && /xmlns:adlcp="http:\/\/www\.adlnet\.org\/xsd\/adlcp_rootv1p2"/.test(mf), 'imsmanifest.xml: SCORM 1.2 namespaces missing');
  check(!/schemaLocation/.test(mf), 'imsmanifest.xml: names schema files that are not in the package');
  const scos = [...mf.matchAll(/<resource\b[^>]*adlcp:scormtype="sco"[^>]*>/g)];
  check(scos.length === 1, 'imsmanifest.xml: not exactly one SCO');
  check(scos.length === 1 && /href="index\.html"/.test(scos[0][0]), 'imsmanifest.xml: the SCO does not start at index.html');
  const items = [...mf.matchAll(/<item\b[^>]*identifierref="([^"]+)"/g)].map((m) => m[1]);
  check(items.length === 1 && new RegExp('identifier="' + items[0] + '"').test(mf), 'imsmanifest.xml: the item does not point to the resource');
  const listed = [...mf.matchAll(/<file href="([^"]+)"\/>/g)].map((m) => m[1].replace(/&amp;/g, '&'));
  const expected = names.filter((n) => n !== 'imsmanifest.xml').sort();
  check(JSON.stringify([...listed].sort()) === JSON.stringify(expected), 'imsmanifest.xml: file list differs from the ZIP: ' +
    JSON.stringify({ notListed: expected.filter((n) => !listed.includes(n)), notInZip: listed.filter((n) => !expected.includes(n)) }));
  check(!/(lesson_status|mastery|prerequisites|maxtimeallowed|timelimitaction|datafromlms)/.test(mf), 'imsmanifest.xml: holds grading or sequencing data');

  // module imports: relative and present
  for (const n of names.filter((x) => x.endsWith('.js'))) {
    for (const m of text[n].matchAll(/(?:^|[;\n])\s*(?:import|export)\s[^'"]*?from\s*['"]([^'"]+)['"]|(?:^|[;\n])\s*import\s*['"]([^'"]+)['"]|\bimport\(\s*['"]([^'"]+)['"]/g)) {
      const spec = m[1] || m[2] || m[3];
      if (!check(/^\.\.?\//.test(spec), n + ': import not relative: ' + spec)) continue;
      const target = path.posix.normalize(path.posix.join(path.posix.dirname(n), spec));
      check(names.includes(target), n + ': import not in the package: ' + spec);
    }
  }
  // what pages load
  for (const n of names.filter((x) => x.endsWith('.html'))) {
    const t = text[n];
    for (const m of t.matchAll(/\s(?:src|href)\s*=\s*"([^"]*)"/g)) {
      const a = m[1];
      if (a.startsWith('#') || a.startsWith('data:')) continue;
      check(!/^[a-z][a-z0-9+.-]*:/i.test(a) && !a.startsWith('//'), n + ': loads an absolute address: ' + a);
      check(!a.startsWith('/'), n + ': root-absolute address: ' + a);
      if (/^[a-z][a-z0-9+.-]*:|^\/|^#/i.test(a)) continue;
      const target = path.posix.normalize(path.posix.join(path.posix.dirname(n), a.split('#')[0]));
      check(names.includes(target), n + ': address not in the package: ' + a);
    }
    const csp = t.match(/<meta http-equiv="Content-Security-Policy" content="([^"]+)"/);
    if (check(!!csp, n + ': no content security policy')) {
      const c = csp[1];
      check(/default-src 'none'/.test(c) && /connect-src 'none'/.test(c) && /object-src 'none'/.test(c), n + ': content security policy is not closed: ' + c);
      if (n !== 'index.html') check(/script-src 'none'/.test(c), n + ': a page frame allows scripts');
      else check(/script-src 'self'(;|$)/.test(c), n + ': scripts from other places than the package');
    }
    for (const f of t.matchAll(/<iframe\b[^>]*>/g)) {
      const sb = f[0].match(/sandbox="([^"]*)"/);
      check(!!sb && !/allow-scripts/.test(sb[1]), n + ': a frame without sandbox or with scripts: ' + f[0]);
    }
    check(!/<script\b(?![^>]*type="module")[^>]*src=/.test(t) || n === 'index.html', n + ': classic script');
    check(!/<script\b[^>]*>[^<]+<\/script>/.test(t), n + ': inline script');
  }
  for (const n of names.filter((x) => x.endsWith('.css'))) {
    check(!/url\(\s*['"]?(?:[a-z]+:|\/)/i.test(text[n].replace(/url\(\s*['"]?data:/gi, '')), n + ': CSS loads an absolute address');
    check(!/@import/i.test(text[n]), n + ': CSS @import');
  }
  // everything: no fixed hosts of the Windows app, no storage or file-system APIs, no network calls
  const FORBIDDEN = [
    [/app\.example|projekt\.example/, 'fixed host of the Windows app'],
    [/\blocalStorage\b|\bsessionStorage\b|\bindexedDB\b|document\.cookie/, 'browser storage'],
    [/showDirectoryPicker|showOpenFilePicker|showSaveFilePicker|serviceWorker/, 'file-system access or service worker'],
    [/\bfetch\s*\(|XMLHttpRequest|WebSocket|EventSource|sendBeacon/, 'network call'],
    [/chrome\.webview|window\.chrome\b/, 'WebView2 host bridge'],
    [/\beval\s*\(|new Function\s*\(/, 'code from text'],
  ];
  const code = (n, t) => (n.endsWith('.js') ? t.replace(/^\s*\/\/.*$/gm, '').replace(/\/\*[\s\S]*?\*\//g, '') : t);
  for (const n of names.filter((x) => /\.(js|html|css)$/.test(x) && !x.startsWith('vendor/'))) {
    for (const [re, what] of FORBIDDEN) check(!re.test(code(n, text[n])), n + ': ' + what);
  }
  // the pinned library: unchanged against dependencies.json
  const deps = JSON.parse(fs.readFileSync(path.join(ROOT, 'dependencies.json'), 'utf8'));
  for (const f of deps.fflate.files) check(sha256(entries['lib/fflate/' + (f.shipped_as || f.path)]) === f.sha256, 'lib/fflate/' + f.path + ': SHA-256 differs from dependencies.json');
  check(/MIT License/.test(text['LICENSE.txt'] || '') && /fflate/.test(text['THIRD-PARTY-NOTICES.txt'] || ''), 'licence texts missing');
  return { entries, text };
}

// ---------------------------------------------------------------- projects

async function verifyProject(label, bytes, want) {
  const { readProjectZip } = await import(pathToFileURL(path.join(DIST, 'package', 'js', 'project-zip.js')).href);
  const r = readProjectZip(bytes);
  if (!check(r.ok, label + ': refused by the import check: ' + r.message)) return;
  check(r.root === '', label + ': has a folder around the project');
  const paths = r.files.map((f) => f.path);
  const pages = paths.filter((p) => p.endsWith('.html')), pictures = paths.filter((p) => /\.(png|jpe?g|gif|webp)$/.test(p)), styles = paths.filter((p) => p.endsWith('.css'));
  check(pages.length >= 4, label + ': fewer than 4 pages');
  check(pages.some((p) => p.includes('/')), label + ': no page in a folder');
  check(pictures.length >= 2 && pictures.every((p) => p.startsWith('bilder/')), label + ': fewer than 2 pictures in bilder/');
  check(styles.length === 1, label + ': not exactly one CSS file');
  if (want) for (const p of want) check(paths.includes(p), label + ': missing ' + p);
  // every project address of every page leads to a file of the project (the samples hold no broken links)
  const { resolveAddress } = await import(pathToFileURL(path.join(DIST, 'package', 'js', 'paths.js')).href);
  const dec = new TextDecoder();
  for (const f of r.files.filter((x) => x.path.endsWith('.html'))) {
    const t = dec.decode(f.bytes);
    for (const m of t.matchAll(/\s(?:src|href)\s*=\s*"([^"]*)"/g)) {
      const a = resolveAddress(m[1], f.path);
      if (a.type === 'file') check(paths.includes(a.path), label + ': ' + f.path + ' points to a missing file: ' + m[1]);
      check(a.type !== 'problem' && a.type !== 'other', label + ': ' + f.path + ' has an unusable address: ' + m[1]);
      if (a.type === 'external') check(/<a\b[^>]*href="[^"]*"/.test(m[0]) || /^\s*href/.test(m[0]), label + ': loads from the internet: ' + m[1]);
    }
    check(!/<script|\son[a-z]+\s*=|<iframe|<form|http-equiv="refresh"/i.test(t), label + ': ' + f.path + ' holds scripts, handlers, frames, forms or a refresh');
  }
}

// ---------------------------------------------------------------- main

const rebuild = process.argv.includes('--rebuild');
const scormBytes = new Uint8Array(fs.readFileSync(path.join(DIST, SCORM)));
const sampleBytes = new Uint8Array(fs.readFileSync(path.join(DIST, SAMPLE)));
const { text } = verifyScorm(scormBytes);

const sample = (text['js/sample-project.js'] || '').match(/SAMPLE_PROJECT = '([A-Za-z0-9+/=]+)'/);
if (check(!!sample, 'js/sample-project.js: no practice project')) {
  await verifyProject('practice project Weltraum', new Uint8Array(Buffer.from(sample[1], 'base64')),
    ['index.html', 'seiten/sonne.html', 'seiten/mond.html', 'seiten/raketen.html', 'css/stil.css']);
}
await verifyProject('sample project Schulgarten', sampleBytes, ['index.html']);

const sums = fs.readFileSync(path.join(DIST, 'SHA256SUMS'), 'utf8');
check(sums.includes(sha256(scormBytes) + '  ' + SCORM) && sums.includes(sha256(sampleBytes) + '  ' + SAMPLE), 'SHA256SUMS does not match the ZIP files');

if (rebuild) {
  const again = build({ quiet: true });
  check(sha256(again.out[SCORM]) === sha256(scormBytes), 'a second build gives another SCORM ZIP');
  check(sha256(again.out[SAMPLE]) === sha256(sampleBytes), 'a second build gives another sample ZIP');
}

console.log(SCORM + '  sha256 ' + sha256(scormBytes) + '  ' + scormBytes.length + ' bytes');
console.log(SAMPLE + '  sha256 ' + sha256(sampleBytes) + '  ' + sampleBytes.length + ' bytes');
if (failures.length) {
  console.error(failures.length + ' of ' + checks + ' checks FAILED:\n  ' + failures.join('\n  '));
  process.exit(1);
}
console.log('verify-package: all ' + checks + ' checks passed' + (rebuild ? ' (reproducible build confirmed)' : ''));
