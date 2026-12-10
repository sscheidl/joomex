// The working project in memory (markup-ninja-web). The file list and the contents held here are the one source of
// truth while the pupil works; nothing is written to localStorage, IndexedDB or cookies, and no local path exists.
//
// Pages and style sheets keep their original bytes. A page also keeps its current text as a "raw" text (every line
// break as in the file, see breaks.js) and a flag whether it differs from the original. Export writes the original
// bytes of every file that was not changed, so those files come out byte for byte as they came in.
//
// `revision` counts every change of the project; `exportedRevision` is the revision of the last ZIP that was
// created successfully. A failed export does not touch it.
import { MIME, baseName, cleanPath, folderOf, kindOf, pictureMime } from './paths.js';

export const LIMITS = {
  files: 50,                    // files that belong to the project (ignored platform files do not count)
  zipBytes: 20 * 1024 * 1024,   // the ZIP file
  totalBytes: 30 * 1024 * 1024, // all files of the project together
  textBytes: 1024 * 1024,       // one page or style sheet
  pictureBytes: 5 * 1024 * 1024,// one picture
};

const utf8 = new TextEncoder();

// The text of a page or style sheet: UTF-8 only, an optional byte order mark is remembered. Returns { raw, bom } with
// every line break as in the file, or { error } with a German text.
export function decodeText(bytes, name) {
  if (bytes.length >= 2 && ((bytes[0] === 0xff && bytes[1] === 0xfe) || (bytes[0] === 0xfe && bytes[1] === 0xff))) {
    return { error: '„' + name + '“ ist in UTF-16 gespeichert. Erlaubt ist nur UTF-8.' };
  }
  const bom = bytes.length >= 3 && bytes[0] === 0xef && bytes[1] === 0xbb && bytes[2] === 0xbf;
  const body = bom ? bytes.subarray(3) : bytes;
  if (body.includes(0)) return { error: '„' + name + '“ ist keine Textdatei.' };
  try {
    return { raw: new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(body), bom };
  } catch {
    return { error: '„' + name + '“ ist nicht in UTF-8 gespeichert. Speichere die Datei in einem Editor als UTF-8 und packe das Projekt neu.' };
  }
}

export const encodeText = (raw, bom) => utf8.encode((bom ? '﻿' : '') + raw);

// The picture type by its first bytes ('' if none of the four types of version 1).
export function pictureType(bytes) {
  if (bytes.length >= 8 && bytes[0] === 0x89 && bytes[1] === 0x50 && bytes[2] === 0x4e && bytes[3] === 0x47 && bytes[4] === 0x0d && bytes[5] === 0x0a && bytes[6] === 0x1a && bytes[7] === 0x0a) return 'png';
  if (bytes.length >= 3 && bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff) return 'jpeg';
  if (bytes.length >= 6 && bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x38 && (bytes[4] === 0x37 || bytes[4] === 0x39) && bytes[5] === 0x61) return 'gif';
  if (bytes.length >= 12 && bytes[0] === 0x52 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x46 && bytes[8] === 0x57 && bytes[9] === 0x45 && bytes[10] === 0x42 && bytes[11] === 0x50) return 'webp';
  return '';
}
export const EXT_TYPE = { png: 'png', jpg: 'jpeg', jpeg: 'jpeg', gif: 'gif', webp: 'webp' };
export const TYPE_EXT = { png: 'png', jpeg: 'jpg', gif: 'gif', webp: 'webp' };

const sameBytes = (a, b) => a.length === b.length && a.every((x, i) => x === b[i]);

// `files`: [{ path, bytes }] already checked by project-zip.js (or the same rules). `urls`: { create(blob), revoke(url) },
// injectable for tests outside a browser.
export function createProjectStore(name, files, urls = { create: (b) => URL.createObjectURL(b), revoke: (u) => URL.revokeObjectURL(u) }) {
  const entries = new Map();
  let revision = 0, exportedRevision = 0, disposed = false;

  for (const { path, bytes } of files) {
    const kind = kindOf(path);
    const e = { path, kind, bytes, url: null, raw: null, originalRaw: null, bom: false, changed: false };
    if (kind === 'page') {
      const d = decodeText(bytes, path);
      if (d.error) throw new Error(d.error);
      e.raw = e.originalRaw = d.raw;
      e.bom = d.bom;
    }
    entries.set(path, e);
  }

  // The bytes of a file as it would be exported: a changed or new page as UTF-8 text, every other file as it is.
  const sizeOf = (e) => (e.kind === 'page' && (e.changed || !e.bytes) ? utf8.encode(e.raw).length + (e.bom ? 3 : 0) : e.bytes.length);
  const totalBytes = () => {
    let sum = 0;
    for (const e of entries.values()) sum += sizeOf(e);
    return sum;
  };
  // An upper bound of the size of the exported ZIP file: pictures are stored as they are, text is deflated (at worst
  // a few bytes larger than stored), plus the headers of every entry and the end record. A project within this bound
  // can always be opened again (LIMITS.zipBytes).
  const entryBound = (path, size) => size + 30 + 46 + 2 * utf8.encode(path).length + 2 * (5 * Math.ceil(size / 16384) + 16);
  const zipBound = (extra = []) => {
    let sum = 22;
    for (const [path, size] of [...[...entries.values()].map((e) => [e.path, sizeOf(e)]), ...extra]) sum += entryBound(path, size);
    return sum;
  };
  // A page that grows (typed text, a new page) must keep the project within both limits, as a picture must: else
  // its download could not be opened again. `before` is the page's current size (0 for a new page). Shrinking is
  // always allowed.
  const pageFits = (path, before, after) => {
    if (after <= before) return;
    if (totalBytes() - before + after > LIMITS.totalBytes) throw new Error('Das Projekt würde größer als 30 MB.');
    const bound = zipBound() - (entries.has(path) ? entryBound(path, before) : 0) + entryBound(path, after);
    if (bound > LIMITS.zipBytes) throw new Error('Mit dieser Änderung würde die ZIP-Datei deines Projekts größer als 20 MB und ließe sich nicht mehr öffnen.');
  };
  const dropUrl = (e) => { if (e.url) { urls.revoke(e.url); e.url = null; } };
  const lowerTaken = (path) => { const low = path.toLowerCase(); for (const p of entries.keys()) if (p.toLowerCase() === low) return p; return ''; };

  const store = {
    name,
    get revision() { return revision; },
    get exportedRevision() { return exportedRevision; },
    markExported(rev) { exportedRevision = rev; },
    get unexported() { return revision !== exportedRevision; },

    list() { return [...entries.values()].map((e) => ({ path: e.path, kind: e.kind })); },
    has: (path) => entries.has(path),
    kind: (path) => entries.get(path)?.kind || '',
    folders() {
      const set = new Set(['']);
      for (const p of entries.keys()) { const s = p.split('/'); for (let i = 1; i < s.length; i++) set.add(s.slice(0, i).join('/')); }
      return [...set].sort((a, b) => a.localeCompare(b, 'de'));
    },
    // An exact match (as a web server: upper and lower case count), else { case: actualPath } for a file that
    // differs only in case, else null.
    lookup(path) {
      if (entries.has(path)) return { path, kind: entries.get(path).kind };
      const other = lowerTaken(path);
      return other ? { case: other } : null;
    },
    page(path) {
      const e = entries.get(path);
      return e && e.kind === 'page' ? { path, raw: e.raw, bom: e.bom } : null;
    },
    // The current text of a style sheet (read-only in the interface).
    styleText(path) {
      const e = entries.get(path);
      if (!e || e.kind !== 'style') return null;
      const d = decodeText(e.bytes, path);
      return d.error ? null : d.raw;
    },
    pictureBytes(path) { const e = entries.get(path); return e && e.kind === 'picture' ? e.bytes : null; },
    // Takes the current text of a page into the working project. Returns true if the project changed.
    setPage(path, raw) {
      const e = entries.get(path);
      if (!e || e.kind !== 'page' || e.raw === raw) return false;
      const size = utf8.encode(raw).length + (e.bom ? 3 : 0);
      if (size > LIMITS.textBytes) throw new Error('Die Seite ist größer als 1 MB.');
      pageFits(path, sizeOf(e), size);
      e.raw = raw;
      e.changed = e.originalRaw === null || raw !== e.originalRaw;
      dropUrl(e);
      revision++;
      return true;
    },
    // A new page that must not exist yet (also not with other upper and lower case).
    addPage(path, raw) {
      const c = cleanPath(path);
      if (c.error) throw new Error(c.error);
      if (kindOf(c.path) !== 'page') throw new Error('Eine Seite endet mit .html.');
      if (lowerTaken(c.path)) throw new Error('Diese Datei gibt es schon.');
      if (entries.size >= LIMITS.files) throw new Error('Ein Projekt darf höchstens ' + LIMITS.files + ' Dateien haben.');
      const size = utf8.encode(raw).length;
      if (size > LIMITS.textBytes) throw new Error('Die Seite ist größer als 1 MB.');
      pageFits(c.path, 0, size);
      entries.set(c.path, { path: c.path, kind: 'page', bytes: null, url: null, raw, originalRaw: null, bom: false, changed: true });
      revision++;
      return c.path;
    },
    // A picture chosen by the pupil, put into the folder `bilder/`. A file of the same name is never replaced: the
    // same bytes reuse the file, other bytes get a free name ("katze-2.png"). Returns { path, reused, renamed }.
    addPicture(fileName, bytes) {
      const type = pictureType(bytes);
      if (!type) throw new Error('„' + fileName + '“ ist kein Bild im Format PNG, JPEG, GIF oder WebP.');
      if (bytes.length > LIMITS.pictureBytes) throw new Error('„' + fileName + '“ ist größer als 5 MB.');
      let name = baseName(String(fileName).replace(/\\/g, '/')).normalize('NFC').replace(/[\u0000-\u001f\u007f<>:"|?*\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]/g, '_').replace(/^[. ]+|[. ]+$/g, '') || 'bild';
      let stem = name.includes('.') ? name.slice(0, name.lastIndexOf('.')) : name;
      let ext = name.includes('.') ? name.slice(name.lastIndexOf('.') + 1).toLowerCase() : '';
      let renamed = false;
      if (EXT_TYPE[ext] !== type) { ext = TYPE_EXT[type]; renamed = true; }
      if (!stem) stem = 'bild';
      if (stem.length > 80) { stem = stem.slice(0, 80); renamed = true; }
      for (let i = 1; ; i++) {
        const path = 'bilder/' + stem + (i > 1 ? '-' + i : '') + '.' + ext;
        const e = entries.get(path), other = lowerTaken(path);
        if (e && e.kind === 'picture' && sameBytes(e.bytes, bytes)) return { path, reused: true, renamed: renamed || i > 1 };
        if (other) continue;
        if (entries.size >= LIMITS.files) throw new Error('Ein Projekt darf höchstens ' + LIMITS.files + ' Dateien haben.');
        if (totalBytes() + bytes.length > LIMITS.totalBytes) throw new Error('Das Projekt würde größer als 30 MB.');
        // the downloaded ZIP file must stay small enough to be opened again
        if (zipBound([[path, bytes.length]]) > LIMITS.zipBytes) throw new Error('Mit diesem Bild würde die ZIP-Datei deines Projekts größer als 20 MB und ließe sich nicht mehr öffnen. Nimm ein kleineres Bild.');
        entries.set(path, { path, kind: 'picture', bytes, url: null, raw: null, originalRaw: null, bom: false, changed: true });
        revision++;
        return { path, reused: false, renamed: renamed || i > 1 };
      }
    },
    // A managed blob: URL of a picture or style sheet for the page pane only. It stays the same until the file
    // changes or the project is closed; it is never written into a page or the export.
    url(path) {
      const e = entries.get(path);
      if (!e || disposed || (e.kind !== 'picture' && e.kind !== 'style')) return '';
      if (!e.url) e.url = urls.create(new Blob([e.bytes], { type: e.kind === 'style' ? MIME.style : pictureMime(path) }));
      return e.url;
    },
    // The files for the export, sorted by path: unchanged files with their original bytes.
    exportEntries() {
      return [...entries.values()].sort((a, b) => (a.path < b.path ? -1 : a.path > b.path ? 1 : 0)).map((e) => ({
        path: e.path, kind: e.kind,
        bytes: e.kind === 'page' && (e.changed || !e.bytes) ? encodeText(e.raw, e.bom) : e.bytes,
      }));
    },
    get totalBytes() { return totalBytes(); },
    get zipBound() { return zipBound(); },
    folderOf,
    dispose() { disposed = true; for (const e of entries.values()) dropUrl(e); },
  };
  return store;
}
