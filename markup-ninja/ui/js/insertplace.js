// Where an assisted insertion ("Bild einfügen", "Link einfügen", "Tabelle einfügen", "Zeilenumbruch", pasting a
// picture or link from the editor's clipboard) may put its markup in the code (issue #52).
//
// Pupils may write any HTML by hand, also HTML in the wrong place; that stays allowed and is never repaired here.
// A command of the editor, however, never puts new markup outside the <body> of the code: it uses the place the
// pupil chose when the markup fits there (fits, 1.0.0), and otherwise the end of the body, right before </body>,
// with the indentation of the body's content. If the code has no unambiguous body (see bodyBounds), or the markup
// does not fit at the end of the body either, nothing is inserted and the caller tells the pupil.
//
// Only the code is looked at, never the page the browser built from it: the browser moves misplaced markup into
// its body, so its page proves nothing about a place in the code. No DOM: unit-tested in Node.
//
// 1.0.0 (owner's decision of 2026-12-05, issue #63): pupils may hand in broken code and correct it themselves; the
// editor repairs nothing, and it must never be the cause of a defect. So a place is used only if the markup is valid
// HTML there and the rest of the page stays as it was (fits): not where the browser would move it (a table row, a
// list, a select), not inside a link for a link, not where a table would end a paragraph, and a selection is
// replaced only if it holds whole elements. A place that does not fit is treated like no place at all.
import { tokenize, LITERAL_TEXT, RCDATA_TEXT, VOID_TAGS } from './shared/tokenizer.js';
import { locateBody, parseHtml } from './shared/tree.js';
import { escapeAttr, escapeText, words } from './shared/util.js';

// The content of the body: { start, closeStart, tokens, implied } with `start` where the content of the body begins
// and `closeStart` where it ends, or null if the code has no unambiguous body.
// * Exactly one <body …> and exactly one </body> after it (tags inside comments, scripts and styles do not count):
//   the content between them.
// * Neither a <body> nor a </body> tag (valid HTML, the browser implies the body): the content the editor's own
//   parser places into the implied body (tree.js, locateBody): from the first node after the head's content to
//   </html> or the end of the text. `implied` is true.
// * Anything else (only one of the two tags, one of them twice, </body> first): null.
// Body tags inside a <template> do not count either: they belong to the template's content, which the page does not
// show (review of 1.0.0, issue #63: the only <body> … </body> pair in a <template> of the head took the fallback
// there). A <template> left open makes the tags behind it its content as well.
export function bodyBounds(src, tokens = tokenize(src)) {
  let open = null, close = null, opens = 0, closes = 0, inTemplate = 0;
  for (const t of tokens) {
    if (t.name === 'template') {
      if (t.type === 'start') inTemplate++; else if (t.type === 'end' && inTemplate) inTemplate--;
      continue;
    }
    if (t.name !== 'body' || inTemplate) continue;
    if (t.type === 'start') { opens++; open = t; } else if (t.type === 'end') { closes++; close = t; }
  }
  if (opens === 0 && closes === 0) {
    const body = locateBody(parseHtml(src, false, tokens).root, src);
    return body.virtual ? { start: body.tagEnd, closeStart: body.closeStart, tokens, implied: true } : null;
  }
  if (opens !== 1 || closes !== 1 || open.end > close.start) return null;
  return { start: open.end, closeStart: close.start, tokens, implied: false };
}

const RAW = (name) => LITERAL_TEXT.has(name) || RCDATA_TEXT.has(name) || name === 'plaintext';

// True if text inserted at `p` would stand in the content of the body as markup of its own: not inside a tag, a
// comment or a doctype, not in the text of a script, style, textarea or title, not inside or right behind the name
// of a character reference ("&amp;", "&#228;", also "&nbsp" without the semicolon, which the browser reads too).
function goodAt(src, bounds, p) {
  if (!Number.isInteger(p) || p < bounds.start || p > bounds.closeStart) return false;
  for (const t of bounds.tokens) {
    if (t.start > p) break;
    if (t.type === 'text' && t.raw) { if (p >= t.start && p <= t.end) return false; continue; }
    if (t.end === p && t.type === 'start' && RAW(t.name)) return false;   // an empty <script></script> and the like
    if (p > t.start && p < t.end) {
      if (t.type !== 'text') return false;
      // "&" and the name behind it: splitting them changes the text (1.0.0)
      if (/&#?[A-Za-z0-9]*$/.test(src.slice(Math.max(t.start, p - 40), p)) && /^[A-Za-z0-9;#]/.test(src.slice(p, p + 1))) return false;
    }
  }
  return true;
}

// True if [a, b] of the code is a place in the content of the body (a caret if a === b).
export function validPlace(src, bounds, a, b = a) {
  return !!bounds && a <= b && goodAt(src, bounds, a) && goodAt(src, bounds, b);
}

// ---- 1.0.0: does the markup fit at the place? (issue #63)

// Parents in which a picture, a link or a line break is not valid HTML: the browser moves it out (table parts,
// select) or does not show it (lists, media, a picture element), and the head.
export const NO_PHRASING = words('html head table thead tbody tfoot tr colgroup select optgroup option ul ol menu dl hgroup picture audio video frameset');
// Parents in which a table is valid HTML (flow content); elsewhere (a paragraph, a heading, a link, a caption …)
// it is not, and in a paragraph the browser would end the paragraph in front of it.
const FLOW = words('body div section article aside nav main header footer address blockquote li dd dt td th figure figcaption form fieldset details dialog search template center');
const IMPLIED_BODY = words('#root html');
const TOP = words('#root html body');

// True if the tags inside [a, b) close everything they open, so that replacing [a, b) takes out whole elements
// only and leaves no tag of the pupil open or without its partner.
function balanced(tokens, a, b) {
  const open = [];
  for (const t of tokens) {
    if (t.start < a || t.type === 'text') continue;
    if (t.end > b) break;
    if (t.type === 'start' && !VOID_TAGS.has(t.name) && !t.selfClosing) open.push(t.name);
    else if (t.type === 'end' && open.pop() !== t.name) return false;
  }
  return open.length === 0;
}

// The elements of a tree as "name@start<parentStart", with the elements in [from, to) left out and `shift(start)`
// applied to every start.
function shape(root, from, to, shift) {
  const out = [];
  const walk = (node, parent) => {
    for (const c of node.children) {
      if (c.type !== 'el') continue;
      if (c.start >= from && c.start < to) continue;
      out.push(c.name + '@' + shift(c.start) + '<' + parent);
      walk(c, shift(c.start));
    }
  };
  walk(root, -1);
  return out.join('|');
}

// Whether `markup` (a picture, a link, a line break or a table) put in place of [a, b] of the code is valid HTML
// there and leaves the rest of the page as it was: { ok: true }, or { ok: false, open } with `open` the name of the
// element the markup would stand in, if that is the reason (for the hint at the end of the body).
export function fits(src, bounds, a, b, markup) {
  if (!validPlace(src, bounds, a, b) || !balanced(bounds.tokens, a, b)) return { ok: false };
  const out = src.slice(0, a) + markup + src.slice(b);
  const outTokens = tokenize(out);
  // Without the doctype <!doctype html> the browser may render in quirks mode, where a table does not end a
  // paragraph: then the markup must fit in both modes.
  const doctype = bounds.tokens.find((t) => t.type === 'doctype' || t.type === 'start');
  const html5 = doctype?.type === 'doctype' && /^<!doctype\s+html\s*>$/i.test(src.slice(doctype.start, doctype.end));
  for (const quirks of html5 ? [false] : [false, true]) {
    const result = fitsIn(src, bounds.tokens, out, outTokens, a, b, markup, quirks);
    if (!result.ok) return result;
  }
  return { ok: true };
}

function fitsIn(src, tokens, out, outTokens, a, b, markup, quirks) {
  const end = a + markup.length, delta = end - b;
  const before = parseHtml(src, quirks, tokens).root;
  const after = parseHtml(out, quirks, outTokens).root;
  // the page around the new markup is the same: no element ended early, moved or added by the browser's rules
  if (shape(before, a, b, (s) => (s >= b ? s + delta : s)) !== shape(after, a, end, (s) => s)) return { ok: false };
  const first = /^\s*<([A-Za-z][A-Za-z0-9]*)/.exec(markup)?.[1]?.toLowerCase();
  // the new element is really an element of the page where it is written, not text of an open comment or of an
  // unfinished tag at the end of the code (review of 1.0.0, issue #63: the fallback went into "<!-- …" and the
  // editor said it was inserted)
  const at = a + markup.indexOf('<');
  const made = (node) => (node.children || []).some((c) => c.type === 'el' && (c.start === at ? c.name === first : c.start < at && at < c.end && made(c)));
  if (first && !made(after)) return { ok: false, comment: outTokens.some((t) => t.type === 'comment' && t.start < at && at < t.end) };
  let node = after, inside = null;
  for (;;) {
    const next = (node.children || []).find((c) => c.type === 'el' && c.start <= a && a < c.end && !(c.start === a && c.name === first));
    if (!next) break;
    node = next;
  }
  // `node` is the element the markup stands in; the nearest element written in the code names it for the pupil
  for (let n = node; n && !TOP.has(n.name); n = n.parent) if (!n.implied) { inside = n.name; break; }
  const parent = IMPLIED_BODY.has(node.name) ? 'body' : node.name;
  const chain = [];
  for (let n = node; n; n = n.parent) chain.push(n.name);
  const fail = { ok: false, open: inside };
  if (chain.includes('svg') || chain.includes('math')) return fail;
  if (first === 'table') return FLOW.has(parent) ? { ok: true } : fail;
  if (NO_PHRASING.has(parent)) return fail;
  if (/<a[\s>]/i.test(markup) && (chain.includes('a') || chain.includes('button'))) return fail;
  return { ok: true };
}

const leading = (line) => /^[ \t]*/.exec(line)[0];

// The text to insert at the end of the body (right before </body>; with an implied body before </html> or at the
// end of the text) for `markup` (lines separated by '\n'): { at, text, map } where `map(i)`
// is the place in `text` of index `i` of the markup. If </body> stands on a line of its own, the markup goes on
// new lines in front of it, indented like the body's content (the least indented line that begins with a tag),
// or one step deeper than </body> if the body is empty. Otherwise it goes directly in front of </body>.
export function bodyEndInsert(src, bounds, markup) {
  const at = bounds.closeStart;
  const lineStart = src.lastIndexOf('\n', at - 1) + 1;
  const before = src.slice(lineStart, at);
  const lines = markup.split('\n').length;
  if (lineStart > bounds.start && !/[^ \t]/.test(before)) {
    let indent = null;
    // the lines of the content; the line of a <body> tag is its own, not the content's
    const first = bounds.implied ? src.lastIndexOf('\n', bounds.start - 1) : src.indexOf('\n', bounds.start);
    if (first < lineStart) {
      for (const line of src.slice(first + 1, lineStart).split('\n')) {
        const lead = leading(line);
        if (line[lead.length] === '<' && (indent === null || lead.length < indent.length)) indent = lead;
      }
    }
    if (indent === null) indent = before + (/\t/.test(before) ? '\t' : '  ');
    const text = indent + markup.split('\n').join('\n' + indent) + '\n';
    const map = (i) => indent.length + i + indent.length * (markup.slice(0, i).split('\n').length - 1);
    return { at: lineStart, text, map, lines };
  }
  const indent = leading(src.slice(lineStart, at));
  return { at, text: markup.split('\n').join('\n' + indent), map: (i) => i + indent.length * (markup.slice(0, i).split('\n').length - 1), lines };
}

// Where to put `markup` for the place [a, b] the pupil chose (null or a place where it does not fit: none):
// { at, end, text, map, fallback } — replace [at, end) of the code with `text`; { refused } with the text for the
// pupil if the end of the body does not fit either (an element of the pupil is still open there, see fits); or null
// if the code has no unambiguous body.
export function placeFor(src, place, markup) {
  const bounds = bodyBounds(src);
  if (!bounds) return null;
  if (place && fits(src, bounds, place[0], place[1], markup).ok) return { at: place[0], end: place[1], text: markup, map: (i) => i, fallback: false };
  const ins = bodyEndFor(src, bounds, markup);
  return ins.refused ? ins : { at: ins.at, end: ins.at, text: ins.text, map: ins.map, fallback: true };
}

// The insertion at the end of the body (bodyEndInsert) if the markup fits there; otherwise { refused } with the
// text for the pupil.
export function bodyEndFor(src, bounds, markup) {
  const ins = bodyEndInsert(src, bounds, markup);
  const end = fits(src, bounds, ins.at, ins.at, ins.text);
  return end.ok ? ins : { refused: end.comment ? OPEN_COMMENT : openAtEnd(end.open) };
}

// A stand-in for the markup of a command, to check the end of the body before a dialog opens.
export const PROBE = { image: '<img>', br: '<br>', link: '<a></a>', table: '<table></table>' };

// What the pupil reads when nothing could be inserted, and when the end of the body was used.
export const NO_BODY = 'Nichts eingefügt: Im HTML-Code ist nicht klar, wo <body> … </body> ist. Prüfe diese beiden Tags.';
export const AT_BODY_END = 'Am Ende deiner Seite eingefügt, weil keine passende Stelle gewählt war.';
export const OPEN_COMMENT = 'Nichts eingefügt: Am Ende deiner Seite ist ein Kommentar <!-- nicht mit --> geschlossen. Prüfe den HTML-Code.';
export const openAtEnd = (name) => name
  ? 'Nichts eingefügt: Am Ende deiner Seite ist <' + name + '> noch nicht geschlossen. Prüfe den HTML-Code.'
  : 'Nichts eingefügt: Am Ende deiner Seite passt das nicht in den HTML-Code. Prüfe den HTML-Code.';

// ---- the markup an insertion writes into the code

// A picture with the size of the size step: width and height in pixels as attributes, a width in percent as style.
export function pictureTag(src, size) {
  let tag = '<img src="' + escapeAttr(src) + '" alt=""';
  if (size?.width) tag += ' width="' + size.width + '"';
  if (size?.height) tag += ' height="' + size.height + '"';
  if (size?.percent) tag += ' style="width: ' + size.percent + '%"';
  return tag + '>';
}

// A new link whose text is its address, as "Link einfügen" makes it at a caret.
export function linkTag(href, newTab) {
  return '<a href="' + escapeAttr(href) + '"' + (newTab ? ' target="_blank"' : '') + '>' + escapeText(href) + '</a>';
}

// A new table with empty cells; `caret`: the index inside the first cell.
export function tableMarkup(rows, cols, head, border) {
  const lines = ['<table' + (border ? ' border="1"' : '') + '>'];
  for (let r = 0; r < rows; r++) {
    const cell = head && r === 0 ? 'th' : 'td';
    lines.push('  <tr>');
    for (let c = 0; c < cols; c++) lines.push('    <' + cell + '></' + cell + '>');
    lines.push('  </tr>');
  }
  lines.push('</table>');
  const markup = lines.join('\n');
  return { markup, caret: markup.indexOf('></t') + 1 };
}
