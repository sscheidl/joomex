// Finds what a style sheet would load (markup-ninja-web, version 1). No DOM: unit-tested in Node.
//
// Version 1 accepts style sheets with normal rules only. A sheet that imports another sheet, embeds a font or
// loads a resource through url() and the like is refused before it becomes part of the project, so nothing is
// shown differently from what a browser would show with the real files. The check reads CSS tokens (comments,
// strings, escapes, identifiers, at-keywords and functions, after CSS Syntax Level 3); it never edits the text.

const LOADING_FUNCTIONS = new Set(['url', 'src', 'image', 'image-set', '-webkit-image-set', 'cross-fade', '-webkit-cross-fade', 'element', '-moz-element']);
const LOADING_RULES = new Set(['import', 'font-face', 'namespace']);

const isNameStart = (c) => /[A-Za-z_\u0080-￿]/.test(c);
const isName = (c) => /[A-Za-z0-9_\-\u0080-￿]/.test(c);
const isHex = (c) => /[0-9A-Fa-f]/.test(c);

// Reads an escape that starts at css[i] === '\\'. Returns [character, next index].
function readEscape(css, i) {
  let j = i + 1;
  if (j >= css.length) return ['�', j];
  if (isHex(css[j])) {
    let hex = '';
    while (j < css.length && hex.length < 6 && isHex(css[j])) hex += css[j++];
    if (/[ \t\n\r\f]/.test(css[j] || '')) j++;
    const cp = parseInt(hex, 16);
    return [cp > 0 && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff) ? String.fromCodePoint(cp) : '�', j];
  }
  if (css[j] === '\n') return ['', j + 1];  // an escaped line break inside a string continues it
  return [css[j], j + 1];
}

const startsName = (css, i) => {
  const c = css[i], d = css[i + 1], e = css[i + 2];
  if (c === '-') return isNameStart(d || '') || d === '-' || (d === '\\' && e !== '\n');
  if (c === '\\') return d !== undefined && d !== '\n';
  return isNameStart(c || '');
};

function readName(css, i) {
  let name = '';
  while (i < css.length) {
    if (isName(css[i])) name += css[i++];
    else if (css[i] === '\\' && css[i + 1] !== '\n' && css[i + 1] !== undefined) { const [ch, next] = readEscape(css, i); name += ch; i = next; }
    else break;
  }
  return [name, i];
}

// Returns a list of findings: [{ kind: 'function' | 'rule', name }]. Empty: the sheet loads nothing.
export function cssLoads(css) {
  const out = [];
  let i = 0;
  const n = css.length;
  while (i < n) {
    const c = css[i];
    if (c === '/' && css[i + 1] === '*') { const end = css.indexOf('*/', i + 2); i = end < 0 ? n : end + 2; continue; }
    if (c === '"' || c === "'") {
      i++;
      while (i < n && css[i] !== c && css[i] !== '\n') i = css[i] === '\\' ? readEscape(css, i)[1] : i + 1;
      i++;
      continue;
    }
    if (c === '@' && startsName(css, i + 1)) {
      const [name, next] = readName(css, i + 1);
      if (LOADING_RULES.has(name.toLowerCase())) out.push({ kind: 'rule', name: '@' + name.toLowerCase() });
      i = next;
      continue;
    }
    if (c === '#' && (isName(css[i + 1] || '') || css[i + 1] === '\\')) { i = readName(css, i + 1)[1]; continue; }
    if (startsName(css, i)) {
      const [name, next] = readName(css, i);
      if (css[next] === '(' && LOADING_FUNCTIONS.has(name.toLowerCase())) out.push({ kind: 'function', name: name.toLowerCase() + '()' });
      i = next;
      continue;
    }
    i++;
  }
  return out;
}
