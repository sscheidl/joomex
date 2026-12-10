// Reading and writing a pupil's project as a plain ZIP (markup-ninja-web). The archive format and DEFLATE are done by
// the pinned library fflate (lib/fflate in the package, from media/vendor/fflate; see dependencies.json); this module only decides what may come in.
//
// A project ZIP holds HTML, CSS and picture files in relative paths and an index.html at its root. Platform files
// (__MACOSX/, .DS_Store, Thumbs.db, desktop.ini, AppleDouble "._" files) are ignored; any other file that does not
// belong to version 1 refuses the whole import with its name. The limits of LIMITS hold also while decompressing:
// a file stops being read as soon as it is larger than allowed. Nothing is taken over unless every check passed.
import { Unzip, UnzipInflate, zipSync } from '../lib/fflate/browser.js';
import { cleanPath, kindOf } from './paths.js';
import { LIMITS, decodeText, pictureType, EXT_TYPE } from './project-store.js';
import { cssLoads } from './css-check.js';

const MiB = (n) => (n / 1024 / 1024).toLocaleString('de-DE', { maximumFractionDigits: 1 }) + ' MB';

function ignored(name) {
  const segs = name.split('/');
  const last = segs[segs.length - 1];
  return segs[0] === '__MACOSX' || last === '.DS_Store' || last === 'Thumbs.db' || last.toLowerCase() === 'desktop.ini' || last.startsWith('._');
}

// A name from the archive: "/" only. A name not marked as UTF-8 is decoded as Latin-1 by the library; if its bytes are
// valid UTF-8 (as macOS writes them) it is read as UTF-8. Returns the name or null if it cannot be read.
function archiveName(name) {
  if (/[^\u0000-ÿ]/.test(name)) return name;
  const bytes = Uint8Array.from(name, (c) => c.charCodeAt(0));
  try { return new TextDecoder('utf-8', { fatal: true }).decode(bytes); } catch { return /[\u0080-\u009f]/.test(name) ? null : name; }
}

const fail = (message) => ({ ok: false, message });

// The number of entries named by the end record of the archive, or -1 if there is no end record (a cut-off download).
// 0xffff means a ZIP64 archive; then the number is not compared.
function endRecordCount(data) {
  for (let i = data.length - 22; i >= Math.max(0, data.length - 22 - 0xffff); i--) {
    if (data[i] === 0x50 && data[i + 1] === 0x4b && data[i + 2] === 0x05 && data[i + 3] === 0x06) return data[i + 10] | (data[i + 11] << 8);
  }
  return -1;
}

// Reads a project ZIP. Returns { ok: true, files: [{ path, bytes }], root } or { ok: false, message } (German).
export function readProjectZip(data) {
  if (!(data instanceof Uint8Array)) data = new Uint8Array(data);
  if (data.length > LIMITS.zipBytes) return fail('Die ZIP-Datei ist größer als ' + MiB(LIMITS.zipBytes) + '.');
  if (data.length < 22 || data[0] !== 0x50 || data[1] !== 0x4b) return fail('Die Datei ist keine ZIP-Datei.');
  const declared = endRecordCount(data);
  if (declared < 0) return fail('Die ZIP-Datei ist beschädigt oder unvollständig.');
  const found = [];
  let problem = null, total = 0, entries = 0;
  const stop = (message) => { if (!problem) problem = message; };
  try {
    const unzip = new Unzip((file) => {
      if (problem) return;
      if (++entries > 1000) { stop('Die ZIP-Datei enthält zu viele Einträge.'); return; }
      const raw = archiveName(file.name.replace(/\\/g, '/'));
      if (raw === null) { stop('Ein Dateiname in der ZIP-Datei lässt sich nicht lesen. Packe das Projekt mit einem anderen Programm neu.'); return; }
      if (raw.endsWith('/') || ignored(raw)) return;          // folders and platform files: not read at all
      const c = cleanPath(raw);
      if (c.error) { stop('„' + raw + '“: ' + c.error); return; }
      const kind = kindOf(c.path);
      if (!kind) { stop('„' + c.path + '“ gehört nicht zu einem Projekt. Erlaubt sind HTML-, CSS- und Bilddateien (PNG, JPEG, GIF, WebP).'); return; }
      if (file.compression !== 0 && file.compression !== 8) { stop('„' + c.path + '“ ist mit einem Verfahren gepackt, das der Editor nicht kennt.'); return; }
      const cap = kind === 'picture' ? LIMITS.pictureBytes : LIMITS.textBytes;
      if (file.originalSize > cap) { stop('„' + c.path + '“ ist größer als ' + MiB(cap) + '.'); return; }
      const chunks = [];
      let size = 0;
      const entry = { path: c.path, kind, chunks, done: false };
      found.push(entry);
      if (found.length > LIMITS.files) { stop('Ein Projekt darf höchstens ' + LIMITS.files + ' Dateien haben.'); return; }
      file.ondata = (err, chunk, final) => {
        if (problem) return;
        if (err) { stop('„' + c.path + '“ ist in der ZIP-Datei beschädigt.'); return; }
        size += chunk.length;
        total += chunk.length;
        if (size > cap) { stop('„' + c.path + '“ ist größer als ' + MiB(cap) + '.'); file.terminate(); return; }
        if (total > LIMITS.totalBytes) { stop('Das Projekt ist entpackt größer als ' + MiB(LIMITS.totalBytes) + '.'); file.terminate(); return; }
        if (chunk.length) chunks.push(chunk);
        if (final) entry.done = true;
      };
      file.start();
    });
    unzip.register(UnzipInflate);
    unzip.push(data, true);
  } catch {
    stop('Die ZIP-Datei ist beschädigt oder unvollständig.');
  }
  if (problem) return fail(problem);
  if (found.some((e) => !e.done) || (declared !== 0xffff && declared !== entries)) return fail('Die ZIP-Datei ist beschädigt oder unvollständig.');

  // one folder around everything (a folder zipped as a whole): that folder is the project
  let root = '';
  if (found.length && !found.some((e) => !e.path.includes('/'))) {
    const first = found[0].path.split('/')[0];
    if (found.every((e) => e.path.split('/')[0] === first) && found.some((e) => e.path === first + '/index.html')) {
      root = first;
      for (const e of found) e.path = e.path.slice(first.length + 1);
    }
  }

  const seen = new Map();
  const files = [];
  for (const e of found) {
    const low = e.path.toLowerCase();
    if (seen.has(low)) {
      return fail(seen.get(low) === e.path ? '„' + e.path + '“ steht zweimal in der ZIP-Datei.' : '„' + seen.get(low) + '“ und „' + e.path + '“ unterscheiden sich nur in Groß- und Kleinschreibung. Benenne eine der Dateien um.');
    }
    seen.set(low, e.path);
    const bytes = new Uint8Array(e.chunks.reduce((n, c) => n + c.length, 0));
    let at = 0;
    for (const c of e.chunks) { bytes.set(c, at); at += c.length; }
    if (e.kind === 'picture') {
      const type = pictureType(bytes), ext = e.path.slice(e.path.lastIndexOf('.') + 1).toLowerCase();
      if (!type) return fail('„' + e.path + '“ ist kein Bild im Format PNG, JPEG, GIF oder WebP.');
      if (EXT_TYPE[ext] !== type) return fail('„' + e.path + '“ hat die falsche Endung: Es ist ein ' + type.toUpperCase() + '-Bild.');
    } else {
      const d = decodeText(bytes, e.path);
      if (d.error) return fail(d.error);
      if (e.kind === 'style') {
        const loads = cssLoads(d.raw);
        if (loads.length) return fail('„' + e.path + '“ lädt weitere Dateien (' + [...new Set(loads.map((l) => l.name))].join(', ') + '). Das unterstützt der Editor in Version 1 nicht. Nimm diese Regeln aus der CSS-Datei heraus.');
      }
    }
    files.push({ path: e.path, bytes });
  }
  if (!files.some((f) => kindOf(f.path) === 'page')) return fail('In der ZIP-Datei ist keine HTML-Seite.');
  if (!files.some((f) => f.path === 'index.html')) return fail('In der ZIP-Datei fehlt die Startseite index.html direkt im Projekt (nicht in einem Unterordner).');
  return { ok: true, files, root };
}

// Writes the project as a ZIP: the files in the order given, with "/" paths, no folder around them. Pictures are
// stored (they are compressed already), text files deflated. `mtime`: the date written for every file.
export function writeProjectZip(entries, mtime = new Date()) {
  const input = {};
  for (const e of entries) input[e.path] = [e.bytes, { level: e.kind === 'picture' ? 0 : 6, mtime }];
  return zipSync(input);
}

// The ZIP file for "Projekt herunterladen", checked by the same rules as an import: a download that could not be
// opened again (for example larger than 20 MB) is reported. Returns { bytes, ok, message }.
export function exportProjectZip(entries, mtime) {
  const bytes = writeProjectZip(entries, mtime);
  const back = readProjectZip(bytes);
  return { bytes, ok: back.ok, message: back.ok ? '' : back.message };
}
