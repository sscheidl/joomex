// Project paths and addresses (markup-ninja-web). No DOM: unit-tested in Node.
//
// A project path is relative to the project root, uses "/" and holds the file name exactly as stored (Unicode NFC).
// Addresses written in a page are resolved from the page's own place, as a web server would do it, against a
// conceptual origin. That origin uses the reserved top-level domain .invalid (RFC 2606): it is used only to compute
// URLs and is never requested. The result is always a file of the internal project or an explained refusal.

export const PROJECT_ORIGIN = 'https://projekt.invalid';

const PAGE = /\.html?$/i;
const STYLE = /\.css$/i;
const PICTURE = /\.(?:png|jpe?g|gif|webp)$/i;

export function kindOf(path) {
  if (PAGE.test(path)) return 'page';
  if (STYLE.test(path)) return 'style';
  if (PICTURE.test(path)) return 'picture';
  return '';
}

export const MIME = { page: 'text/html;charset=utf-8', style: 'text/css;charset=utf-8' };
export function pictureMime(path) {
  const ext = path.slice(path.lastIndexOf('.') + 1).toLowerCase();
  return { png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', gif: 'image/gif', webp: 'image/webp' }[ext] || 'application/octet-stream';
}

// Characters that Windows, macOS or a web server do not accept in a file or folder name of a project, and the
// bidirectional formatting controls (they can make a shown name read differently from what it is, for example
// "bild\u202Egnp.html"). Letters of right-to-left scripts stay allowed.
export const BIDI_CONTROLS = /[\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]/;
const BAD_NAME = /[\u0000-\u001f\u007f<>:"|?*\\\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]/;

// Checks and normalises a path from an archive or from the pupil. Returns { path } or { error } with a German text.
export function cleanPath(raw) {
  const p = String(raw).normalize('NFC');
  if (!p || p.length > 240) return { error: 'Der Name ist zu lang oder leer.' };
  if (p.startsWith('/') || /^[a-z]:/i.test(p)) return { error: 'Der Pfad beginnt mit „/“ oder einem Laufwerk.' };
  const segs = p.split('/');
  for (const s of segs) {
    if (!s || s === '.' || s === '..') return { error: 'Der Pfad enthält „..“, „.“ oder einen leeren Ordnernamen.' };
    if (BAD_NAME.test(s)) return { error: 'Der Name enthält ein Zeichen, das nicht erlaubt ist (zum Beispiel : * ? " < > | oder \\).' };
    if (/[ .]$/.test(s)) return { error: 'Ein Name endet mit einem Punkt oder Leerzeichen.' };
  }
  return { path: segs.join('/') };
}

export const segmentsOf = (path) => path.split('/');
export const baseName = (path) => path.slice(path.lastIndexOf('/') + 1);
export const folderOf = (path) => (path.includes('/') ? path.slice(0, path.lastIndexOf('/')) : '');

// The conceptual address of a page; only for URL computation.
export function pageUrl(pagePath) {
  return PROJECT_ORIGIN + '/' + segmentsOf(pagePath).map(encodeURIComponent).join('/');
}

function decodePart(s) {
  try { return decodeURIComponent(s); } catch { return null; }
}

// Resolves an address written in the page at `pagePath`. Results:
//   { type: 'empty' }                         the page itself (href="")
//   { type: 'fragment', fragment }            a place on the same page (#teil)
//   { type: 'file', path, fragment }          a file of the project (it may still be missing)
//   { type: 'external', url }                 an http or https address on the internet
//   { type: 'mail' }                          mailto:
//   { type: 'problem', kind }                 disk | root | backslash | outside (see checks.js), not resolved
//   { type: 'other' }                         another scheme (javascript:, data:, tel:, …) or a broken address
// Each %-sequence is decoded exactly once; nothing is corrected or guessed.
export function resolveAddress(address, pagePath) {
  const v = String(address ?? '').replace(/^[\u0000- ]+|[\u0000- ]+$/g, '');
  if (!v) return { type: 'empty' };
  if (v[0] === '#') {
    const f = decodePart(v.slice(1));
    return f === null ? { type: 'other' } : { type: 'fragment', fragment: f };
  }
  if (/^mailto:/i.test(v)) return { type: 'mail' };
  if (/^[a-z]:[\\/]/i.test(v) || /^file:/i.test(v) || /^\\\\/.test(v)) return { type: 'problem', kind: 'disk' };
  if (/^https?:/i.test(v) || v.startsWith('//')) {
    try {
      const url = new URL(v.startsWith('//') ? 'https:' + v : v);
      return url.protocol === 'http:' || url.protocol === 'https:' ? { type: 'external', url: url.href } : { type: 'other' };
    } catch { return { type: 'other' }; }
  }
  if (/^[a-z][a-z0-9+.-]*:/i.test(v)) return { type: 'other' };
  if (v.includes('\\')) return { type: 'problem', kind: 'backslash' };
  if (v[0] === '/') return { type: 'problem', kind: 'root' };
  const pathPart = v.split(/[?#]/)[0];
  let depth = segmentsOf(pagePath).length - 1;
  // the URL parser also takes %2e as a dot, so the check does too
  for (const seg of pathPart.replace(/%2e/gi, '.').split('/')) {
    if (seg === '..') { if (--depth < 0) return { type: 'problem', kind: 'outside' }; }
    else if (seg !== '.' && seg !== '') depth++;
  }
  let url;
  try { url = new URL(v, pageUrl(pagePath)); } catch { return { type: 'other' }; }
  if (url.origin !== PROJECT_ORIGIN || url.username || url.password) return { type: 'other' };
  const parts = url.pathname.slice(1).split('/').map(decodePart);
  if (parts.some((p) => p === null || p.includes('/'))) return { type: 'other' };
  let path = parts.join('/').normalize('NFC');
  // a folder address means its index.html, as on a web server
  if (path === '' || path.endsWith('/')) path += 'index.html';
  const fragment = url.hash ? decodePart(url.hash.slice(1)) : '';
  return { type: 'file', path, fragment: fragment ?? '' };
}

// One segment as it is written into the code: readable, with only the characters encoded that would change the
// meaning of the address or that a URL may not hold (space, %, #, ?, quotes, angle brackets, controls).
export function encodeSegment(seg) {
  return seg.replace(/[\u0000- %#?"<>\\^`{|}\u007f]/g, (c) => encodeURIComponent(c));
}

// The address of the file `toPath`, written in the page `fromPage`: relative, with "../" where needed.
export function relativeAddress(fromPage, toPath) {
  const from = segmentsOf(fromPage).slice(0, -1), to = segmentsOf(toPath);
  let shared = 0;
  while (shared < from.length && shared < to.length - 1 && from[shared] === to[shared]) shared++;
  return '../'.repeat(from.length - shared) + to.slice(shared).map(encodeSegment).join('/');
}
